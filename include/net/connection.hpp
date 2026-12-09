#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <vector>

#include "common/noncopyable.hpp"
#include "protocol/ring_buffer.hpp"

namespace gateway {

/**
 * @brief 单个 TCP 客户端连接对象
 *
 * 为什么要给每个客户端封装一个 Connection 类？
 * 在 epoll 多并发服务器里，可能同时连着 50 个客户端。
 * 每个客户端都有自己独立的：
 * 1. socket 文件描述符 fd_（析构时通过 RAII 自动 close，绝不泄漏 fd）
 * 2. 接收环形缓冲区 rx_buffer_（互不干扰地处理各自的半包/粘包）
 * 3. 待发送队列 tx_queue_（非阻塞写遇到内核缓冲区满 EAGAIN 时，把没发完的数据暂存起来）
 * 4. 最近活跃时间 last_active_（用于心跳超时巡检，踢掉死连接）
 *
 * 并发规则：Connection 只允许由主 Reactor 线程访问，工作线程绝不直接碰它。
 */
class Connection : private NonCopyable {
public:
    explicit Connection(int fd);
    ~Connection();  // RAII：析构时自动关闭 fd_

    int fd() const { return fd_; }
    RingBuffer& rx_buffer() { return rx_buffer_; }

    // 把准备回复给这个客户端的一帧字节数据，追加到待发送队列末尾
    bool AppendTxData(std::vector<uint8_t> data);

    // 检查是否还有没发完的数据（如果为 true，需要给 epoll 加上 EPOLLOUT 关注可写事件）
    bool HasPendingTx() const;

    /**
     * @brief 尝试把待发送队列里的数据非阻塞地 write() 到内核发送缓冲区
     * @return true  正常（要么全发完了，要么遇到 EAGAIN 暂时发不进去需要等下次 EPOLLOUT）
     * @return false 发生了不可恢复的写入错误（如对端断开 EPIPE/ECONNRESET），应关闭该连接
     */
    bool FlushTx();

    // 收到合法数据包时调用，刷新最后活跃时间戳
    void UpdateLastActive();

    // 返回该连接已经有多少秒没有收到任何消息了
    int64_t IdleSeconds() const;
    static constexpr size_t kMaxTxQueueBytes = 256 * 1024;  // 单连接发送队列上限 256 KB

private:
    size_t tx_bytes_ = 0;                                 // 当前待发送队列里尚未发出的总字节数
    int fd_;                                              // 客户端对应的 socket fd
    RingBuffer rx_buffer_;                                // 该连接专属的接收环形缓冲区
    std::deque<std::vector<uint8_t>> tx_queue_;           // 待发送数据包队列（双端队列，头删效率高）
    size_t tx_head_offset_ = 0;                           // 队头那一包已经成功发出去的字节偏移（处理“只发出去一半”的情况）
    std::chrono::steady_clock::time_point last_active_;   // 单调时钟时间戳（不受系统改时间影响）
};

}  // namespace gateway
