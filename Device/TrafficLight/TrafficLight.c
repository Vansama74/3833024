/**
 * @file    TrafficLight.c
 * @brief   车道灯基类实现 — 活动后端注册 + 绝对态/单灯位 API + 能力与状态查询
 *
 * 设备层互锁（one-hot）：红灯 / 左下箭头 / 右下箭头是同一块灯板的三种「态势图形」，
 * 同一时刻至多一个位有效（`DEV_TL_ASPECT_MASK`）。`apply()` 收到多位时按
 * **RED > ARROW_LEFT > ARROW_RIGHT** 的优先级只保留一个（安全优先：故障态压过通行指示，
 * 左箭头压过右箭头）；`set()` 点亮某态势前先熄灭其余两位。
 * 通行绿灯 `DEV_TL_GREEN` 不属于态势组——单线后端（DefaultTL）用一根线的红/绿物理互斥
 * 承载它，不参与归一化、也不会被互锁清掉。
 * 归一化只作用于「按后端 capability 过滤之后」的位：后端不支持的灯位不改变结果；
 * 无后端时全部 API 判空返回（无输出、不崩）。状态 = 上次 apply 落定的归一化灯位掩码。
 */

#include "dev_traffic_light.h"

/** @brief 态势图形组：同一时刻最多一个位有效（绿灯不在此组） */
#define DEV_TL_ASPECT_MASK ((uint32_t)(DEV_TL_RED | DEV_TL_ARROW_LEFT | DEV_TL_ARROW_RIGHT))

static dev_traffic_light_t *s_active;
static uint32_t s_state;

/**
 * @brief 态势组归一化：多位只保留一个，优先级 红 > 左下箭头 > 右下箭头。
 * @param  lamps 已按后端 capability 过滤的灯位掩码。
 * @return 态势组内至多一个位；无态势位时返回 0。
 */
static uint32_t _tl_aspect_onehot(uint32_t lamps)
{
    if ((lamps & DEV_TL_RED) != 0U)
        return DEV_TL_RED;
    if ((lamps & DEV_TL_ARROW_LEFT) != 0U)
        return DEV_TL_ARROW_LEFT;
    if ((lamps & DEV_TL_ARROW_RIGHT) != 0U)
        return DEV_TL_ARROW_RIGHT;
    return 0U;
}

void dev_traffic_light_register(dev_traffic_light_t *dev)
{
    s_active = dev;
    s_state  = 0U;
}

dev_traffic_light_t *dev_traffic_light_get(void)
{
    return s_active;
}

void dev_traffic_light_apply(uint32_t mask)
{
    if (!s_active || !s_active->ops || !s_active->ops->apply)
        return;

    uint32_t want         = mask & s_active->capability;
    const uint32_t aspect = want & DEV_TL_ASPECT_MASK;

    /* 互锁：态势组多位时只保留一个（其余位已被 capability 过滤，不支持的不参与） */
    if (aspect != 0U)
        want = (want & ~DEV_TL_ASPECT_MASK) | _tl_aspect_onehot(aspect);

    s_state = want;
    s_active->ops->apply(s_active, s_state);
}

void dev_traffic_light_set(uint32_t lamp, bool on)
{
    if (!s_active || !s_active->ops || !s_active->ops->apply)
        return;

    const uint32_t bits = lamp & s_active->capability;
    if (bits == 0U)
        return;

    uint32_t next;
    if (!on)
        next = s_state & ~bits; /* 关闭：只清该位，其余灯位不变 */
    else if ((bits & DEV_TL_ASPECT_MASK) != 0U)
        next = (s_state & ~DEV_TL_ASPECT_MASK) | bits; /* 点亮态势：先熄其余态势位 */
    else
        next = s_state | bits; /* 非态势位（GREEN）：读改写 */

    dev_traffic_light_apply(next);
}

uint32_t dev_traffic_light_capability(void)
{
    return s_active ? s_active->capability : 0U;
}

uint32_t dev_traffic_light_state(void)
{
    return s_state;
}
