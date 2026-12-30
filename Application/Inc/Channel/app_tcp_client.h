/**
 * @file    app_tcp_client.h
 * @brief   TCP 客户端通道（Application / Channel 层）
 *
 * IP 全零或端口为零时空转，更新远端后由同一任务断开旧连接并重连。
 * 连接实例为静态单例，排队应答须携带接收时的连接代次。
 */

#pragma once

#include <stdint.h>

#include "cmsis_os2.h"
#include "app_dispatch.h"
#include "pl_task_guard.h"

/** @brief TCP Client 通道，远端配置与已发布的连接分别保存。 */
typedef struct {
    channel_t me;
    void *conn; /**< 不透明句柄（中间件 netconn），在 .c 中 cast 回具体类型 */
    uint8_t host_ip[4];
    uint16_t host_port;
} tcp_client_channel_t;

extern tcp_client_channel_t g_tcp_client;
extern channel_t g_tcp_client_channel_tmpl;

extern osThreadId_t tcp_client_task_handle;
extern const osThreadAttr_t tcp_client_task_attr;

/** @brief 由 Client 任务持本通道发送锁发布已连接的静态实例。 */
void tcp_client_channel_init(tcp_client_channel_t *self, void *conn, channel_t *tmpl);
void tcp_client_task(void *argument);

static inline osThreadId_t app_tcp_client_start(void)
{
    return pl_task_create_checked(osThreadNew(tcp_client_task, NULL, &tcp_client_task_attr),
                                   "tcp_client_task");
}

/** @brief 更新远端并请求重连，允许在 Client 任务启动前调用。 */
void app_tcp_client_set_remote(const uint8_t ip[4], uint16_t port);
uint8_t *app_tcp_client_get_host_ip(void);
uint16_t app_tcp_client_get_host_port(void);
