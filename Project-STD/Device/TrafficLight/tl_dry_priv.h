/**
 * @file    tl_dry_priv.h
 * @brief   干接点后端共用：有效电平宏与两趟写脚（先灭后亮）
 *
 * 极性由编译期 -D DEV_TL_DRY_ACTIVE_LOW=0|1 覆盖，默认高有效。
 */

#ifndef TL_DRY_PRIV_H
#define TL_DRY_PRIV_H

#include <stdbool.h>
#include <stdint.h>

#include "pl_gpio.h"

#ifndef DEV_TL_DRY_ACTIVE_LOW
#define DEV_TL_DRY_ACTIVE_LOW 0U
#endif

#if (DEV_TL_DRY_ACTIVE_LOW != 0U) && (DEV_TL_DRY_ACTIVE_LOW != 1U)
#error "DEV_TL_DRY_ACTIVE_LOW must be 0 or 1"
#endif

static inline bool tl_dry_level_on(bool lamp_on)
{
    return (DEV_TL_DRY_ACTIVE_LOW != 0U) ? !lamp_on : lamp_on;
}

typedef struct {
    pl_port_t port;
    uint8_t   pin;
    uint32_t  lamp_bit;
} tl_dry_line_t;

/* 先预装所有输出的灭电平，再逐线释放 EXTI，最后切换到推挽输出。 */
static inline void tl_dry_prepare(const tl_dry_line_t *lines, unsigned n)
{
    for (unsigned i = 0U; i < n; ++i)
        pl_gpio_write(lines[i].port, lines[i].pin, tl_dry_level_on(false));
    for (unsigned i = 0U; i < n; ++i)
        pl_gpio_release_exti(lines[i].port, lines[i].pin);
    for (unsigned i = 0U; i < n; ++i)
        pl_gpio_config_output(lines[i].port, lines[i].pin);
}

static inline void tl_dry_apply_lines(const tl_dry_line_t *lines, unsigned n, uint32_t mask)
{
    unsigned i;

    /* 第一趟：仅对目标为灭的线写灭电平 */
    for (i = 0U; i < n; i++) {
        const bool want = (mask & lines[i].lamp_bit) != 0U;
        if (want)
            continue;
        pl_gpio_write(lines[i].port, lines[i].pin, tl_dry_level_on(false));
    }
    /* 第二趟：仅对目标为亮的线写亮电平 */
    for (i = 0U; i < n; i++) {
        const bool want = (mask & lines[i].lamp_bit) != 0U;
        if (!want)
            continue;
        pl_gpio_write(lines[i].port, lines[i].pin, tl_dry_level_on(true));
    }
}

#endif /* TL_DRY_PRIV_H */
