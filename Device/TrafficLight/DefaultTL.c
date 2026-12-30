/**
 * @file    DefaultTL.c
 * @brief   车道灯后端：PD14 单线（低=红叉，高=绿箭）
 */

#include "dev_traffic_light.h"

#include "initcall.h"
#include "pl_gpio.h"

const uint8_t g_traffic_light_backend_guard = 1U;

#define TL_PD14_PORT PL_PORT_D
#define TL_PD14_PIN  14U

static void _default_tl_apply(dev_traffic_light_t *dev, uint32_t mask)
{
    bool green;

    (void)dev;
    /* 单线：掩码 0 或无绿位时落红叉（低电平），禁止当作两线互锁 */
    green = (mask & DEV_TL_GREEN) != 0U;
    pl_gpio_write(TL_PD14_PORT, TL_PD14_PIN, green);
}

static const dev_traffic_light_ops_t s_ops = {
    .apply = _default_tl_apply,
};

static dev_traffic_light_t s_dev = {
    .ops             = &s_ops,
    .capability      = (uint32_t)(DEV_TL_RED | DEV_TL_GREEN),
    .off_state       = DEV_TL_RED,
    .switch_delay_ms = 0U,
};

static void _default_tl_init(void)
{
    dev_traffic_light_register(&s_dev);
}

hw_dev_initcall(_default_tl_init);
