#include "net/reactor_server.hpp"
#include "protocol/frame_codec.hpp"

#include <cstddef>
#include <unistd.h>

namespace gateway {

ReactorServer::ReactorServer(const GatewayConfig& config) : config_(config) {}

ReactorServer::~ReactorServer() {
    Stop();
    thread_pool_.reset(); // 先销毁线程池，确保所有工作线程退出
    if (wakeup_fd_ >= 0) ::close(wakeup_fd_);
    if (epoll_fd_ >= 0) ::close(epoll_fd_);
    if (listen_fd_ >= 0) ::close(listen_fd_);
}

bool ReactorServer::Init() {
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd_ < 0) {
        return false;
    }

    int opt = 1; //    设置端口复用 
    if (::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        return false;
    }

    int flags = ::fcntl(listen_fd_, F_GETFL, 0);//     用 fcntl 设置 O_NONBLOCK 非阻塞模式
    if (flags < 0) {
        return false;
    }
    if(::fcntl(listen_fd_, F_SETFL, flags | O_NONBLOCK) < 0) {
        return false;
    }

    struct sockaddr_in addr{};           //    - bind() 绑定 config_.listen_ip 和 config_.listen_port
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config_.listen_port);
    if (::inet_pton(AF_INET, config_.listen_ip.c_str(), &addr.sin_addr) != 1) {  // 返回 1 表示转换成功，0 表示 IP 字符串格式非法，-1 表示协议族不支持 
        return false; 
    }
    if (::bind(listen_fd_, (struct sockaddr*)&addr, sizeof(addr)) < 0) {
        return false;
    }

    if(::listen(listen_fd_, SOMAXCONN) < 0) {
        return false;
    }

    epoll_fd_ = ::epoll_create1(EPOLL_CLOEXEC);
    if (epoll_fd_ < 0) {
        return false;
    }

    wakeup_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wakeup_fd_ < 0) {
        return false;
    }
    struct epoll_event ev{},ev2{};
    ev.events = EPOLLIN;
    ev.data.fd = listen_fd_;
    if (::epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, listen_fd_, &ev) < 0) {
        return false;
    }
    ev2.events = EPOLLIN;
    ev2.data.fd = wakeup_fd_;
    if (::epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, wakeup_fd_, &ev2) < 0) {
        return false;
    }   

    thread_pool_.reset(new ThreadPool(config_.worker_threads));
    return true;
}

void ReactorServer::Run() {
    running_.store(true);
   
    struct epoll_event events[64];
    while (running_.load()) {
        // 设置 1000 毫秒超时：即使没人发消息，每 1 秒也能醒来一次检查有没有心跳超时的连接
        int nfds = epoll_wait(epoll_fd_, events, 64, 1000);
        if (nfds < 0) {
            if (errno == EINTR) continue;  // 被信号打断，检查 running_ 后继续或退出
            break;
        }
        for (int i = 0; i < nfds; ++i) {
            int fd = events[i].data.fd;
            uint32_t ev = events[i].events;
            if (fd == listen_fd_) {
                HandleAccept();
            } else if (fd == wakeup_fd_) {
                HandleWakeup();
            } else {
                if (ev & (EPOLLERR | EPOLLHUP)) {
                    CloseConnection(fd);
                } else {
                    if (ev & EPOLLIN)  HandleRead(fd);
                    // 注意：HandleRead 可能会把连接关掉，所以执行 HandleWrite 前要确认 fd 还在 connections_ 里
                    if ((ev & EPOLLOUT) && connections_.count(fd)) HandleWrite(fd);
                }
            }
        }
        SweepTimeoutConnections();
    }
    running_.store(false);
}

void ReactorServer::Stop() {
    bool expected = true;
    // 原子地把 running_ 从 true 改成 false，只触发一次唤醒
    if (running_.compare_exchange_strong(expected, false)) {
    uint64_t val = 1;
    ::write(wakeup_fd_, &val, sizeof(val));
    }
}

void ReactorServer::HandleAccept() {
    while(true) {
        int client_fd = ::accept(listen_fd_, 0, 0);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue; // 被信号打断，继续尝试接收下一个连接
            } else {
                break; // 其他错误，退出循环
            } 
        }

        if (connections_.size() >= config_.max_connections) {
            ::close(client_fd); // 超过最大连接数，拒绝新连接
            continue;
        }

        int flags = ::fcntl(client_fd, F_GETFL, 0);
        if (flags < 0 ){
            ::close(client_fd); // 获取标志失败，关闭连接
            continue;
        }
        if(::fcntl(client_fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            ::close(client_fd); // 设置非阻塞失败，关闭连接
            continue;
        }

        struct epoll_event ev{};
        ev.events = EPOLLIN;
        ev.data.fd = client_fd;
        if (::epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, client_fd, &ev) < 0) {
            ::close(client_fd);
            continue;
        }
        connections_[client_fd] = std::unique_ptr<Connection>(new Connection(client_fd));
        active_conns_.fetch_add(1);
    }
}

