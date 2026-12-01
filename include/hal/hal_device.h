#ifndef GATEWAY_HAL_DEVICE_H
#define GATEWAY_HAL_DEVICE_H

#include <stdint.h>

/*
 * 为什么要加 extern "C"？
 * 本头文件会被两类文件包含：
 * 1. hal_sysfs.c（纯 C 编译器编译，函数名不修饰）
 * 2. reactor_server.cpp / main.cpp（C++ 编译器编译，默认会对函数名做 Name Mangling 修饰）
 * 加上 extern "C" 告诉 C++ 编译器：“这几个函数请按纯 C 的规则去找符号，别乱改名字！”否则链接阶段会报 undefined reference。
 */
#ifdef __cplusplus
extern "C" {
#endif

/*
 * 硬件抽象层（HAL, Hardware Abstraction Layer）接口
 *
 * 设计目的（给 V2 留好驱动插槽）：
 * 上层 C++ 网络服务只认这里定义的 4 个函数，根本不关心底层是读 /sys 还是读自研驱动。
 * - V1 阶段：由 src/hal/hal_sysfs.c 实现（读写 Linux 自带的 /sys、/proc 文件）；
 * - V2 阶段：学完驱动后，新增 src/hal/hal_driver.c 实现（open/read/ioctl 自己写的 I2C/SPI 驱动），
 *            只需在 CMakeLists.txt 里换一个源文件，上层网络代码一行不用改！
 */

typedef struct {
    const char* thermal_sysfs_path;  /* CPU 温度节点路径 */
    const char* led_sysfs_path;      /* LED 亮度控制节点路径 */
} hal_config_t;

typedef struct {
    int32_t cpu_temp_millic;  /* CPU 温度，单位：毫摄氏度（例如 45200 代表 45.2℃） */
    uint32_t mem_total_kb;    /* 系统总内存（KB） */
    uint32_t mem_avail_kb;    /* 系统可用内存（KB） */
} hal_sys_status_t;

/* 初始化硬件层。返回 0 表示成功，负数表示失败。 */
int hal_init(const hal_config_t* cfg);

/* 释放硬件层资源（程序退出时调用）。 */
void hal_deinit(void);

/* 读取 CPU 温度和系统内存信息。返回 0 表示成功，负数表示失败。 */
int hal_get_sys_status(hal_sys_status_t* out_status);

/* 控制板载 LED（state: 0 关灯，1 开灯），并通过 out_actual_state 返回实际状态。 */
int hal_set_led(uint8_t led_id, uint8_t state, uint8_t* out_actual_state);

#ifdef __cplusplus
}
#endif

#endif /* GATEWAY_HAL_DEVICE_H */
