#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gateway {

/**
 * @brief 固定容量的字节环形缓冲区（RingBuffer / 循环队列）
 *
 * 为什么 TCP 接收数据需要环形缓冲区？
 * TCP 是“字节流”协议，没有天然的消息边界：
 * - 半包：一次 read() 可能只收到半个数据包，必须先存起来等剩下的数据到达；
 * - 粘包：一次 read() 可能同时收到 3 个数据包，拆完第 1 个后，后面 2 个还得留在缓冲区里。
 *
 * 如果用普通数组，每次消费完头部数据都要把后面几千字节往前 memmove，效率很低。
 * 环形缓冲区把数组首尾相连，用 read_pos_（读下标）和 write_pos_（写下标）循环移动，
 * 就能做到 O(1) 写入和消费，不需要反复搬移数据。
 */
class RingBuffer {
public:
    // explicit 防止隐式类型转换（例如禁止把一个整数 100 悄悄自动转成 RingBuffer 对象）
    explicit RingBuffer(size_t capacity = 16384);

    /**
     * @brief 往缓冲区尾部写入数据
     * @param data 待写入字节数组的起始地址
     * @param len  希望写入的字节数
     * @return     实际写入的字节数（如果剩余空间不够，可能小于 len）
     */
    size_t Write(const uint8_t* data, size_t len);

    /**
     * @brief “偷看”缓冲区里的数据（只拷贝出来查看，不删掉原数据）
     *
     * 为什么拆包要先 Peek 而不是直接 Read？
     * 因为我们需要先看前 8 个字节的帧头，算出这一整帧有多长；
     * 如果发现后面数据还没收全（半包），数据必须原封不动留在缓冲区里等下次再来！
     *
     * @param out    用来接收偷看结果的外部数组
     * @param len    想偷看多少字节
     * @param offset 从当前读指针往后偏移多少字节开始看（默认为 0，即从头看）
     * @return true  缓冲区数据足够，已拷贝到 out
     * @return false 缓冲区可读数据不足 offset + len 字节
     */
    bool Peek(uint8_t* out, size_t len, size_t offset = 0) const;

    /**
     * @brief 消费（丢弃）头部指定长度的数据
     * 当确认一帧已经完整取出，或者发现开头是无效脏字节时调用。
     */
    void Consume(size_t len);

    // 清空整个缓冲区（复位读写下标）
    void Clear();

    size_t ReadableBytes() const;  // 当前缓冲区里存了多少有效字节等待读取
    size_t WritableBytes() const;  // 当前还剩多少空闲字节可以写入
    size_t Capacity() const;       // 缓冲区总容量

private:
    std::vector<uint8_t> buffer_;  // 底层连续内存空间（用 vector 自动管理内存，无需手动 delete）
    size_t read_pos_ = 0;          // 下一次读取数据的起始下标 [0, capacity - 1]
    size_t write_pos_ = 0;         // 下一次写入数据的起始下标 [0, capacity - 1]
    size_t size_ = 0;              // 当前已存储的有效字节数（单独记录 size_ 可以轻松区分“空”和“满”）
};

}  // namespace gateway
