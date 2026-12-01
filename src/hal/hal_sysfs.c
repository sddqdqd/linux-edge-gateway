#include "hal/hal_device.h"

#include <stdio.h>
#include <string.h>

/* 保存当前使用的 sysfs 路径（由 hal_init 从配置文件传入，未传则用默认值） */
static char g_thermal_path[256] = "/sys/class/thermal/thermal_zone0/temp";
static char g_led_path[256] = "/sys/class/leds/red/brightness";

int hal_init(const hal_config_t* cfg) {
    if (cfg != NULL) {
        if (cfg->thermal_sysfs_path != NULL && cfg->thermal_sysfs_path[0] != '\0') {
            snprintf(g_thermal_path, sizeof(g_thermal_path), "%s", cfg->thermal_sysfs_path);
        }
        if (cfg->led_sysfs_path != NULL && cfg->led_sysfs_path[0] != '\0') {
            snprintf(g_led_path, sizeof(g_led_path), "%s", cfg->led_sysfs_path);
        }
    }
    return 0;
}

void hal_deinit(void) {
    /* V1 的 sysfs 方式每次按需打开关闭文件，无需额外清理；V2 接自研驱动时在此 close(dev_fd)。 */
}

int hal_get_sys_status(hal_sys_status_t* out_status) {
    if (out_status == NULL) {
        return -1;
    }
    memset(out_status, 0, sizeof(*out_status));

    /*
     * TODO (第 3 关：使用你野火基础篇学过的 Linux 文件读写实现系统状态采集)：
     * 1. 读取 CPU 温度：
     *    fopen(g_thermal_path, "r") + fscanf(fp, "%d", &out_status->cpu_temp_millic) + fclose(fp);
     *    （小提示：在 WSL/x86 虚拟机里可能没有 thermal_zone0 文件，打不开时别报错崩溃，
     *     可以给一个模拟假温度比如 42000 毫摄氏度，方便在 WSL 里测试全流程！）
     * 2. 读取内存信息：
     *    fopen("/proc/meminfo", "r")，逐行 fgets()，用 strncmp + sscanf 找出
     *    "MemTotal:" 和 "MemAvailable:" 后面的数字（单位本来就是 kB），填进 out_status。
     */
    return 0;
}

int hal_set_led(uint8_t led_id, uint8_t state, uint8_t* out_actual_state) {
    (void)led_id;
    /*
     * TODO (第 3 关：控制板载 LED 亮灭)：
     * 1. 归一化状态：uint8_t val = (state != 0) ? 1 : 0;
     * 2. 打开 g_led_path（"w" 模式），写入 "1\n" 或 "0\n"，关闭文件；
     *    （小提示：在 WSL 里没有板载 LED 节点时，可以打印一条模拟日志并返回 0，
     *     等交叉编译放到 6ULL 开发板上再操作真正的 /sys/class/leds/.../brightness！）
     * 3. 如果 out_actual_state != NULL，把实际状态写入 *out_actual_state。
     */
    if (out_actual_state != NULL) {
        *out_actual_state = (state != 0) ? 1 : 0;
    }
    return 0;
}
