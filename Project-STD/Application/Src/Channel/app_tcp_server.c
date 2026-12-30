/**
 * @file    app_tcp_server.c
 * @brief   TCP 服务端单连接收发，服务任务独占 accept、接收和销毁。
 *
 * 发送锁保护通道发布、整帧发送和注销销毁。接收和分发不占发送锁。
 */

#include "app_tcp_server.h"

#include <stdatomic.h>
#include "pl_net_adapt.h"

#define TCP_SERVER_PORT          9528
#define TCP_SRV_SEND_TIMEOUT_MS  5000U /**< 整帧发送预算，单位 ms */
#define TCP_SRV_RECV_POLL_MS     500U  /**< 空闲时检查断链的间隔，单位 ms */
#define TCP_SRV_CLOSE_TIMEOUT_MS 200U  /**< 缩短异常连接对下次 accept 的阻塞，单位 ms */

static tcp_server_channel_t s_tcp_ch;
static osMutexId_t s_tcp_tx_mutex;
static atomic_bool s_tcp_link_down;

static int32_t tcp_send_gen(channel_t *ch, const uint8_t *data, uint16_t len, uint32_t gen)
{
    if (data == nullptr || len == 0 || s_tcp_tx_mutex == NULL ||
        osMutexAcquire(s_tcp_tx_mutex, osWaitForever) != osOK)
        return -1;

    struct netconn *conn = s_tcp_ch.conn;
    if (ch != &s_tcp_ch.me || app_channel_get(CH_ID_TCP_SERVER) != ch ||
        app_channel_link_gen(ch->ch_id) != gen || conn == NULL ||
        ch->state != CH_STATE_UP || s_tcp_link_down) {
        osMutexRelease(s_tcp_tx_mutex);
        return -1;
    }

    /* 单次写不阻塞，整帧共用一个预算，避免短写反复重启超时。 */
    uint32_t start = sys_now();
    size_t total   = 0;
    while (total < len && !s_tcp_link_down &&
           (uint32_t)(sys_now() - start) < TCP_SRV_SEND_TIMEOUT_MS) {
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
        s_tcp_link_down = true;
    osMutexRelease(s_tcp_tx_mutex);
    return total == len ? (int32_t)len : -1;
}

static int32_t tcp_send(channel_t *ch, const uint8_t *data, uint16_t len)
{
    return tcp_send_gen(ch, data, len, app_channel_link_gen(CH_ID_TCP_SERVER));
}

const ch_ops_t tcp_ch_ops = {
    .send     = tcp_send,
    .send_gen = tcp_send_gen,
};

channel_t g_tcp_server_channel_tmpl = {
    .ch_id = CH_ID_TCP_SERVER,
    .ops   = &tcp_ch_ops,
};

/* ---- 配置接口 ---- */
static uint16_t g_port = TCP_SERVER_PORT;

void app_tcp_server_set_port(uint16_t port)
{ g_port = port; }
uint16_t app_tcp_server_get_port(void)
{ return g_port; }

/* ---- 服务循环统计 ---- */
volatile int32_t  g_tcps_last_exit;   /**< 最近一次 conn 退出 err（lwIP err_t） */
volatile uint32_t g_tcps_exit_count;  /**< conn 退出次数 */
volatile int32_t  g_tcps_accept_err;  /**< 最近一次 accept 错误 */
volatile uint32_t g_tcps_bind_fail;   /**< bind 失败次数 */

osThreadId_t tcp_server_task_handle;
const osThreadAttr_t tcp_server_task_attr = {
    .name       = "tcp_server_task",
    .stack_size = 512 * 4, /* 预留链式接收及分发栈空间 */
    .priority   = osPriorityNormal,
};

static bool tcp_server_keepaliveinit(struct netconn *conn)
{
    /* 对端可在 accept 返回后立即复位，检查与访问 PCB 必须在同一核心锁内。 */
    LOCK_TCPIP_CORE();
    struct tcp_pcb *pcb = conn->pcb.tcp;
    bool ready = pcb != NULL;
    if (ready) {
        ip_set_option(pcb, SOF_KEEPALIVE);
        pcb->keep_idle  = 10000;
        pcb->keep_intvl = 2000;
        pcb->keep_cnt   = 3;
    }
    UNLOCK_TCPIP_CORE();
    return ready;
}

static err_t tcp_receive(struct netconn *conn)
{
    err_t err = ERR_OK;
    while (!s_tcp_link_down) {
        struct netbuf *buf;
        err = netconn_recv(conn, &buf);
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
            if (s_tcp_link_down)
                break;
            if (netbuf_data(buf, &data, &len) != ERR_OK ||
                (len > 0 && !app_channel_dispatch(&s_tcp_ch.me, data, len))) {
                err = ERR_BUF;
                s_tcp_link_down = true;
                break;
            }
        } while (netbuf_next(buf) >= 0);
        netbuf_delete(buf);
    }
    s_tcp_link_down = true;
    return err;
}

