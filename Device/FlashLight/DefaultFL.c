/**
 * @file    DefaultFL.c
 * @brief   黄闪后端：PD15 单线（高=亮，上电灭）
 */

#include "flash_light_priv.h"

#include "initcall.h"
#include "pl_gpio.h"

const uint8_t g_flash_light_backend_guard = 1U;

#define FL_PD15_PORT PL_PORT_D
#define FL_PD15_PIN  15U

static void _default_fl_apply(bool on)
{
    pl_gpio_write(FL_PD15_PORT, FL_PD15_PIN, on);
}

static const dev_flash_light_backend_t s_be = {
    .apply = _default_fl_apply,
};

static void _default_fl_init(void)
{
    dev_flash_light_bind(&s_be);
}

hw_dev_initcall(_default_fl_init);
