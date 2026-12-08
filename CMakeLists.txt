cmake_minimum_required(VERSION 3.10)
project(imx6ull_edge_gateway VERSION 0.1.0 LANGUAGES C CXX)

# 强制使用 C11 和 C++11 标准（兼容 i.MX6ULL 配套交叉编译链）
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# 自动生成 compile_commands.json，供 VS Code 的 clangd 插件实现精准跳转和补全
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 可选开关：开启 AddressSanitizer（在 x86 WSL/Ubuntu 调试时强烈建议开启，自动抓内存泄漏和越界）
option(ENABLE_ASAN "Enable AddressSanitizer (recommended for x86 host debugging)" OFF)

# 开启严格编译警告，尽早把潜在 Bug 消灭在编译阶段
add_compile_options(-Wall -Wextra -Wpedantic)

if(ENABLE_ASAN)
    message(STATUS "AddressSanitizer enabled")
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
    add_link_options(-fsanitize=address)
endif()

# 查找系统线程库（Linux 下对应 -pthread）
find_package(Threads REQUIRED)

# 指定头文件搜索目录
include_directories(
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party
)

# 参与编译的源文件列表
set(GATEWAY_SOURCES
    src/main.cpp
    src/common/config.cpp
    src/protocol/ring_buffer.cpp
    src/protocol/frame_codec.cpp
    src/net/connection.cpp
    src/net/reactor_server.cpp
    src/concurrency/thread_pool.cpp
    src/hal/hal_sysfs.c
)

# TODO (第 5 关)：下载 cJSON 和 rxi/log.c 放进 third_party/ 后，取消下方注释或手动加入：
#     third_party/cjson/cJSON.c
#     third_party/log/log.c

# 生成最终可执行文件 edge_gateway
add_executable(edge_gateway ${GATEWAY_SOURCES})

# 链接线程库
target_link_libraries(edge_gateway PRIVATE Threads::Threads)

# 打印当前构建信息，方便确认是 x86 本机编译还是 ARM 交叉编译
message(STATUS "Build type       : ${CMAKE_BUILD_TYPE}")
message(STATUS "C compiler       : ${CMAKE_C_COMPILER}")
message(STATUS "C++ compiler     : ${CMAKE_CXX_COMPILER}")
message(STATUS "Target processor : ${CMAKE_SYSTEM_PROCESSOR}")




add_executable(test_ring_buffer
    tests/test_ring_buffer.cpp
    src/protocol/ring_buffer.cpp
)
add_executable(test_frame_codec
    tests/test_frame_codec.cpp
    src/protocol/frame_codec.cpp
    src/protocol/ring_buffer.cpp
)

add_executable(test_thread_pool
    tests/test_thread_pool.cpp
    src/concurrency/thread_pool.cpp
)
target_link_libraries(test_thread_pool PRIVATE Threads::Threads)

add_executable(test_hal_sysfs
    tests/test_hal_sysfs.cpp
    src/hal/hal_sysfs.c
)

add_executable(test_reactor_server
    tests/test_reactor_server.cpp
    src/net/reactor_server.cpp
    src/net/connection.cpp
    src/protocol/frame_codec.cpp
    src/protocol/ring_buffer.cpp
    src/concurrency/thread_pool.cpp
    src/hal/hal_sysfs.c
)
target_link_libraries(test_reactor_server PRIVATE Threads::Threads)
