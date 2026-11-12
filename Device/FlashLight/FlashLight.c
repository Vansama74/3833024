/**
 * @file    FlashLight.c
 * @brief   黄闪灯基类实现 — 活动后端注册 + 绝对态 API + 状态查询
 *
 * 状态 = 上次 apply 落定值；无后端时全部 API 判空返回（无输出、不崩）。
 */

#include "dev_flash_light.h"

static dev_flash_light_t *s_active;
static bool s_state;

void dev_flash_light_register(dev_flash_light_t *dev)
{
    s_active = dev;
    s_state  = false;
}

dev_flash_light_t *dev_flash_light_get(void)
{
    return s_active;
}

void dev_flash_light_apply(bool on)
{
    if (!s_active || !s_active->ops || !s_active->ops->apply)
        return;

    s_state = on;
    s_active->ops->apply(s_active, on);
}

bool dev_flash_light_state(void)
{
    return s_state;
}

uint32_t dev_flash_light_capability(void)
{
    return s_active ? s_active->capability : 0U;
}
