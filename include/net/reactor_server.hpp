#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <queue>
#include <unordered_map>
#include <utility>
#include <vector>

#include <sys/socket.h>
#include <fcntl.h>
#include <arpa/inet.h>   // htons, inet_addr, inet_pton
#include <netinet/in.h>  // struct sockaddr_in, INADDR_ANY
#include <sys/socket.h>  // socket, setsockopt, bind, listen, AF_INET, SOCK_STREAM
#include <sys/epoll.h>  
#include <sys/eventfd.h> // eventfd
#include <inttypes.h>

#include "common/config.hpp"
#include "common/noncopyable.hpp"
#include "concurrency/thread_pool.hpp"
#include "net/connection.hpp"
#include "protocol/frame_codec.hpp"
#include "hal/hal_device.h"

namespace gateway {

/**
 * @brief 单 Reactor + Worker 线程池网络服务端
 *
 * 你可以把整个类想象成一家餐厅：
 * - 主线程（Run 里的 epoll_wait）是“前台服务员”：只负责迎客（accept）、收点菜单（read+拆包）、端菜（write）；
 * - ThreadPool 是“后厨厨师”：只负责根据订单做菜（ProcessRequest 调硬件/算数据），绝不自己跑去大厅端菜；
 * - wakeup_fd_（Linux 的 eventfd）是“后厨出餐铃”：厨师做好菜放到出餐口（resp_queue_），按一下铃，
 *   前台服务员的 epoll_wait 立刻被唤醒，把菜安全地端给对应桌号的客人！
 *
 * 这样做最大的好处：同一个 socket 永远只有主线程一个人在读写，彻底消灭多线程同时读写 socket 的并发乱序 Bug。
 */
class ReactorServer : private NonCopyable {
public:
    explicit ReactorServer(const GatewayConfig& config);
    ~ReactorServer();

    // 初始化监听 socket、epoll 实例、eventfd 唤醒句柄以及线程池
    bool Init();

    // 启动主事件循环（会一直阻塞运行，直到收到 Ctrl+C 或调用 Stop()）
    void Run();

    // 线程安全 / 信号安全地请求停止服务器
    void Stop();

private:
    void HandleAccept();            // 处理新客户端连接（listen_fd_ 可读）
    void HandleRead(int client_fd); // 处理客户端发来的数据（client_fd 可读 -> 读进 RingBuffer -> 拆包）
    void HandleWrite(int client_fd);// 处理内核发送缓冲区腾出空间事件（client_fd 可写 -> 继续发残留数据）
    void HandleWakeup();            // 处理“后厨出餐铃”（wakeup_fd_ 可读 -> 取出回包队列发给客户端）
    void CloseConnection(int client_fd); // 从 epoll 移除并销毁 Connection（自动关闭 fd）
    void SweepTimeoutConnections(); // 定时巡检：踢掉超时未发心跳的僵尸连接

    // 真正干活的业务分发函数（在 ThreadPool 的工作线程中执行！）
    Frame ProcessRequest(const Frame& req);

    // 工作线程算完回包后调用：把回包塞进 resp_queue_，并按响 wakeup_fd_ 通知主线程发送
    void PostResponse(int client_fd, std::vector<uint8_t> encoded_frame);

    GatewayConfig config_;
    int listen_fd_ = -1;                 // 监听 socket
    int epoll_fd_ = -1;                  // epoll 实例 fd
    int wakeup_fd_ = -1;                 // eventfd，用于工作线程唤醒正在 epoll_wait 睡眠的主线程
    std::atomic<bool> running_{false};   // 主循环运行标志

    std::unique_ptr<ThreadPool> thread_pool_;  // 工作线程池（用 unique_ptr 管理生命周期）

    // 活跃连接表：用客户端 fd 作为 Key，O(1) 速度找到对应的 Connection 对象
    std::unordered_map<int, std::unique_ptr<Connection>> connections_;

    // 跨线程回包队列（“出餐口”）：存的是 <目标客户端fd, 打包好的响应字节流>
    std::mutex resp_mutex_;
    std::queue<std::pair<int, std::vector<uint8_t>>> resp_queue_;

    // 网关运行统计（原子变量，多线程读写无需加锁）
    std::atomic<uint32_t> rx_frames_{0};   // 累计成功接收的合法帧数
    std::atomic<uint32_t> crc_errors_{0};  // 累计检测到的 CRC 校验错误次数
    std::atomic<uint16_t> active_conns_{0}; // 累计活跃连接数
};

}  // namespace gateway
