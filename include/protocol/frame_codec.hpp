#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "protocol/ring_buffer.hpp"

namespace gateway {

// ================= 协议固定常量定义（详见 docs/protocol.md） =================
// constexpr 表示编译期常量，比传统 C 的 #define 更有类型安全
constexpr uint8_t kFrameMagicHigh = 0xAA;   // 帧头第 1 字节魔数
constexpr uint8_t kFrameMagicLow = 0x55;    // 帧头第 2 字节魔数
constexpr uint8_t kProtocolVersionV1 = 0x01;// 协议版本号 V1
constexpr size_t kFrameHeaderLen = 8;       // 帧头固定长度：Magic(2) + Ver(1) + Cmd(1) + Seq(2) + Len(2)
constexpr size_t kFrameCrcLen = 2;          // 帧尾校验码长度：CRC16(2)
constexpr size_t kFrameMinLen = kFrameHeaderLen + kFrameCrcLen;  // 空载荷时的最小合法帧长 = 10 字节
constexpr uint16_t kMaxPayloadLen = 4096;   // 载荷最大允许长度（防止恶意构造超大长度包撑爆内存）

/**
 * @brief 命令字枚举（C++11 强类型枚举 enum class，不会污染外层命名空间）
 * 使用时写成 Command::kHeartbeatReq，转为整数用 static_cast<uint8_t>(...)
 */
enum class Command : uint8_t {
    // ---- V1 阶段实现的请求命令 ----
    kHeartbeatReq = 0x01,     // 心跳包（检测客户端是否还活着）
    kSysStatusReq = 0x02,     // 查询板子系统状态（CPU 温度 + 内存）
    kLedControlReq = 0x03,    // 控制板载 LED 亮灭
    kGatewayStatsReq = 0x04,  // 查询网关运行统计（连接数、收包数、CRC 错误数）

    // ---- V2 阶段预留的请求命令（以后接自写驱动和 SQLite 缓存用） ----
    kSensorDataReq = 0x10,    // 读取自研 I2C/SPI 传感器数据
    kCacheStatusReq = 0x20,   // 查询离线缓存积压状态
    kCacheFlushReq = 0x21,    // 触发离线缓存补传

    // 响应命令字掩码：所有响应的 Cmd = 请求 Cmd | 0x80（例如 0x01 的响应是 0x81）
    kResponseMask = 0x80,
};

/**
 * @brief 响应帧载荷第 1 个字节的状态码
 */
enum class StatusCode : uint8_t {
    kOk = 0x00,              // 执行成功
    kErrUnknownCmd = 0x01,   // 不认识这个命令字
    kErrInvalidParam = 0x02, // 请求参数长度或数值不对
    kErrHalFailed = 0x03,    // 底层硬件读写失败
    kErrInternal = 0x04,     // 服务端内部异常
};

/**
 * @brief 解析完成后的单帧数据结构（内存里的结构化表示）
 */
struct Frame {
    uint8_t version = kProtocolVersionV1;
    uint8_t cmd = 0;
    uint16_t seq = 0;              // 请求序号，服务端回包时原样填回去，方便客户端对应是哪条请求的回复
    std::vector<uint8_t> payload;  // 变长数据载荷
};

/**
 * @brief 拆包尝试结果
 */
enum class DecodeResult {
    kOk,            // 成功解出一个完整的合法帧（已填入 out_frame，并从 RingBuffer 消费掉）
    kNeedMoreData,  // 数据还不够一帧（半包），调用方可以停止循环，等下次 epoll 读到更多数据再试
    kCrcError,      // 帧头对上了但 CRC16 校验失败（已丢弃 1 字节错位重同步，调用方应继续循环尝试）
    kInvalidHeader, // 版本号或长度字段非法（大概率是假帧头，已丢弃 1 字节重同步，调用方应继续循环尝试）
};

/**
 * @brief 二进制协议编解码器（纯静态工具类，不需要实例化对象）
 */
class FrameCodec {
public:
    /**
     * @brief 计算标准 CRC-16/MODBUS 校验值（多项式 0xA001，初始值 0xFFFF）
     * @param data 参与校验的数据首地址
     * @param len  参与校验的数据字节数
     * @return     16 位无符号校验码
     */
    static uint16_t CalcCrc16Modbus(const uint8_t* data, size_t len);

    /**
     * @brief 打包（编码）：把内存里的 Frame 结构体按大端字节序打包成可以直接 send() 的字节数组
     */
    static std::vector<uint8_t> Encode(const Frame& frame);

    /**
     * @brief 拆包（解码）：尝试从环形缓冲区里提取一帧完整且合法的数据
     *
     * 重要用法：因为可能发生 TCP 粘包（缓冲区里一口气来了 5 帧），
     * 调用方应该在 while 循环里反复调用 TryDecode，直到返回 kNeedMoreData 为止！
     */
    static DecodeResult TryDecode(RingBuffer& rb, Frame& out_frame);
};

}  // namespace gateway
