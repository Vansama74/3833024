/**
 * @file    TrafficLight.c
 * @brief   车道灯互锁、状态快照和干接点切换死区
 */

#include "dev_traffic_light.h"

#include <stdatomic.h>
#include "cmsis_compiler.h"
#include "initcall.h"
#include "pl_task_static.h"

static dev_traffic_light_t *s_tl;
static osMutexId_t          s_lock;
static StaticSemaphore_t    s_lock_cb PL_TASK_CCMRAM;
static _Atomic uint32_t     s_state;
static uint32_t             s_off_tick; /* 仅在持锁期间读写，0 也是合法时间戳 */

void dev_traffic_light_register(dev_traffic_light_t *dev)
{
    if (s_tl || !dev || !dev->ops || !dev->ops->apply || !(dev->capability & DEV_TL_RED))
        return;

    /* 硬件初始化先于调度器。所有后端完成引脚接管后才注册。 */
    s_tl = dev;
    dev->ops->apply(dev, DEV_TL_RED);
    atomic_store_explicit(&s_state, DEV_TL_RED, memory_order_relaxed);
}

static void _tl_sw_init(void)
{
    if (!s_tl)
        return;

    const osMutexAttr_t attr = {
        .name      = "dev_tl",
        .attr_bits = osMutexPrioInherit,
        .cb_mem    = &s_lock_cb,
        .cb_size   = sizeof(s_lock_cb),
    };
    s_lock = osMutexNew(&attr);
}
sw_dev_initcall(_tl_sw_init);

dev_traffic_light_t *dev_traffic_light_get(void)
{
    return s_tl;
}

uint32_t dev_traffic_light_capability(void)
{
    return s_tl ? s_tl->capability : 0U;
}

uint32_t dev_traffic_light_state(void)
{
    return atomic_load_explicit(&s_state, memory_order_relaxed);
}

static uint32_t _select_lamp(uint32_t supported)
{
    if (supported & DEV_TL_RED)
        return DEV_TL_RED;
    if (supported & DEV_TL_GREEN)
        return DEV_TL_GREEN;
    if (supported & DEV_TL_ARROW_LEFT)
        return DEV_TL_ARROW_LEFT;
    return supported & DEV_TL_ARROW_RIGHT;
}

static void _drive(uint32_t state)
{
    s_tl->ops->apply(s_tl, state);
    atomic_store_explicit(&s_state, state, memory_order_relaxed);
}

/* 上电从红灯开始，干接点只有在这里关断后才可能为 0。分次调用也共用关断时间。 */
static bool _apply_locked(uint32_t target)
{
    const uint32_t current = dev_traffic_light_state();
    if (current == target)
        return true;

    const uint32_t delay_ms = s_tl->switch_delay_ms;
    if (delay_ms != 0U) {
        if (current != 0U) {
            _drive(0U);
            s_off_tick = osKernelGetTickCount();
        }
        if (target == 0U)
            return true;

        /* 加一拍补偿首个不足整拍的间隔。无符号差允许 tick 回绕。 */
        const uint32_t ticks = (delay_ms * osKernelGetTickFreq() + 999U) / 1000U + 1U;
        const uint32_t elapsed = osKernelGetTickCount() - s_off_tick;
        if (elapsed < ticks && osDelay(ticks - elapsed) != osOK)
            return false; /* 保持全灭，重试时继续补足死区 */
    }

    _drive(target);
    return true;
}

/* 关灯也必须持锁读取旧态，避免覆盖另一任务刚刚切换的灯位。 */
static bool _update(uint32_t mask, bool clear)
{
    if (!s_lock || __get_IPSR() || __get_PRIMASK() || __get_BASEPRI() ||
        osKernelGetState() != osKernelRunning)
        return false;

    const uint32_t supported = mask & dev_traffic_light_capability() & DEV_TL_ASPECT_MASK;
    if (mask != 0U && !supported)
        return false;
    if (osMutexAcquire(s_lock, osWaitForever) != osOK)
        return false;

    const uint32_t target = clear ? (dev_traffic_light_state() & ~supported) : _select_lamp(supported);
    const bool ok = _apply_locked(target ? target : s_tl->off_state);
    (void)osMutexRelease(s_lock);
    return ok;
}

bool dev_traffic_light_apply(uint32_t mask)
{
    return _update(mask, false);
}

bool dev_traffic_light_set(uint32_t lamp, bool on)
{
    if (!lamp || (lamp & (lamp - 1U)))
        return false;
    return _update(lamp, !on);
}
