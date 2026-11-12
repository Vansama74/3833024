/**
 * @file    DefaultTL.c
 * @brief   车道灯后端 1：单线 PD14（高 = 绿灯 / 低 = 红灯）
 *
 * capability = DEV_TL_RED | DEV_TL_GREEN（红绿互斥的单线方案）。
 * 上电默认红灯亮（PD14 低 = 车道关闭态），与原 dev_io_ctrl.c 的 PD14 口径一致。
 */

#include "dev_traffic_light.h"

#include "initcall.h"
#include "pl_gpio.h"

#define _DEFAULT_TL_PORT PL_PORT_D
#define _DEFAULT_TL_PIN  (14U)

typedef struct {
    dev_traffic_light_t me;
} default_tl_t;

/* 单线语义：只有「绿灯」位驱动高电平；红灯/无灯位均为低电平（红灯亮）。
 * GREEN 不属于态势组（RED/ARROW_*），设备层互锁不影响绿灯控制。 */
static void _default_tl_apply(dev_traffic_light_t *dev, uint32_t mask)
{
    (void)dev;
    pl_gpio_write(_DEFAULT_TL_PORT, _DEFAULT_TL_PIN, (mask & DEV_TL_GREEN) != 0U);
}

static const dev_traffic_light_ops_t _default_tl_ops = {
    .apply = _default_tl_apply,
};

static default_tl_t g_default_tl = {
    .me = {.ops = &_default_tl_ops, .capability = DEV_TL_RED | DEV_TL_GREEN},
};

void dev_traffic_light_default_init(void)
{
    pl_gpio_write(_DEFAULT_TL_PORT, _DEFAULT_TL_PIN, false); /* 先落「低 = 红」 */
    dev_traffic_light_register(&g_default_tl.me);
    dev_traffic_light_apply(DEV_TL_RED); /* 上电默认红灯亮（车道关闭态） */
}
hw_dev_initcall(dev_traffic_light_default_init);
