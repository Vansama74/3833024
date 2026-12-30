/**
 * @file    dev_flash_light.h
 * @brief   黄闪 / 报警灯单路设备抽象（PD15 等）
 */

#ifndef DEV_FLASH_LIGHT_H
#define DEV_FLASH_LIGHT_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DEV_FL_LAMP = 1U << 0, /**< 黄闪 / 报警器单路输出 */
} dev_fl_cap_t;

/** 仅普通任务调用。无后端或上下文不允许时返回 false。 */
bool     dev_flash_light_apply(bool on);
bool     dev_flash_light_state(void);
uint32_t dev_flash_light_capability(void);

#endif /* DEV_FLASH_LIGHT_H */
