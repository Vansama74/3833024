/**
 * @file    dev_io_ctrl.h
 * @brief   IO 控制设备（车道灯、闪光灯）
 */

#pragma once

#include <stdbool.h>

void dev_io_ctrl_init(void);

/**
 * @brief 通行 / 关闭灯态（兼容旧布尔语义的对外入口）。
 * @param  enable true = 通行、false = 红灯（车道关闭）。
 * @note   通行灯位按后端 capability 选择：含 DEV_TL_GREEN ⇒ 绿灯；否则左箭头
 *         （干节点后端 DryNode，PE11）。需随硬件接线并行确认。
 */
void dev_io_lane_light(bool enable);

void dev_io_flash_light(bool enable);