void ReactorServer::HandleRead(int client_fd) {
    auto it = connections_.find(client_fd);
    if (it == connections_.end()) return; // 连接可能已经被关闭
    Connection* conn = it->second.get();

    while (true) {
    uint8_t buf[4096];
    ssize_t n = ::read(client_fd, buf, sizeof(buf));
    if(n > 0) {
        size_t bytes_written = conn->rx_buffer().Write(buf, n);
        if (bytes_written < static_cast<size_t>(n)) {
           break;//未写入完，说明缓冲区满了
        }
    } else if (n == 0) {
        CloseConnection(client_fd);//    - n == 0：客户端正常关闭了连接
        return;
    } else {
        if (errno == EINTR) {//被信号打断或暂时读完了
            continue;
        }
        else if (errno == EAGAIN) {
            break; // 内核缓冲区暂时读完了，等下次 EPOLLIN
        }
        else {
            CloseConnection(client_fd);
            return;
        }
    }
    }

    while (true){
        struct Frame frame;
        DecodeResult result = FrameCodec::TryDecode(conn->rx_buffer(), frame);
        if (result == DecodeResult::kOk) {
            conn->UpdateLastActive();
            rx_frames_.fetch_add(1);

            thread_pool_->Submit([this, client_fd, frame]() {
                Frame resp = ProcessRequest(frame);
                std::vector<uint8_t> encoded_frame = FrameCodec::Encode(resp);
                PostResponse(client_fd, std::move(encoded_frame));
            });
            
        } else if (result == DecodeResult::kCrcError) {
            crc_errors_.fetch_add(1);
            continue; // 继续循环尝试解后面的包
        } else if (result == DecodeResult::kInvalidHeader) {
            continue; // 继续循环
        } else if (result == DecodeResult::kNeedMoreData) {
            break; // 跳出 while 循环，等下次 EPOLLIN。
        }
    }
}

void ReactorServer::HandleWrite(int client_fd) {
    auto it = connections_.find(client_fd);
    if (it == connections_.end()) {
        CloseConnection(client_fd); 
        return; // 连接可能已经被关闭
    }
    Connection* conn = it->second.get();
    if(!conn->FlushTx()) {
        CloseConnection(client_fd);
        return; // 连接已关闭，退出
    }
    if (!conn->HasPendingTx()) {
            struct epoll_event ev{};
            ev.events = EPOLLIN;
            ev.data.fd = client_fd;
            ::epoll_ctl(epoll_fd_, EPOLL_CTL_MOD, client_fd, &ev);
    }
}

void ReactorServer::HandleWakeup() {
    uint64_t counter;
    ::read(wakeup_fd_, &counter, sizeof(counter)); // 清零计数器
    std::queue<std::pair<int, std::vector<uint8_t>>> local_queue;
    {
        std::lock_guard<std::mutex> lock(resp_mutex_);
        local_queue.swap(resp_queue_); 
    }

    while(!local_queue.empty()) {
        auto item = std::move(local_queue.front());  // 零拷贝偷出来变成独立对象！
        local_queue.pop();                           // 放心销毁队列里的空壳
        int client_fd = item.first;
        std::vector<uint8_t>& bytes = item.second;

        auto it = connections_.find(client_fd);
        if (it != connections_.end()) {          // 确认连接还在
            Connection* conn = it->second.get();
            if (!conn->AppendTxData(std::move(bytes))) {
            CloseConnection(client_fd);  // 慢消费者积压超限，主动断连防 OOM
            continue;
            }
            
            if (conn->FlushTx()== false) {
                CloseConnection(client_fd);
                continue; // 连接已关闭，跳过后续处理
            } 
            if (conn->HasPendingTx()) {
                struct epoll_event ev{};
                ev.events = EPOLLIN | EPOLLOUT;
                ev.data.fd = client_fd;
                ::epoll_ctl(epoll_fd_, EPOLL_CTL_MOD, client_fd, &ev);
               
            } 
        }
    }
}

void ReactorServer::CloseConnection(int client_fd) {
    epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, client_fd, nullptr);
    if(connections_.erase(client_fd)) {
        active_conns_.fetch_sub(1);
    }
}

