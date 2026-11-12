/**
 * @file    dev_traffic_light.h
 * @brief   车道灯设备 — OCP 虚表基类 + 灯位位掩码
 *
 * 一个构建只编一个后端（点选方式同显示驱动）：
 *   DefaultTL.c  单线 PD14（高 = 绿 / 低 = 红），capability = RED | GREEN
 *   DryNode.c    三路干接点 PE12/PE11/PE10（极性由 DryNode.c 的 `_DRY_NODE_ACTIVE_LOW`
 *                单一开关决定；当前文件值 0 = 高有效 = 引脚高点亮），capability = RED | ARROW_LEFT | ARROW_RIGHT
 * 后端各自以 hw_dev_initcall 注册实例并建立上电默认灯态（红灯亮）。
 * 无后端时所有 API 判空降级（无动作、不崩）。点选配方见 doc/构建开关总表.md §7.2。
 *
 * 设备层互锁（one-hot）：RED / ARROW_LEFT / ARROW_RIGHT 是同一块灯板的三种态势图形，
 * 同一时刻至多一个位有效。多位输入按 RED > ARROW_LEFT > ARROW_RIGHT 只保留一个；
 * GREEN（通行绿灯）不参与互锁（DefaultTL 单线红/绿物理互斥承载）。
 */

#pragma once

#include <stdint.h>
#include <stdbool.h>

/** @brief 灯位位掩码（可组合；基类按后端 capability 过滤） */
typedef enum {
    DEV_TL_RED         = 1U << 0, /**< 红灯（车道关闭） */
    DEV_TL_GREEN       = 1U << 1, /**< 绿灯（通行；不参与态势组互锁） */
    DEV_TL_ARROW_LEFT  = 1U << 2, /**< 左下箭头灯 */
    DEV_TL_ARROW_RIGHT = 1U << 3, /**< 右下箭头灯 */
} dev_tl_lamp_t;

typedef struct dev_traffic_light dev_traffic_light_t;

/** @brief 车道灯操作虚表 */
typedef struct dev_traffic_light_ops {
    /** @brief 按绝对态输出；mask 已按 capability 过滤并完成态势组归一化（至多一个态势位） */
    void (*apply)(dev_traffic_light_t *dev, uint32_t mask);
} dev_traffic_light_ops_t;

/** @brief 车道灯基类（派生后端必须将其放在第一个成员位置） */
struct dev_traffic_light {
    const dev_traffic_light_ops_t *ops; /**< 第一个成员 */
    uint32_t capability;                /**< 支持的灯位位掩码（DEV_TL_* 的或） */
};

/** @brief 注册活动后端（由后端 hw_dev_initcall 调用） */
void dev_traffic_light_register(dev_traffic_light_t *dev);

/** @brief 当前活动后端（无后端构建恒返回 nullptr） */
dev_traffic_light_t *dev_traffic_light_get(void);

/**
 * @brief 绝对态输出：mask 中后端不支持的位被忽略，态势组多位时只保留一个
 *        （RED > ARROW_LEFT > ARROW_RIGHT）；mask = 0 = 全灭。
 * @note  绿灯不参与互锁；无后端时无动作。
 */
void dev_traffic_light_apply(uint32_t mask);

/**
 * @brief 单灯位开关：点亮某态势前先熄灭其余态势位；关闭只清该位。
 * @note  lamp 不在 capability 内时忽略；无后端时无动作。
 */
void dev_traffic_light_set(uint32_t lamp, bool on);

/** @brief 后端 capability（无后端返回 0） */
uint32_t dev_traffic_light_capability(void);

/** @brief 当前灯态（上次 apply 落定的归一化灯位掩码；态势组至多一位；无后端返回 0） */
uint32_t dev_traffic_light_state(void);
