#include <atomic>
#include <cassert>
#include <chrono>
#include <functional>
#include <iostream>
#include <thread>
#include <vector>

#include "concurrency/thread_pool.hpp"

using gateway::ThreadPool;

// 1. 基本功能与真并发性测试
static void TestBasicAndConcurrency() {
    ThreadPool pool(4);
    std::atomic<int> counter{0};

    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 4; ++i) {
        bool ok = pool.Submit([&counter]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
            counter.fetch_add(1);
        });
        assert(ok);
    }
    pool.Stop();
    auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                          std::chrono::steady_clock::now() - start)
                          .count();

    assert(counter.load() == 4);
    // 4 个 60ms 任务在 4 线程上并发执行，理论上约 60ms，应远小于串行的 240ms
    assert(elapsed_ms < 200);
    std::cout << "[PASS] TestBasicAndConcurrency (elapsed=" << elapsed_ms << "ms)\n";
}

// 2. 线程数为 0 时的边界兜底测试
static void TestZeroThreadsFallback() {
    ThreadPool pool(0);
    std::atomic<bool> executed{false};
    assert(pool.Submit([&executed]() { executed.store(true); }));
    pool.Stop();
    assert(executed.load());
    std::cout << "[PASS] TestZeroThreadsFallback\n";
}

// 3. 空任务防御测试（不应抛出 std::bad_function_call）
static void TestEmptyTaskSafe() {
    ThreadPool pool(2);
    std::function<void()> empty_task;
    assert(pool.Submit(empty_task));
    assert(pool.Submit(nullptr));

    std::atomic<int> normal_count{0};
    assert(pool.Submit([&normal_count]() { normal_count.fetch_add(1); }));
    pool.Stop();

    assert(normal_count.load() == 1);
    std::cout << "[PASS] TestEmptyTaskSafe\n";
}

// 4. Stop() 优雅停机（不丢已提交任务）、拒绝新任务及幂等性测试
static void TestGracefulStopAndIdempotent() {
    ThreadPool pool(4);
    const int total = 200;
    std::atomic<int> done{0};

    for (int i = 0; i < total; ++i) {
        assert(pool.Submit([&done]() {
            done.fetch_add(1);
        }));
    }

    // 立即调用 Stop()：已提交的 200 个任务必须全部执行完毕
    pool.Stop();
    assert(done.load() == total);

    // 停机后再提交必须返回 false，且不会执行
    bool ok = pool.Submit([&done]() { done.fetch_add(1); });
    assert(!ok);
    assert(done.load() == total);

    // 重复调用 Stop() 必须是安全幂等的（析构时还会再调一次）
    pool.Stop();
    pool.Stop();
    std::cout << "[PASS] TestGracefulStopAndIdempotent\n";
}

// 5. 多生产者高并发压测（8 个生产者并发提交 10000 个任务）
static void TestMultiProducerStress() {
    ThreadPool pool(4);
    const int num_producers = 8;
    const int tasks_per_producer = 1250;
    std::atomic<int> done{0};

    std::vector<std::thread> producers;
    for (int p = 0; p < num_producers; ++p) {
        producers.emplace_back([&pool, &done]() {
            for (int i = 0; i < tasks_per_producer; ++i) {
                bool ok = pool.Submit([&done]() {
                    done.fetch_add(1, std::memory_order_relaxed);
                });
                assert(ok);
            }
        });
    }

    for (auto& t : producers) {
        t.join();
    }
    pool.Stop();

    assert(done.load() == num_producers * tasks_per_producer);
    std::cout << "[PASS] TestMultiProducerStress (tasks=" << done.load() << ")\n";
}

// 6. Submit 与 Stop 并发竞争测试（凡返回 true 的任务绝不能丢失，且无死锁）
static void TestSubmitStopRace() {
    for (int round = 0; round < 30; ++round) {
        ThreadPool pool(4);
        std::atomic<int> accepted{0};
        std::atomic<int> executed{0};

        std::vector<std::thread> producers;
        for (int p = 0; p < 4; ++p) {
            producers.emplace_back([&pool, &accepted, &executed]() {
                for (int i = 0; i < 200; ++i) {
                    if (pool.Submit([&executed]() {
                            executed.fetch_add(1, std::memory_order_relaxed);
                        })) {
                        accepted.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            });
        }

        // 在生产者仍在提交时中途喊停
        std::this_thread::sleep_for(std::chrono::microseconds(200));
        pool.Stop();

        for (auto& t : producers) {
            t.join();
        }
        assert(accepted.load() == executed.load());
    }
    std::cout << "[PASS] TestSubmitStopRace (30 rounds)\n";
}

// 7. RAII 自动析构测试（不显式调用 Stop()）
static void TestRaiiDestructor() {
    std::atomic<int> done{0};
    {
        ThreadPool pool(3);
        for (int i = 0; i < 50; ++i) {
            assert(pool.Submit([&done]() { done.fetch_add(1); }));
        }
    }  // 离开作用域自动析构并等待全部任务完成
    assert(done.load() == 50);
    std::cout << "[PASS] TestRaiiDestructor\n";
}

int main() {
    TestBasicAndConcurrency();
    TestZeroThreadsFallback();
    TestEmptyTaskSafe();
    TestGracefulStopAndIdempotent();
    TestMultiProducerStress();
    TestSubmitStopRace();
    TestRaiiDestructor();
    std::cout << "ALL ThreadPool tests passed!\n";
    return 0;
}
