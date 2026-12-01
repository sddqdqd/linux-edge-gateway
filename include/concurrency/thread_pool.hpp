#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <queue>
#include <thread>
#include <vector>

#include "common/noncopyable.hpp"

namespace gateway {

/**
 * @brief 固定大小的 C++11 线程池
 *
 * 其实就是你刚刚写完的 test1.cpp（生产者-消费者模型）的“实战升级版”！
 * 区别只在于：
 * - test1.cpp 队列里存的是 int；
 * - 线程池队列里存的是 std::function<void()>（也就是一个个封装好的可执行任务/Lambda函数）。
 *
 * 作用：主线程（epoll）收完完整帧后，把耗时的业务处理扔进线程池异步执行，
 * 避免读取硬件或处理业务时把整个网络收发卡死。
 */
class ThreadPool : private NonCopyable {
public:
    // 构造时启动 num_threads 个工作线程，全部进入 WorkerLoop() 待命
    explicit ThreadPool(size_t num_threads);

    // 析构时自动调用 Stop()，确保所有子线程安全 join 回收，不会崩溃
    ~ThreadPool();

    /**
     * @brief 往任务队列提交一个任务（生产者）
     * @param task 无参无返回值的可调用对象（通常用 Lambda 表达式包装）
     * @return true  投递成功
     * @return false 线程池已经停止，拒绝接收新任务
     */
    bool Submit(std::function<void()> task);

    // 优雅停机：通知所有工作线程处理完剩余任务后退出，并等待全部 join 完成
    void Stop();

private:
    // 每个工作线程循环执行的函数（消费者）
    void WorkerLoop();

    std::vector<std::thread> workers_;          // 存放所有工作线程对象
    std::queue<std::function<void()>> tasks_;   // 共享任务队列
    std::mutex mutex_;                          // 保护任务队列的互斥锁
    std::condition_variable cv_;                // 任务队列有新任务或停机时用来唤醒工作线程
    std::atomic<bool> stopping_{false};         // 停机标志位
};

}  // namespace gateway
