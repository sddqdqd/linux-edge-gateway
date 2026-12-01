#pragma once

namespace gateway {

/**
 * @brief 不可拷贝基类（经典 C++ 工程技巧）
 *
 * 为什么要写这个类？
 * 像 TCP 连接（持有 socket fd）、线程池（持有线程和锁）、epoll 服务器这类对象，
 * 都管理着底层独占的系统资源。如果不小心被拷贝（例如 Connection c2 = c1;），
 * 两个对象析构时会 close 同一个 fd，导致严重 Bug。
 *
 * 只要某个类继承自 NonCopyable（例如 class Connection : private NonCopyable），
 * 编译器就会自动禁止它的拷贝构造和赋值，省得在每个类里重复写 "= delete"。
 */
class NonCopyable {
protected:
    // 允许子类构造和析构，但不允许外部直接实例化 NonCopyable 本身
    NonCopyable() = default;
    ~NonCopyable() = default;

    // 显式删除拷贝构造函数和拷贝赋值运算符
    NonCopyable(const NonCopyable&) = delete;
    NonCopyable& operator=(const NonCopyable&) = delete;
};

}  // namespace gateway
