#include "net/connection.hpp"

#include <unistd.h>

namespace gateway {

Connection::Connection(int fd)
    : fd_(fd), last_active_(std::chrono::steady_clock::now()) {}

Connection::~Connection() {
    // RAII 自动释放：只要 Connection 对象被从 map 中删除，立刻自动关闭底层 socket fd
    if (fd_ >= 0) {
        ::close(fd_);
        fd_ = -1;
    }
}

void Connection::AppendTxData(std::vector<uint8_t> data) {
    if (!data.empty()) {
        tx_queue_.push_back(std::move(data));
    }
}

bool Connection::HasPendingTx() const {
    return !tx_queue_.empty();
}

bool Connection::FlushTx() {
    // TODO (第 4 关：把待发送队列里的数据非阻塞地发出去)：
    // 为什么要写循环和 tx_head_offset_？
    // 因为在非阻塞模式下，你想发 1000 字节，内核发送缓冲区可能只剩 300 字节空间，
    // 此时 write() 会返回 300（只发出去了一部分），剩下 700 字节不能丢，必须记下偏移等下次可写再发！
    //
    // 实现步骤：
    // while (!tx_queue_.empty()) {
    //     const auto& front = tx_queue_.front();
    //     size_t remaining = front.size() - tx_head_offset_;
    //     ssize_t n = ::write(fd_, front.data() + tx_head_offset_, remaining);
    //     if (n > 0) {
    //         tx_head_offset_ += static_cast<size_t>(n);
    //         if (tx_head_offset_ == front.size()) {
    //             // 这一包全发完了，弹出队头，偏移归零，继续发下一包
    //             tx_queue_.pop_front();
    //             tx_head_offset_ = 0;
    //         }
    //     } else if (n < 0 && errno == EINTR) {
    //         continue;  // 被系统信号短暂打断，重新 write
    //     } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
    //         break;     // 内核发送缓冲区暂时满了，不是错误！退出循环等待下次 EPOLLOUT 事件
    //     } else {
    //         return false;  // 真正的写入错误（比如对端已经断开），通知上层关闭连接
    //     }
    // }
    return true;
}

void Connection::UpdateLastActive() {
    last_active_ = std::chrono::steady_clock::now();
}

int64_t Connection::IdleSeconds() const {
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration_cast<std::chrono::seconds>(now - last_active_).count();
}

}  // namespace gateway
