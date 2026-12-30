/**
 * @file    DryNode.c
 * @brief   三线干接点：PE12 红、PE11 左箭、PE10 右箭
 */

#include "dev_traffic_light.h"

#include "initcall.h"
#include "pl_gpio.h"
#include "tl_dry_priv.h"

const uint8_t g_traffic_light_backend_guard = 1U;

static const tl_dry_line_t s_lines[] = {
    {PL_PORT_E, 12U, DEV_TL_RED},
    {PL_PORT_E, 11U, DEV_TL_ARROW_LEFT},
    {PL_PORT_E, 10U, DEV_TL_ARROW_RIGHT},
};

enum { LINE_COUNT = sizeof(s_lines) / sizeof(s_lines[0]) };

static void _dry_node_apply(dev_traffic_light_t *dev, uint32_t mask)
{
    (void)dev;
    tl_dry_apply_lines(s_lines, LINE_COUNT, mask);
}

static const dev_traffic_light_ops_t s_ops = {
    .apply = _dry_node_apply,
};

static dev_traffic_light_t s_dev = {
    .ops             = &s_ops,
    .capability      = (uint32_t)(DEV_TL_RED | DEV_TL_ARROW_LEFT | DEV_TL_ARROW_RIGHT),
    .off_state       = 0U,
    .switch_delay_ms = 10U,
};

static void _dry_node_init(void)
{
    tl_dry_prepare(s_lines, LINE_COUNT);
    dev_traffic_light_register(&s_dev);
}

hw_dev_initcall(_dry_node_init);
