#include "concurrency/thread_pool.hpp"

namespace gateway {

ThreadPool::ThreadPool(size_t num_threads) {
    if (num_threads == 0) {
        num_threads = 1; 
    }
    for (size_t i = 0; i < num_threads; ++i) {
        workers_.emplace_back(&ThreadPool::WorkerLoop, this);
    }
}

ThreadPool::~ThreadPool() {
    Stop();
}

bool ThreadPool::Submit(std::function<void()> task) {
    {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_.load()) {
        return false;  
    }
    tasks_.push(std::move(task));
    }
    cv_.notify_one(); 
    return true;
}

void ThreadPool::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_); // 1. 在锁保护下把 stopping_.store(true)（防止竞争造成丢唤醒）；
        stopping_.store(true);
    }
    cv_.notify_all();
    for(size_t i = 0; i < workers_.size(); ++i) {
        if (workers_[i].joinable()) {
            workers_[i].join();
        }
    }
    workers_.clear();
}

void ThreadPool::WorkerLoop() {
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this]() { return stopping_.load() || !tasks_.empty(); });//空且没有停止就阻塞等待
            if (stopping_.load() && tasks_.empty()) {
                return;  // 下班了且活都干完了，退出线程
            }
            task = std::move(tasks_.front());
            tasks_.pop();
        }  
        if (task) {
            task();  // 无锁状态下并发执行真正的业务任务
        }
    }
}

}  // namespace gateway
