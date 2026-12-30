/**
 * @file    dev_lane_light.c
 * @brief   车道通行灯二态门面 → TrafficLight 转发
 */

#include "dev_lane_light.h"

#include "dev_traffic_light.h"

bool dev_lane_light_set(dev_lane_light_state_t state)
{
    if (state == DEV_LANE_LIGHT_RED_CROSS)
        return dev_traffic_light_apply(DEV_TL_RED);
    if (state != DEV_LANE_LIGHT_GREEN_ARROW)
        return false;

    /* 三线板没有独立绿灯，沿用 S2 左箭表示通行。 */
    const uint32_t cap = dev_traffic_light_capability();
    return dev_traffic_light_apply((cap & DEV_TL_GREEN) ? DEV_TL_GREEN : DEV_TL_ARROW_LEFT);
}

dev_lane_light_state_t dev_lane_light_state(void)
{
    const uint32_t pass = DEV_TL_GREEN | DEV_TL_ARROW_LEFT | DEV_TL_ARROW_RIGHT;
    return (dev_traffic_light_state() & pass) ? DEV_LANE_LIGHT_GREEN_ARROW : DEV_LANE_LIGHT_RED_CROSS;
}
