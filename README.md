# i.MX6ULL Edge Gateway (V1 -> V2)

基于 NXP i.MX6ULL 嵌入式 Linux 平台的轻量级边缘网关项目。  
应用层采用 **现代 C++11**（RAII、智能指针、移动语义、多线程同步）实现 **单 Reactor + 固定线程池** 网络架构；底层硬件抽象层（HAL）采用 **纯 C** 接口，V1 阶段通过 Linux `sysfs` 与 `/proc` 访问硬件与系统状态，V2 阶段可零改动替换为自研 Linux 字符/I2C/SPI 驱动，并预留 SQLite 弱网离线缓存与 MQTT 上云扩展位。

---

## 1. 核心特性（V1 已完成）

- **高并发网络层（`ReactorServer` + `Connection`）**
  - 单线程非阻塞 `epoll`（LT 模式）统一负责所有客户端 `socket fd` 的读写与关闭，彻底杜绝多线程并发操作同一 socket 引发的竞态与 fd 复用串台。
  - 基于 `eventfd`（`wakeup_fd_`）实现工作线程到主 Reactor 线程的毫秒级跨线程回包唤醒与 `Stop()` 0 ms 优雅停机。
  - 按需动态开关 `EPOLLOUT` 监听，结合 `tx_head_offset_` 完整处理非阻塞写半包（`EAGAIN`）。
  - 针对嵌入式内存受限场景，为单连接发送队列实现 **`tx_bytes_`（256 KB）高水位上限保护**，主动断开慢消费者以防 OOM。
  - 基于单调时钟 `std::chrono::steady_clock` 实现心跳超时巡检，不受 NTP 系统校时跳变影响。
- **二进制通信协议（`RingBuffer` + `FrameCodec`）**
  - 两段 `memcpy` 优化的环形字节缓冲区；支持大端序编解码、CRC-16/MODBUS 校验、粘包/半包拆分以及脏数据/坏帧滑窗重同步。
  - 支持心跳（`0x01`）、系统状态查询（`0x02`）、板载 LED 控制（`0x03`）、网关运行统计（`0x04`）四类业务指令及通用错误码。
- **工程化与稳定性**
  - 集成 `cJSON` 解析 JSON 配置文件（`unique_ptr` 自定义删除器防泄漏）与 `rxi/log.c` 线程安全分级日志落盘。
  - 支持 `--config` 指定配置路径与 `--daemon` 守护进程模式；正确处理 `SIGINT`/`SIGTERM` 优雅退出并忽略 `SIGPIPE` 防止异常断连导致进程崩溃。
  - 全套模块与端到端压测均在 **AddressSanitizer（ASan）** 下通过 **0 内存泄漏、0 越界、0 Use-After-Free** 验收。

---

## 2. 目录结构

```text
linux-edge-gateway/
├── CMakeLists.txt                  # 主构建脚本（支持 x86 ASan 调试与 ARM 交叉编译）
├── cmake/
│   └── arm-imx6ull-toolchain.cmake # i.MX6ULL 交叉编译工具链配置
├── config/
│   └── gateway.json                # 网关默认配置文件
├── docs/
│   ├── architecture.md             # 系统架构、模块职责与 V2 演进蓝图
│   ├── protocol.md                 # 自定义二进制通信协议 V1 规格书
│   ├── learning_roadmap.md         # 分阶段实现与验收路线
│   └── cpp11_cheatsheet.md         # 项目所需 C++11 核心语法速查
├── include/
│   ├── common/                     # NonCopyable 基类与配置结构体
│   ├── protocol/                   # RingBuffer 与 FrameCodec 接口
│   ├── net/                        # Connection 与 ReactorServer 接口
│   ├── concurrency/                # ThreadPool 接口
│   └── hal/                        # 纯 C 硬件抽象层接口（驱动插槽）
├── src/                            # 各模块源码与 main.cpp 入口
├── third_party/
│   ├── cjson/                      # cJSON 源码
│   └── log/                        # rxi/log.c 源码
└── tests/
    ├── test_ring_buffer.cpp        # RingBuffer 随机压力测试
    ├── test_frame_codec.cpp        # 粘包/半包/脏数据/CRC 篡改测试
    ├── test_thread_pool.cpp        # 线程池高并发与竞态测试
    ├── test_hal_sysfs.cpp          # sysfs 降级、/proc/meminfo 与模拟节点测试
    ├── test_reactor_server.cpp     # Reactor 全链路并发、超时踢人与优雅停机测试
    └── e2e_stress_test.py          # Python 20 客户端 1000 帧并发与 RST 强断压测
```

---

## 3. 构建与运行

### 3.1 x86 Linux / WSL2 构建（推荐开启 ASan）

```bash
cmake -B build_asan -DCMAKE_BUILD_TYPE=Debug -DENABLE_ASAN=ON
cmake --build build_asan -j$(nproc)

# 确保日志目录存在后启动网关
mkdir -p logs
./build_asan/edge_gateway --config config/gateway.json

# 或以守护进程模式在后台运行
./build_asan/edge_gateway --config config/gateway.json --daemon
```

### 3.2 i.MX6ULL 开发板交叉编译

```bash
cmake -B build-arm -DCMAKE_TOOLCHAIN_FILE=cmake/arm-imx6ull-toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-arm -j$(nproc)
scp build-arm/edge_gateway config/gateway.json root@<BOARD_IP>:/root/gateway/
```

---

## 4. 测试与验收

### 4.1 运行全部 C++ 单元与集成测试（ASan 全绿）

```bash
./build_asan/test_ring_buffer
./build_asan/test_frame_codec
./build_asan/test_thread_pool
./build_asan/test_hal_sysfs
./build_asan/test_reactor_server
```

### 4.2 运行 Python 端到端并发与异常压测

```bash
# 终端 1：启动边缘网关（默认监听 0.0.0.0:9000）
./build_asan/edge_gateway --config config/gateway.json

# 终端 2：执行端到端压测（4 条命令 + 5 帧粘包 + 逐字节半包 + 脏数据/坏 CRC + 20 并发 1000 帧 + RST 强断）
python3 tests/e2e_stress_test.py
```

---

## 5. V1 验收里程碑

- [x] **协议与缓冲层**：`RingBuffer`（两段 `memcpy` 优化）与 `FrameCodec`（大端序 + CRC16/MODBUS + 滑窗重同步）。
- [x] **并发与硬件抽象层**：`ThreadPool` 固定线程池与 `hal_sysfs.c`（温度/内存读取、LED 控制与 x86 优雅降级）。
- [x] **网络核心层**：`Connection`（非阻塞发送队列 + 256 KB 高水位防 OOM）与 `ReactorServer`（`epoll` + `eventfd` + 心跳超时清理）。
- [x] **工程化与整机压测**：`cJSON` 配置加载、`log.c` 日志落盘、`--daemon` 守护进程、信号优雅退出、Python 1000 帧并发/异常压测与 ASan 0 泄漏验收。

---

## 6. V2 升级路线（后续规划）

1. **自研驱动替换**：新增 `src/hal/hal_driver.c`，对接自研 I2C/SPI 传感器字符设备驱动，替换 `hal_sysfs.c`，上层业务代码零改动。
2. **弱网容灾与上云**：新增 `storage`（SQLite 定长离线缓存）与 `cloud`（MQTT 客户端、断网重连、QoS、遗嘱消息）模块，实现端云协同。