/** @brief 串行服务各客户端，连接的发布和回收与发送互斥。 */
void tcp_server_task(void *argument)
{
    (void)argument;

    while (s_tcp_tx_mutex == NULL) {
        const osMutexAttr_t tx_mutex_attr = {.name      = "tcp_srv_tx_lock",
                                             .attr_bits = osMutexPrioInherit};
        s_tcp_tx_mutex = osMutexNew(&tx_mutex_attr);
        if (s_tcp_tx_mutex == NULL)
            osDelay(500);
    }

    for (;;) {
        struct netconn *conn = netconn_new(NETCONN_TCP);
        if (conn == NULL) {
            /* 池耗尽（MEMP_NUM_NETCONN=8）→ 500ms 后重试（控制流不变）：
             * 表现为上位机连接超时/失败（listener 建不起来）。 */
            osDelay(500);
            continue;
        }
        /* SO_REUSEADDR：客户端断开后其连接在服务器侧进入 TIME_WAIT
         * （本地端口 = 监听口），未开复用时监听口重绑会持续失败
         * （ERR_USE，最长 ~2*MSL），期间新连接被 RST —— 现场形态正是
         * "ping 通、9528 连不上"。 */
        LOCK_TCPIP_CORE();
        ip_set_option(conn->pcb.tcp, SOF_REUSEADDR);
        UNLOCK_TCPIP_CORE();
        err_t err = netconn_bind(conn, IP_ADDR_ANY, g_port);
        if (err != ERR_OK) {
            g_tcps_bind_fail++;
            netconn_delete(conn);
            osDelay(500);
            continue;
        }
        netconn_listen(conn);

        /* 串行单客户端服务循环：同一 listener 反复 accept */
        for (;;) {
            struct netconn *newconn = NULL;
            err                     = netconn_accept(conn, &newconn);
            if (err != ERR_OK || newconn == NULL) {
                /* 瞬时错误（内存压力）重试 accept，不拆 listener —— 拆了重绑
                 * 会因 TIME_WAIT 进入长时间 bind 失败窗口（新连接被拒）。 */
                if (err == ERR_MEM || err == ERR_TIMEOUT) {
                    osDelay(10);
                    continue;
                }
                g_tcps_accept_err = (int32_t)err;
                osDelay(500);
                break;
            }

            if (!tcp_server_keepaliveinit(newconn)) {
                netconn_delete(newconn);
                continue;
            }
            netconn_set_sendtimeout(newconn, TCP_SRV_SEND_TIMEOUT_MS);
            netconn_set_recvtimeout(newconn, TCP_SRV_RECV_POLL_MS);

            if (osMutexAcquire(s_tcp_tx_mutex, osWaitForever) != osOK) {
                netconn_delete(newconn);
                continue;
            }
            s_tcp_ch.me       = g_tcp_server_channel_tmpl;
            s_tcp_ch.me.state = CH_STATE_UP;
            s_tcp_ch.conn     = newconn;
            s_tcp_link_down   = false;
            app_channel_register(CH_ID_TCP_SERVER, &s_tcp_ch.me);
            osMutexRelease(s_tcp_tx_mutex);

            g_tcps_last_exit = (int32_t)tcp_receive(newconn);
            g_tcps_exit_count++;

            /* 旧连接未注销、销毁前不能回到 accept 复用通道。 */
            while (osMutexAcquire(s_tcp_tx_mutex, osWaitForever) != osOK)
                osDelay(1);
            app_channel_register(CH_ID_TCP_SERVER, nullptr);
            s_tcp_ch.me.state = CH_STATE_DOWN;
            s_tcp_ch.me.ops   = nullptr;
            s_tcp_ch.conn     = NULL;
            netconn_set_sendtimeout(newconn, TCP_SRV_CLOSE_TIMEOUT_MS);
            netconn_close(newconn);
            netconn_delete(newconn);
            osMutexRelease(s_tcp_tx_mutex);
        }

        netconn_delete(conn);
    }
}
