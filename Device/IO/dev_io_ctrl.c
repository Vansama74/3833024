/**
 * @file    dev_io_ctrl.c
 * @brief   车道灯 / 黄闪灯的对外兼容入口（签名不变，实现转发到 Device 层设备域）
 *
 * `dev_io_lane_light` / `dev_io_flash_light` 保留原语义供既有协议与测试调用点使用；
 * 实际驱动由后端负责（Device/TrafficLight 二选一、Device/FlashLight 的 DefaultFL），
 * 本文件不再直接操作 GPIO。点选配方见 doc/构建开关总表.md §7.2。
 *
 * 通行（绿灯）语义按后端能力落到具体灯位：capability 含 GREEN 的后端（DefaultTL）直接用 GREEN；
 * 不含 GREEN 的后端（DryNode）用左箭头承载通行指示。
 */

#include "dev_io_ctrl.h"

#include "dev_flash_light.h"
#include "dev_traffic_light.h"

void dev_io_ctrl_init(void)
{
    /* 空实现：PD14/PD15 的上电电平由后端 hw_dev_initcall 建立，此处不再写低，
     * 否则会覆盖后端的启动灯态。保留符号仅为兼容既有头文件声明。 */
}

/* 通行语义在无 GREEN 能力的后端上的承载灯位：干节点灯板用左箭头（PE11）。
 * 左箭头承载通行指示，需随硬件接线并行确认。 */
#define _DEV_IO_LANE_PASS_LAMP ((uint32_t)DEV_TL_ARROW_LEFT)

/**
 * @brief 通行（绿灯）语义对应的灯位。
 * @return 后端 capability 含 DEV_TL_GREEN ⇒ DEV_TL_GREEN（单线后端原语义，零回归）；
 *         否则 ⇒ _DEV_IO_LANE_PASS_LAMP（干节点后端：左箭头）。
 * @note  无后端时 capability = 0，返回箭头灯位；apply 自身判空无动作。
 */
static uint32_t _dev_io_lane_pass_lamp(void)
{
    if ((dev_traffic_light_capability() & (uint32_t)DEV_TL_GREEN) != 0U)
        return (uint32_t)DEV_TL_GREEN;
    return _DEV_IO_LANE_PASS_LAMP;
}

void dev_io_lane_light(bool enable)
{
    dev_traffic_light_apply(enable ? _dev_io_lane_pass_lamp() : (uint32_t)DEV_TL_RED);
}

void dev_io_flash_light(bool enable)
{
    dev_flash_light_apply(enable);
}
