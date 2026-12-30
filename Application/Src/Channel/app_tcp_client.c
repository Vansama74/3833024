/**
 * @file    app_tcp_client.c
 * @brief   TCP 客户端，由同一任务连接、接收、注销和销毁。
 *
 * 远端变更及发送失败均只请求断开。接收和分发不占发送锁。
 */

#include "app_tcp_client.h"

#include <stdatomic.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "pl_net_adapt.h"

#define TCP_CLI_SEND_TIMEOUT_MS  5000U /**< 整帧发送预算，单位 ms */
#define TCP_CLI_RECV_POLL_MS     500U  /**< 空闲时检查断链的间隔，单位 ms */
#define TCP_CLI_CLOSE_TIMEOUT_MS 200U  /**< 关闭连接的发送超时，单位 ms */

osThreadId_t tcp_client_task_handle;
const osThreadAttr_t tcp_client_task_attr = {
    .name       = "tcp_client_task",
    .stack_size = 512 * 4, /* 同一任务承担连接与链式接收分发 */
    .priority   = osPriorityNormal,
};

tcp_client_channel_t g_tcp_client;
static tcp_client_channel_t s_tcp_client_conn_ch;
static osMutexId_t s_tcp_client_tx_mutex;
static atomic_bool s_tcp_client_link_down;

static int32_t tcp_client_send_gen(channel_t *ch, const uint8_t *data, uint16_t len, uint32_t gen)
{
    if (data == nullptr || len == 0 || s_tcp_client_tx_mutex == NULL ||
        osMutexAcquire(s_tcp_client_tx_mutex, osWaitForever) != osOK)
        return -1;

    struct netconn *conn = s_tcp_client_conn_ch.conn;
    if (ch != &s_tcp_client_conn_ch.me || app_channel_get(CH_ID_TCP_CLIENT) != ch ||
        app_channel_link_gen(ch->ch_id) != gen || conn == NULL ||
        ch->state != CH_STATE_UP || s_tcp_client_link_down) {
        osMutexRelease(s_tcp_client_tx_mutex);
        return -1;
    }

    /* 单次写不阻塞，整帧共用一个预算，避免短写反复重启超时。 */
    uint32_t start = sys_now();
    size_t total   = 0;
    while (total < len && !s_tcp_client_link_down &&
           (uint32_t)(sys_now() - start) < TCP_CLI_SEND_TIMEOUT_MS) {
        size_t written = 0;
        err_t err = netconn_write_partly(conn, data + total, len - total,
                                         NETCONN_COPY | NETCONN_DONTBLOCK, &written);
        if (err != ERR_OK && err != ERR_WOULDBLOCK)
            break;
        total += written;
        if (written == 0)
            osDelay(2);
    }

    /* 写不完整时不能在同一字节流上继续发下一帧。 */
    if (total != len)
        s_tcp_client_link_down = true;
    osMutexRelease(s_tcp_client_tx_mutex);
    return total == len ? (int32_t)len : -1;
}

static int32_t tcp_client_send(channel_t *ch, const uint8_t *data, uint16_t len)
{
    return tcp_client_send_gen(ch, data, len, app_channel_link_gen(CH_ID_TCP_CLIENT));
}

static const ch_ops_t tcp_client_ch_ops = {
    .send     = tcp_client_send,
    .send_gen = tcp_client_send_gen,
};

channel_t g_tcp_client_channel_tmpl = {
    .ch_id = CH_ID_TCP_CLIENT,
    .ops   = &tcp_client_ch_ops,
};

static void tcp_client_store_remote(const uint8_t ip[4], uint16_t port)
{
    memcpy(g_tcp_client.host_ip, ip, sizeof(g_tcp_client.host_ip));
    g_tcp_client.host_port = port;
}

/** @brief 更新远端地址并通知 Client 任务放弃正在建立或使用的连接。 */
__attribute__((used)) void app_tcp_client_set_remote(const uint8_t ip[4], uint16_t port)
{
    /* 上电装载早于 Client 任务。锁发布前只复制配置，不在临界区内等锁。 */
    taskENTER_CRITICAL();
    if (s_tcp_client_tx_mutex == NULL) {
        tcp_client_store_remote(ip, port);
        taskEXIT_CRITICAL();
        return;
    }
    taskEXIT_CRITICAL();

    if (osMutexAcquire(s_tcp_client_tx_mutex, osWaitForever) != osOK)
        return;
    tcp_client_store_remote(ip, port);
    s_tcp_client_link_down = true;
    osMutexRelease(s_tcp_client_tx_mutex);
}

uint8_t *app_tcp_client_get_host_ip(void)
{
    return g_tcp_client.host_ip;
}

uint16_t app_tcp_client_get_host_port(void)
{
    return g_tcp_client.host_port;
}

static bool tcp_client_remote(ip_addr_t *addr, uint16_t *port)
{
    if (osMutexAcquire(s_tcp_client_tx_mutex, osWaitForever) != osOK)
        return false;
    const uint8_t *ip = g_tcp_client.host_ip;
    IP4_ADDR(addr, ip[0], ip[1], ip[2], ip[3]);
    *port = g_tcp_client.host_port;
    bool configured = ((ip[0] | ip[1] | ip[2] | ip[3]) != 0U) && (*port != 0U);
    /* 仅在取新快照时复位。握手期间的变更必须保留到发布前复核。 */
    s_tcp_client_link_down = !configured;
    osMutexRelease(s_tcp_client_tx_mutex);
    return configured;
}

