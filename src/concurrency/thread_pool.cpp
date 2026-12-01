#include "concurrency/thread_pool.hpp"

namespace gateway {

ThreadPool::ThreadPool(size_t num_threads) {
    (void)num_threads;
    // TODO (第 3 关：启动工作线程)：
    // 提示：如果 num_threads == 0，可以保底设为 1。
    // 用 for 循环创建 num_threads 个 std::thread，放进 workers_ 里：
    //   workers_.emplace_back(&ThreadPool::WorkerLoop, this);
}

ThreadPool::~ThreadPool() {
    Stop();
}

bool ThreadPool::Submit(std::function<void()> task) {
    (void)task;
    // TODO (第 3 关：往任务队列塞一个任务，和你的 test1.cpp 里的 producer 一模一样！)：
    // 1. 加锁（局部作用域 { std::lock_guard<std::mutex> lock(mutex_); ... }）：
    //      如果 stopping_.load() 为 true，返回 false；
    //      tasks_.push(std::move(task));
    // 2. 离开锁作用域后，调用 cv_.notify_one() 唤醒一个空闲工作线程；
    // 3. 返回 true。
    return false;
}

void ThreadPool::Stop() {
    // TODO (第 3 关：安全停止线程池，注意要防止被重复调用两次)：
    // 1. 在锁保护下把 stopping_.store(true)（防止与 Submit 竞争造成丢唤醒）；
    // 2. 调用 cv_.notify_all() 唤醒所有沉睡的工作线程准备下班；
    // 3. 遍历 workers_，对每个 if (t.joinable()) t.join(); 等待它们全部安全退出；
    // 4. workers_.clear();
}

void ThreadPool::WorkerLoop() {
    // TODO (第 3 关：工作线程主循环，和你的 test1.cpp 里的 consumer 一模一样！)：
    // 千万记住之前 Code Review 强调的黄金法则——取完任务必须立刻解锁再去执行 task()！
    // while (true) {
    //     std::function<void()> task;
    //     {
    //         std::unique_lock<std::mutex> lock(mutex_);
    //         cv_.wait(lock, [this]() { return stopping_.load() || !tasks_.empty(); });
    //         if (stopping_.load() && tasks_.empty()) {
    //             return;  // 下班了且活都干完了，退出线程
    //         }
    //         task = std::move(tasks_.front());
    //         tasks_.pop();
    //     }  // <--- 离开这里立刻自动解锁！
    //     if (task) {
    //         task();  // 无锁状态下并发执行真正的业务任务
    //     }
    // }
}

}  // namespace gateway
