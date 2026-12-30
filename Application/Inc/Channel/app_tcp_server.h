/**
 * @file    app_tcp_server.h
 * @brief   TCP 服务器通道 — 串行单客户端服务循环
 *
 * 静态通道一次服务一个客户端，仅服务任务可注销和销毁连接。
 * 排队应答须携带接收时的连接代次，重连后实例地址不变。
 */

#pragma once

#include <stdint.h>
#include "cmsis_os2.h"
#include "app_dispatch.h"
#include "pl_task_guard.h"

/** @brief TCP Server 通道子类 */
typedef struct {
    channel_t me;
    void *conn; /**< 不透明句柄 (netconn) */
} tcp_server_channel_t;

extern const ch_ops_t tcp_ch_ops; /**< 仅供 Server 使用，保留原导出名 */
extern channel_t g_tcp_server_channel_tmpl;

extern osThreadId_t tcp_server_task_handle;
extern const osThreadAttr_t tcp_server_task_attr;

void tcp_server_task(void *argument);

static inline osThreadId_t app_tcp_server_start(void)
{
    return pl_task_create_checked(osThreadNew(tcp_server_task, NULL, &tcp_server_task_attr),
                                   "tcp_server_task");
}
void app_tcp_server_set_port(uint16_t port);
uint16_t app_tcp_server_get_port(void);