static bool tcp_client_connect(struct netconn *conn, const ip_addr_t *addr, uint16_t port)
{
    if (s_tcp_client_link_down)
        return false;
    netconn_set_nonblocking(conn, 1);
    err_t err = netconn_connect(conn, addr, port);
    if (err != ERR_OK && err != ERR_INPROGRESS)
        return false;

    uint32_t start = osKernelGetTickCount();
    while (!s_tcp_client_link_down && (uint32_t)(osKernelGetTickCount() - start) < 4000U) {
        LOCK_TCPIP_CORE();
        bool pending = conn->state == NETCONN_CONNECT;
        bool connected = conn->state == NETCONN_NONE && conn->pcb.tcp != NULL;
        UNLOCK_TCPIP_CORE();
        if (!pending)
            return connected;
        osDelay(500);
    }
    return false;
}

/** @brief 由 Client 任务持发送锁设置连接参数并发布通道。 */
void tcp_client_channel_init(tcp_client_channel_t *self, void *conn, channel_t *tmpl)
{
    struct netconn *client = conn;
    if (client == NULL)
        return;
    LOCK_TCPIP_CORE();
    struct tcp_pcb *pcb = client->pcb.tcp;
    if (pcb == NULL) {
        UNLOCK_TCPIP_CORE();
        return;
    }
    netconn_set_nonblocking(client, 0);
    ip_set_option(pcb, SOF_KEEPALIVE);
    pcb->keep_idle  = 10000;
    pcb->keep_intvl = 2000;
    pcb->keep_cnt   = 3;
    UNLOCK_TCPIP_CORE();

    netconn_set_sendtimeout(client, TCP_CLI_SEND_TIMEOUT_MS);
    netconn_set_recvtimeout(client, TCP_CLI_RECV_POLL_MS);
    self->me       = *tmpl;
    self->me.state = CH_STATE_UP;
    self->conn     = conn;
    app_channel_register(CH_ID_TCP_CLIENT, &self->me);
}

static void tcp_client_receive(struct netconn *conn)
{
    while (!s_tcp_client_link_down) {
        struct netbuf *buf;
        err_t err = netconn_recv(conn, &buf);
        if (err == ERR_TIMEOUT)
            continue;
        if (err == ERR_MEM) {
            osDelay(2);
            continue;
        }
        if (err != ERR_OK)
            break;

        /* 单字节分片也要投递。任一段失败后丢弃本链剩余部分并断开。 */
        do {
            void *data;
            uint16_t len;
            if (s_tcp_client_link_down)
                break;
            if (netbuf_data(buf, &data, &len) != ERR_OK ||
                (len > 0 && !app_channel_dispatch(&s_tcp_client_conn_ch.me, data, len))) {
                s_tcp_client_link_down = true;
                break;
            }
        } while (netbuf_next(buf) >= 0);
        netbuf_delete(buf);
    }
    s_tcp_client_link_down = true;
}

/** @brief 未配置时空转，已配置时循环连接并服务远端。 */
void tcp_client_task(void *argument)
{
    (void)argument;

    while (s_tcp_client_tx_mutex == NULL) {
        const osMutexAttr_t tx_mutex_attr = {.name      = "tcp_cli_tx_lock",
                                             .attr_bits = osMutexPrioInherit};
        osMutexId_t mutex = osMutexNew(&tx_mutex_attr);
        if (mutex == NULL) {
            osDelay(500);
            continue;
        }
        /* 与上电配置写入互斥，创建互斥量本身不能放在临界区。 */
        taskENTER_CRITICAL();
        s_tcp_client_tx_mutex = mutex;
        taskEXIT_CRITICAL();
    }

    for (;;) {
        ip_addr_t addr;
        uint16_t port;
        if (!tcp_client_remote(&addr, &port)) {
            osDelay(1000);
            continue;
        }

        struct netconn *conn = netconn_new(NETCONN_TCP);
        if (conn == NULL) {
            osDelay(1000);
            continue;
        }
        if (!tcp_client_connect(conn, &addr, port)) {
            netconn_delete(conn);
            osDelay(1000);
            continue;
        }

        if (osMutexAcquire(s_tcp_client_tx_mutex, osWaitForever) != osOK) {
            netconn_delete(conn);
            osDelay(1000);
            continue;
        }
        if (!s_tcp_client_link_down)
            tcp_client_channel_init(&s_tcp_client_conn_ch, conn, &g_tcp_client_channel_tmpl);

        if (s_tcp_client_conn_ch.conn == conn) {
            osMutexRelease(s_tcp_client_tx_mutex);
            tcp_client_receive(conn);

            /* 销毁前等待本通道在途发送退出，接收循环已在当前任务结束。 */
            while (osMutexAcquire(s_tcp_client_tx_mutex, osWaitForever) != osOK)
                osDelay(1);
            app_channel_register(CH_ID_TCP_CLIENT, nullptr);
            s_tcp_client_conn_ch.me.state = CH_STATE_DOWN;
            s_tcp_client_conn_ch.me.ops   = nullptr;
            s_tcp_client_conn_ch.conn     = NULL;
        }
        netconn_set_sendtimeout(conn, TCP_CLI_CLOSE_TIMEOUT_MS);
        netconn_close(conn);
        netconn_delete(conn);
        osMutexRelease(s_tcp_client_tx_mutex);
        osDelay(1000);
    }
}
