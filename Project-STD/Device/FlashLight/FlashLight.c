/**
 * @file    FlashLight.c
 * @brief   黄闪输出与状态快照
 */

#include "dev_flash_light.h"
#include "flash_light_priv.h"

#include <stdatomic.h>
#include "cmsis_compiler.h"
#include "cmsis_os2.h"
#include "FreeRTOS.h"
#include "task.h"

static const dev_flash_light_backend_t *s_fl;
static _Atomic bool s_on;

void dev_flash_light_bind(const dev_flash_light_backend_t *be)
{
    if (s_fl || !be || !be->apply)
        return;

    s_fl = be;
    be->apply(false);
}

bool dev_flash_light_apply(bool on)
{
    if (!s_fl || __get_IPSR() || __get_PRIMASK() || __get_BASEPRI() ||
        osKernelGetState() != osKernelRunning)
        return false;

    /* 后端只写 GPIO，避免抢占使输出与快照失步。此处不等待车道灯。 */
    taskENTER_CRITICAL();
    s_fl->apply(on);
    atomic_store_explicit(&s_on, on, memory_order_relaxed);
    taskEXIT_CRITICAL();
    return true;
}

bool dev_flash_light_state(void)
{
    return atomic_load_explicit(&s_on, memory_order_relaxed);
}

uint32_t dev_flash_light_capability(void)
{
    return s_fl ? DEV_FL_LAMP : 0U;
}
