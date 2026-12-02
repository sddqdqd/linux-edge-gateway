#include "hal/hal_device.h"

#include <stdio.h>
#include <string.h>
#include <inttypes.h>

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

    FILE* fp = fopen(g_thermal_path, "r");
     if (fp == NULL) {
        printf("Fail to Open %s device\n", g_thermal_path);
        out_status->cpu_temp_millic = 42000;
    } else {
        if (fscanf(fp, "%" SCNd32, &out_status->cpu_temp_millic) != 1) {
            out_status->cpu_temp_millic = 42000;
        }
        fclose(fp);
    }

    fp = fopen("/proc/meminfo", "r");
    if (fp == NULL) {
        printf("Fail to Open /proc/meminfo device\n");
        return -1;
    }
    char line[256];
    int found_total = 0;
    int found_avail = 0;
    while (fgets(line, sizeof(line), fp) != NULL) {

        if (strncmp(line, "MemTotal:", 9) == 0) {
            sscanf(line + 9, "%" SCNu32, &out_status->mem_total_kb);
            found_total = 1;
        } else if (strncmp(line, "MemAvailable:", 13) == 0) {
            sscanf(line + 13, "%" SCNu32, &out_status->mem_avail_kb);
            found_avail = 1;
        }
        if (found_total && found_avail) {
            break;
        }
    }
    fclose(fp);
    return 0;
}


int hal_set_led(uint8_t led_id, uint8_t state, uint8_t* out_actual_state) {
    printf("hal_set_led: led_id=%d, state=%d\n", led_id, state);
    uint8_t val = (state != 0) ? 1 : 0;
    FILE* fp = fopen(g_led_path, "w");

    if (fp == NULL) {
        printf("Fail to Open %s device\n", g_led_path);
    } else {
        fprintf(fp, "%u\n", val);
        fclose(fp);
    }
    if (out_actual_state != NULL) {
        *out_actual_state = (state != 0) ? 1 : 0;
    }
    return 0;
}
