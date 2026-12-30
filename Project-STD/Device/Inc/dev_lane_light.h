/**
 * @file    dev_lane_light.h
 * @brief   车道通行灯二态兼容门面（红叉 / 绿箭）
 *
 * 实现收敛为 Device/TrafficLight 薄转发；协议层仍调用 dev_lane_light_set()。
 */

#ifndef DEV_LANE_LIGHT_H
#define DEV_LANE_LIGHT_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    DEV_LANE_LIGHT_RED_CROSS   = 0, /**< 红叉：车道关闭 */
    DEV_LANE_LIGHT_GREEN_ARROW = 1, /**< 绿箭：车道通行 */
} dev_lane_light_state_t;

/**
 * @brief 设置通行灯状态（互锁）
 * @return true  = 已生效（或已是目标态）；
 *         false = 未注册 / 状态非法 / 请求不受支持。
 */
bool dev_lane_light_set(dev_lane_light_state_t state);

/** 当前二态（未注册或查询失败按 fail-safe 返回红叉） */
dev_lane_light_state_t dev_lane_light_state(void);

#endif /* DEV_LANE_LIGHT_H */
