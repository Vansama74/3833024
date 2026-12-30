/**
 * @file    DryContact2.c
 * @brief   二线干接点：PE12 红叉、PE11 绿箭（不触碰 PE10）
 */

#include "dev_traffic_light.h"

#include "initcall.h"
#include "pl_gpio.h"
#include "tl_dry_priv.h"

const uint8_t g_traffic_light_backend_guard = 1U;

static const tl_dry_line_t s_lines[] = {
    {PL_PORT_E, 12U, DEV_TL_RED},
    {PL_PORT_E, 11U, DEV_TL_GREEN},
};

enum { LINE_COUNT = sizeof(s_lines) / sizeof(s_lines[0]) };

static void _dry2_apply(dev_traffic_light_t *dev, uint32_t mask)
{
    (void)dev;
    tl_dry_apply_lines(s_lines, LINE_COUNT, mask);
}

static const dev_traffic_light_ops_t s_ops = {
    .apply = _dry2_apply,
};

static dev_traffic_light_t s_dev = {
    .ops             = &s_ops,
    .capability      = (uint32_t)(DEV_TL_RED | DEV_TL_GREEN),
    .off_state       = 0U,
    .switch_delay_ms = 10U,
};

static void _dry2_init(void)
{
    tl_dry_prepare(s_lines, LINE_COUNT);
    dev_traffic_light_register(&s_dev);
}

hw_dev_initcall(_dry2_init);
