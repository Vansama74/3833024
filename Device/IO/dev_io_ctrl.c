/**
 * @file    dev_io_ctrl.c
 * @brief   IO 兼容门面（车道灯、黄闪）→ 设备域转发
 */

#include "dev_io_ctrl.h"

#include "dev_flash_light.h"
#include "dev_lane_light.h"

void dev_io_ctrl_init(void)
{
}

void dev_io_lane_light(bool enable)
{
    if (enable)
        (void)dev_lane_light_set(DEV_LANE_LIGHT_GREEN_ARROW);
    else
        (void)dev_lane_light_set(DEV_LANE_LIGHT_RED_CROSS);
}

void dev_io_flash_light(bool enable)
{
    (void)dev_flash_light_apply(enable);
}
