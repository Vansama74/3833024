/**
 * @file    dev_flash_light.h
 * @brief   黄闪灯设备 — OCP 虚表基类
 *
 * 一个构建只编一个后端：DefaultFL.c（PD15，高 = 亮），capability = DEV_FL_LAMP。
 * 无后端时所有 API 判空降级（无动作、不崩）。点选配方见 doc/构建开关总表.md §7.2。
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>

/** @brief 后端能力位：单灯 */
#define DEV_FL_LAMP (1U << 0)

typedef struct dev_flash_light dev_flash_light_t;

/** @brief 黄闪灯操作虚表 */
typedef struct dev_flash_light_ops {
    /** @brief 绝对态输出：true = 亮 / false = 灭 */
    void (*apply)(dev_flash_light_t *dev, bool on);
} dev_flash_light_ops_t;

/** @brief 黄闪灯基类（派生后端必须将其放在第一个成员位置） */
struct dev_flash_light {
    const dev_flash_light_ops_t *ops; /**< 第一个成员 */
    uint32_t capability;              /**< 支持的能力位（DEV_FL_*） */
};

/** @brief 注册活动后端（由后端 hw_dev_initcall 调用） */
void dev_flash_light_register(dev_flash_light_t *dev);

/** @brief 当前活动后端（无后端构建恒返回 nullptr） */
dev_flash_light_t *dev_flash_light_get(void);

/** @brief 绝对态输出；无后端时无动作 */
void dev_flash_light_apply(bool on);

/** @brief 当前状态（上次 apply 落定值；无后端返回 false） */
bool dev_flash_light_state(void);

/** @brief 后端 capability（无后端返回 0） */
uint32_t dev_flash_light_capability(void);
