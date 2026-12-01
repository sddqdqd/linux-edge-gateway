#include "net/reactor_server.hpp"

#include <unistd.h>

namespace gateway {

ReactorServer::ReactorServer(const GatewayConfig& config) : config_(config) {}

ReactorServer::~ReactorServer() {
    Stop();
    if (wakeup_fd_ >= 0) ::close(wakeup_fd_);
    if (epoll_fd_ >= 0) ::close(epoll_fd_);
    if (listen_fd_ >= 0) ::close(listen_fd_);
}

bool ReactorServer::Init() {
    // TODO (第 4 关：初始化网络监听、epoll、eventfd 和线程池)：
    // 1. 创建监听 socket：socket(AF_INET, SOCK_STREAM, 0)
    //    - 设置端口复用 setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, ...)（防止重启报 Address already in use）
    //    - 用 fcntl 设置 O_NONBLOCK 非阻塞模式
    //    - bind() 绑定 config_.listen_ip 和 config_.listen_port，再 listen()
    // 2. 创建 epoll 实例：epoll_fd_ = epoll_create1(EPOLL_CLOEXEC);
    // 3. 创建跨线程唤醒句柄（第 4B 步用）：wakeup_fd_ = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    // 4. 用 epoll_ctl(ADD) 把 listen_fd_ 和 wakeup_fd_ 注册进 epoll_fd_，关注 EPOLLIN 事件；
    // 5. 创建线程池：thread_pool_.reset(new ThreadPool(config_.worker_threads));
    return true;
}

void ReactorServer::Run() {
    running_.store(true);
    // TODO (第 4 关：主事件循环)：
    // 准备 struct epoll_event events[64];
    // while (running_.load()) {
    //     // 设置 1000 毫秒超时：即使没人发消息，每 1 秒也能醒来一次检查有没有心跳超时的连接
    //     int nfds = epoll_wait(epoll_fd_, events, 64, 1000);
    //     if (nfds < 0) {
    //         if (errno == EINTR) continue;  // 被信号打断，检查 running_ 后继续或退出
    //         break;
    //     }
    //     for (int i = 0; i < nfds; ++i) {
    //         int fd = events[i].data.fd;
    //         uint32_t ev = events[i].events;
    //         if (fd == listen_fd_) {
    //             HandleAccept();
    //         } else if (fd == wakeup_fd_) {
    //             HandleWakeup();
    //         } else {
    //             if (ev & (EPOLLERR | EPOLLHUP)) {
    //                 CloseConnection(fd);
    //             } else {
    //                 if (ev & EPOLLIN)  HandleRead(fd);
    //                 // 注意：HandleRead 可能会把连接关掉，所以执行 HandleWrite 前要确认 fd 还在 connections_ 里
    //                 if ((ev & EPOLLOUT) && connections_.count(fd)) HandleWrite(fd);
    //             }
    //         }
    //     }
    //     SweepTimeoutConnections();
    // }
    running_.store(false);
}

void ReactorServer::Stop() {
    bool expected = true;
    // 原子地把 running_ 从 true 改成 false，只触发一次唤醒
    if (running_.compare_exchange_strong(expected, false)) {
        // TODO (第 4 关)：
        // 往 wakeup_fd_ 写入一个 uint64_t val = 1;（::write(wakeup_fd_, &val, sizeof(val))）
        // 这样正在 epoll_wait 里睡觉的主线程会立刻醒来并退出循环，不用傻等 1 秒超时！
    }
}

void ReactorServer::HandleAccept() {
    // TODO (第 4 关：接收新客户端连接)：
    // 1. 调用 accept(listen_fd_, ...) 拿到 client_fd（非阻塞模式下可用 while 循环把排队的新连接都接完，直到 EAGAIN）；
    // 2. 如果当前 connections_.size() >= config_.max_connections，直接 close(client_fd) 拒绝过载连接；
    // 3. 用 fcntl 把 client_fd 设为 O_NONBLOCK 非阻塞；
    // 4. 创建 std::unique_ptr<Connection> conn(new Connection(client_fd)) 放进 connections_；
    // 5. 用 epoll_ctl(ADD) 把 client_fd 加入 epoll_fd_，关注 EPOLLIN。
}

void ReactorServer::HandleRead(int client_fd) {
    (void)client_fd;
    // TODO (第 4 关：读取客户端数据并拆包分发)：
    // 1. 从 connections_ 找到对应的 Connection* conn；
    // 2. 用临时数组 uint8_t buf[4096] 调 ::read(client_fd, buf, sizeof(buf))：
    //    - n > 0：写入 conn->rx_buffer().Write(buf, n)；
    //    - n == 0：客户端正常关闭了连接 -> CloseConnection(client_fd) 并 return；
    //    - n < 0：如果是 EINTR/EAGAIN 说明暂时读完了，否则报错 -> CloseConnection(client_fd) 并 return。
    // 3. 在 while 循环里反复调用 FrameCodec::TryDecode(conn->rx_buffer(), frame) 拆粘包：
    //    - DecodeResult::kOk：
    //        conn->UpdateLastActive();
    //        rx_frames_.fetch_add(1);
    //        【第 4A 步先简化】：直接同步调用 Frame resp = ProcessRequest(frame); 打包发回去；
    //        【第 4B 步再升级】：把 ProcessRequest + Encode + PostResponse 打包成 Lambda 扔进 thread_pool_->Submit(...)！
    //    - DecodeResult::kCrcError：crc_errors_.fetch_add(1); 继续循环尝试解后面的包；
    //    - DecodeResult::kInvalidHeader：继续循环；
    //    - DecodeResult::kNeedMoreData：跳出 while 循环，等下次 EPOLLIN。
}

void ReactorServer::HandleWrite(int client_fd) {
    (void)client_fd;
    // TODO (第 4 关：内核发送缓冲区腾出空间时，继续发残留数据)：
    // 1. 找到 conn，调用 conn->FlushTx()：
    //    - 如果返回 false（写入出错）：CloseConnection(client_fd)；
    //    - 如果 !conn->HasPendingTx()（积压数据全发完了！）：
    //      用 epoll_ctl(MOD) 把关注事件改回只有 EPOLLIN（一定要去掉 EPOLLOUT，否则 LT 模式下会疯狂空转占满 100% CPU！）。
}

void ReactorServer::HandleWakeup() {
    // TODO (第 4B 步：响应“后厨出餐铃”，把工作线程算好的回包发给客户端)：
    // 1. 先从 wakeup_fd_ 读出一个 uint64_t 把计数器清零（否则 LT 模式下 epoll 会一直触发）；
    // 2. 加锁 resp_mutex_，用一个局部空队列 local_queue.swap(resp_queue_) 瞬间换出所有待发回包并立刻解锁；
    // 3. 遍历 local_queue 里的每一项 (client_fd, bytes)：
    //    - 去 connections_ 里找 client_fd（如果客户端在算业务期间已经断开了，找不到直接丢弃，绝对安全不会野指针！）；
    //    - conn->AppendTxData(std::move(bytes));
    //    - 立刻尝试 conn->FlushTx()；如果还没发完（conn->HasPendingTx()），就 epoll_ctl(MOD) 加上 EPOLLOUT！
}

void ReactorServer::CloseConnection(int client_fd) {
    (void)client_fd;
    // TODO (第 4 关：安全关闭连接)：
    // 1. epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, client_fd, nullptr);
    // 2. connections_.erase(client_fd);  // erase 会销毁 unique_ptr，触发 Connection::~Connection() 自动 close(fd)！
}

void ReactorServer::SweepTimeoutConnections() {
    // TODO (第 4 关：心跳超时巡检)：
    // 遍历 connections_，找出所有 IdleSeconds() > config_.heartbeat_timeout_sec 的 fd；
    // 注意：不要在 range-for 遍历 map 的同时直接 erase！可以先把超时的 fd 收集到 std::vector<int> 里，再统一 CloseConnection(fd)。
}

Frame ReactorServer::ProcessRequest(const Frame& req) {
    Frame resp;
    resp.version = kProtocolVersionV1;
    // 响应命令字 = 请求命令字 | 0x80（例如 0x01 -> 0x81）
    resp.cmd = static_cast<uint8_t>(req.cmd | static_cast<uint8_t>(Command::kResponseMask));
    resp.seq = req.seq;

    // TODO (第 4 关：根据 req.cmd 分发具体业务，详见 docs/protocol.md 第 4 节)：
    // - Command::kHeartbeatReq    (0x01): 填入 Status=kOk + 运行时长(uint32 大端)
    // - Command::kSysStatusReq    (0x02): 调用 hal_get_sys_status()，按大端填入温度和内存
    // - Command::kLedControlReq   (0x03): 检查载荷长度 == 2，调用 hal_set_led()，填入实际状态
    // - Command::kGatewayStatsReq (0x04): 填入活跃连接数、rx_frames_、crc_errors_
    // - 其他未知命令：填入 Status=kErrUnknownCmd
    resp.payload.push_back(static_cast<uint8_t>(StatusCode::kErrUnknownCmd));
    return resp;
}

void ReactorServer::PostResponse(int client_fd, std::vector<uint8_t> encoded_frame) {
    {
        std::lock_guard<std::mutex> lock(resp_mutex_);
        resp_queue_.emplace(client_fd, std::move(encoded_frame));
    }
    // TODO (第 4B 步)：
    // 往 wakeup_fd_ 写入 uint64_t one = 1;（::write(wakeup_fd_, &one, sizeof(one))）
    // 通知正在 epoll_wait 的主线程立刻来取回包并发送！
}

}  // namespace gateway
