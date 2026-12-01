# 零基础防劝退闯关指南（不要一次看全部代码！）

看到整个工程有十几个文件、满屏陌生概念（Reactor、eventfd、RingBuffer、CRC16）感到发懵是非常正常的。  
**核心原则：千万不要试图一次性读懂所有文件！**

请把项目拆成 **5 个完全独立的小关卡**。在当前关卡时，**把其他关卡的文件全部当成空气**，只专心搞定眼前这 1～2 个文件！

---

## 第一关：环形缓冲区（预计 1～2 天）

- **只看这两个文件**：
  - `include/protocol/ring_buffer.hpp`
  - `src/protocol/ring_buffer.cpp`
- **只需掌握的知识点**：纯数据结构基础（循环数组取模运算 `pos = (pos + 1) % capacity`），完全不涉及 Linux 网络和多线程！
- **通关技巧**：
  - 刚开始不要纠结“用两次 `memcpy` 优化速度”！先用最笨、最直观的 `for` 循环一个字节一个字节写和读，确保逻辑 100% 正确。
  - 在 `test` 文件夹里写个 20 行的小 `main()` 测一下：写 10 字节 -> 偷看 4 字节 -> 消费 4 字节 -> 再写到绕回数组开头，验证数据全对就算通关！

---

## 第二关：二进制打包、拆包与 CRC16（预计 2～3 天）

- **只看这三个文件**：
  - `docs/protocol.md`
  - `include/protocol/frame_codec.hpp`
  - `src/protocol/frame_codec.cpp`
- **只需补的 2 个知识点**（半小时就能懂）：
  1. **大小端与位运算拆装整数**：怎么把一个 `uint16_t` 拆成高 8 位 `(val >> 8) & 0xFF` 和低 8 位 `val & 0xFF`，以及怎么拼回来 `(hi << 8) | lo`。
  2. **CRC-16/MODBUS 算法**：固定 8 行位运算代码，背不下来直接查标准公式抄进去理解即可。
- **通关标准**：写个小测试，把 `Encode()` 生成的字节故意切成 2 字节一段喂给 `RingBuffer`，调用 `TryDecode()` 能完美还原出原来的 `Frame`！

---

## 第三关：线程池 + 纯 C 硬件读写（预计 2 天）

- **只看这两组文件**：
  - `include/concurrency/thread_pool.hpp` + `src/concurrency/thread_pool.cpp`
  - `include/hal/hal_device.h` + `src/hal/hal_sysfs.c`
- **只需掌握的知识点**：
  - `ThreadPool` 就是你刚刚写完的 `test1.cpp`！把 `std::queue<int>` 换成 `std::queue<std::function<void()>>`，把 `int value = q.front()` 换成 `auto task = std::move(tasks_.front())`，解锁后调用 `task()` 即可。
  - `hal_sysfs.c` 就是你野火基础篇学过的 Linux 文件读写（`fopen`/`fscanf` 读 `/proc/meminfo` 和温度文件，写 `"0"`/`"1"` 到 LED 文件）。

---

## 第四关：epoll 单 Reactor 网络引擎（预计 4～5 天，本项目最核心一关）

- **只看这两组文件**：
  - `include/net/connection.hpp` + `src/net/connection.cpp`
  - `include/net/reactor_server.hpp` + `src/net/reactor_server.cpp`
- **只需按顺序新学 3 个小概念**（别一口气全看，逐个击破）：
  1. **非阻塞 Socket 与 `EAGAIN`**：用 `fcntl` 给 fd 加上 `O_NONBLOCK` 标志。普通阻塞 `read()` 没数据时卡死；非阻塞 `read()` 没数据时立刻返回 `-1` 且 `errno == EAGAIN`（这不是出错，只是告诉你“现在没数据了，下次再读”）。
  2. **水平触发（LT）的 `epoll`**：本项目默认用**更简单、不易漏事件**的 LT 模式（野火里学过的就是默认 LT 模式）。
  3. **`eventfd` 跨线程唤醒**：Linux 特有的极简通知机制——`int efd = eventfd(0, EFD_NONBLOCK);` 把它像普通 socket 一样丢进 `epoll`。工作线程往它 `write()` 一个 `uint64_t` 整数 `1`，主线程沉睡的 `epoll_wait` 就会立刻醒过来！
- **通关技巧（强烈推荐分两步走）**：
  - **4A 步**：先别管线程池和 `eventfd`！在 `HandleRead()` 里拆出帧后，直接原地同步调用 `ProcessRequest()` 并直接发回给客户端，先把单线程 `epoll` 跑通！
  - **4B 步**：跑通后，再把 `ProcessRequest()` 丢进 `ThreadPool` + 用 `eventfd` 唤醒主线程回包——难度瞬间减半！

---

## 第五关：工程化外壳与压测（预计 3～4 天）

- **只看这些文件**：`src/common/config.cpp`、`src/main.cpp`、`third_party/README.md`、`tests/README.md`
- **任务**：引入 `cJSON` 读配置、引入 `log.c` 打日志、加守护进程模式、写个 Python 脚本狂发粘包/半包压测并跑 ASan 验收！
