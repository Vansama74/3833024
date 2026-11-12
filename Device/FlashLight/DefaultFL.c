/**
 * @file    DefaultFL.c
 * @brief   黄闪灯后端：单线 PD15（高 = 亮 / 低 = 灭）
 *
 * capability = DEV_FL_LAMP。上电默认灭（PD15 低），与原 dev_io_ctrl.c 口径一致。
 */

#include "dev_flash_light.h"

#include "initcall.h"
#include "pl_gpio.h"

#define _DEFAULT_FL_PORT PL_PORT_D
#define _DEFAULT_FL_PIN  (15U)

typedef struct {
    dev_flash_light_t me;
} default_fl_t;

static void _default_fl_apply(dev_flash_light_t *dev, bool on)
{
    (void)dev;
    pl_gpio_write(_DEFAULT_FL_PORT, _DEFAULT_FL_PIN, on);
}

static const dev_flash_light_ops_t _default_fl_ops = {
    .apply = _default_fl_apply,
};

static default_fl_t g_default_fl = {
    .me = {.ops = &_default_fl_ops, .capability = DEV_FL_LAMP},
};

void dev_flash_light_default_init(void)
{
    pl_gpio_write(_DEFAULT_FL_PORT, _DEFAULT_FL_PIN, false); /* 先落「灭」 */
    dev_flash_light_register(&g_default_fl.me);
    dev_flash_light_apply(false); /* 上电默认灭 */
}
hw_dev_initcall(dev_flash_light_default_init);