void ReactorServer::SweepTimeoutConnections() {
    std::vector<int> timeout_fds;
    for (const auto& pair : connections_) {
        const auto& conn = pair.second;
        if (conn->IdleSeconds() > config_.heartbeat_timeout_sec) {
            timeout_fds.push_back(pair.first);
        }
    }
    for (int fd : timeout_fds) {
        CloseConnection(fd);//遍历时删除元素会导致迭代器失效，所以先收集 fd 再统一删除
    }
}

Frame ReactorServer::ProcessRequest(const Frame& req) { 
    Frame resp;
    resp.version = kProtocolVersionV1;
    resp.cmd = static_cast<uint8_t>(req.cmd | static_cast<uint8_t>(Command::kResponseMask));
    resp.seq = req.seq;  //小端序

    if (req.cmd == static_cast<uint8_t>(Command::kHeartbeatReq)) {//心跳包
    uint32_t uptime = 0;

    FILE* fp = std::fopen("/proc/uptime", "r");
    if (fp == nullptr) {
        resp.payload.push_back(static_cast<uint8_t>(StatusCode::kErrHalFailed));
        return resp;
    }else if(std::fscanf(fp, "%" SCNu32, &uptime) != 1){
        resp.payload.push_back(static_cast<uint8_t>(StatusCode::kErrHalFailed));
        std::fclose(fp); 
        return resp;
    }else{
        std::fclose(fp);
        resp.payload.push_back(static_cast<uint8_t>(StatusCode::kOk));
        resp.payload.push_back(static_cast<uint8_t>((uptime >> 24) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((uptime >> 16) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((uptime >> 8) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>(uptime & 0xFF));
        return resp;
    }
    }

    else if (req.cmd == static_cast<uint8_t>(Command::kSysStatusReq)) {
    hal_sys_status_t status;
    if (hal_get_sys_status(&status) == 0) {
        resp.payload.push_back(static_cast<uint8_t>(StatusCode::kOk));
        resp.payload.push_back(static_cast<uint8_t>((status.cpu_temp_millic >> 24) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((status.cpu_temp_millic >> 16) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((status.cpu_temp_millic >> 8) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>(status.cpu_temp_millic & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((status.mem_total_kb >> 24) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((status.mem_total_kb >> 16) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((status.mem_total_kb >> 8) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>(status.mem_total_kb & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((status.mem_avail_kb >> 24) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((status.mem_avail_kb >> 16) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>((status.mem_avail_kb >> 8) & 0xFF));
        resp.payload.push_back(static_cast<uint8_t>(status.mem_avail_kb & 0xFF));
        return resp;
    } else {
        resp.payload.push_back(static_cast<uint8_t>(StatusCode::kErrHalFailed));
        return resp;
    }
    }

    else if (req.cmd == static_cast<uint8_t>(Command::kLedControlReq)) {
    if (req.payload.size() != 2) {
        resp.payload.push_back(static_cast<uint8_t>(StatusCode::kErrInvalidParam));
        return resp;
    }else{
        uint8_t led_id = req.payload[0];
        uint8_t state = req.payload[1];
        uint8_t actual_state;
        if (hal_set_led(led_id, state, &actual_state) == 0) {
            resp.payload.push_back(static_cast<uint8_t>(StatusCode::kOk));
            resp.payload.push_back(led_id);
            resp.payload.push_back(actual_state);
            return resp;
        } else {
            resp.payload.push_back(static_cast<uint8_t>(StatusCode::kErrHalFailed));
            return resp;
        }
    }
    }

    else if (req.cmd == static_cast<uint8_t>(Command::kGatewayStatsReq)) {
    resp.payload.push_back(static_cast<uint8_t>(StatusCode::kOk));
    uint32_t active_connections = active_conns_.load();
    uint32_t rx_frames = rx_frames_.load();
    uint32_t crc_errors = crc_errors_.load();
    resp.payload.push_back(static_cast<uint8_t>((active_connections >> 8) & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>(active_connections & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>((rx_frames >> 24) & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>((rx_frames >> 16) & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>((rx_frames >> 8) & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>(rx_frames & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>((crc_errors >> 24) & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>((crc_errors >> 16) & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>((crc_errors >> 8) & 0xFF));
    resp.payload.push_back(static_cast<uint8_t>(crc_errors & 0xFF));
    return resp;
    }

    else {
    resp.payload.push_back(static_cast<uint8_t>(StatusCode::kErrUnknownCmd));
    return resp;
    } 
}

void ReactorServer::PostResponse(int client_fd, std::vector<uint8_t> encoded_frame) {
    {
        std::lock_guard<std::mutex> lock(resp_mutex_);
        resp_queue_.emplace(client_fd, std::move(encoded_frame));
    }
    uint64_t one = 1;
    ::write(wakeup_fd_, &one, sizeof(one));
}

}  // namespace gateway
