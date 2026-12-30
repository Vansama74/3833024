/**
 * @file    app_dispatch.c
 * @brief   协议调度框架实现（Application 层核心）
 *
 * 接收：物理接口 → 通道任务 → app_channel_dispatch() → ring buffer + g_ch_queue
 *       → frame_dispatch_task() → 协议探测 → frame_queue → 协议处理任务；
 * 发送：ch_ops 虚表分派（OCP）。全部调度状态收敛于 dispatch_ctx_t g_dispatch。
 * 多协议共享 RB / 绑定矩阵见 doc/05_协议模块多协议兼容优化/01_architecture.md。
 */

#include "app_dispatch.h"
#include "FreeRTOS.h"
#include "cmsis_os2.h"
#include "bit_utils.h"
#include "initcall.h"
#include "app_factory_test.h"
#include "pl_task_static.h"
#include <string.h>

/* ---- WAIT 头阻塞预算（any_wait 强制重同步阈值）----
 * 帧头已匹配但数据未到齐、且头部前缀在预算内**无任何前进** → 判「残帧卡头」，
 * 强制 skip 1 字节重同步（见 frame_dispatch_task）。取值 1000ms = 最长帧
 * （RLS 530B @9600bps ≈ 552ms）的 ~1.8× 余量；不可取 500ms（会打断合法长帧，
 * 依据见 doc/15 §9）。可用 -DFRAME_WAIT_BUDGET_MS=xxx 覆盖。 */
#ifndef FRAME_WAIT_BUDGET_MS
#define FRAME_WAIT_BUDGET_MS 1000U
#endif

/* TCP 流可以分段入环。超时后上层拆连接，禁止悄悄截短后拼接下一帧。 */
#define DISPATCH_TCP_WAIT_MS 100U
/* 串口分段入环。UDP 只等待前一整报腾出空间，MQTT 回调不等待。 */
#define DISPATCH_UART_WAIT_MS 20U
#define DISPATCH_UDP_WAIT_MS  10U

/* ---- 分发任务空闲滴答（ms）----
 * WAIT 预算原本只在「被通知唤醒后」检查：总线空闲（残帧卡头后无新字节）时预算
 * 永不到期，残帧可无限期卡在 RB 头部，被后续无关字节（如周期心跳的 0x0D）补齐
 * 成一个「看似合法」的帧被误认领。空闲滴答给等待补上时间维度：超时且无通知时，
 * 对在册 RB 兑现同一预算判据（见 _wait_budget_poll）。
 * 100ms 远小于任何正常分块间隔，不干扰合法攒帧；可用 -D 覆盖。 */
#ifndef DISPATCH_IDLE_POLL_MS
#define DISPATCH_IDLE_POLL_MS 100U
#endif

/* 栈 + TCB 落 CCMRAM（启动期创建一次、永不退出；任务栈仅被 CPU 访问，不经 DMA） */
PL_TASK_STATIC_STORAGE(frame_dispatch, 256);

/* ---- g_ch_queue 静态分配 ---- */
static StaticQueue_t s_ch_queue_cb;
static uint32_t s_ch_queue_buf[1]; /* 只合并唤醒事件，不保存通道指针 */

static const osMessageQueueAttr_t s_ch_queue_attr = {
    .name    = "g_ch_queue",
    .cb_mem  = &s_ch_queue_cb,
    .cb_size = sizeof(s_ch_queue_cb),
    .mq_mem  = s_ch_queue_buf,
    .mq_size = sizeof(s_ch_queue_buf),
};

/* ---- 帧分发任务缓冲区 ---- */
static _Alignas(frame_msg_t) uint8_t _msg_dispatch_buf[sizeof(frame_msg_t) + FRAME_DATA_MAX_LEN];

/* 接收状态按通道独立，读写均持本槽 RB 锁。 */
enum {
    RX_IDLE,
    RX_WAIT_HEAD, /**< 普通半帧，按头部指纹计时。 */
    RX_DRAIN_GAP, /**< 串口入环超时，只处理缺口前已入环的数据。 */
};
static uint8_t  s_rx_state[CH_ID_MAX];
static uint32_t s_wait_tick[CH_ID_MAX];
static uint32_t s_wait_head_fp[CH_ID_MAX];
static uint32_t s_link_gen[CH_ID_MAX];

/* 一个逻辑通道一个静态缓冲。未选编协议时弱引用为空，不占用数据区。 */
extern ring_buffer_t *rb_provide_rs485(void) __attribute__((weak));
extern ring_buffer_t *rb_provide_rs232(void) __attribute__((weak));
extern ring_buffer_t *rb_provide_tcp_server(void) __attribute__((weak));
extern ring_buffer_t *rb_provide_tcp_client(void) __attribute__((weak));
extern ring_buffer_t *rb_provide_udp(void) __attribute__((weak));
extern ring_buffer_t *rb_provide_udp_cq(void) __attribute__((weak));
extern ring_buffer_t *rb_provide_udp_gzol(void) __attribute__((weak));
extern ring_buffer_t *rb_provide_mqtt(void) __attribute__((weak));

static const struct {
    ring_buffer_t *(*provide)(void);
    const char *name;
    uint16_t size;
} s_slots[CH_ID_MAX] = {
    [CH_ID_RS485]      = {rb_provide_rs485,      "rb_rs485", RB_SIZE_RS485},
    [CH_ID_RS232]      = {rb_provide_rs232,      "rb_rs232", RB_SIZE_RS232},
    [CH_ID_TCP_SERVER] = {rb_provide_tcp_server, "rb_tcps",  RB_SIZE_TCP},
    [CH_ID_TCP_CLIENT] = {rb_provide_tcp_client, "rb_tcpc",  RB_SIZE_TCP},
    [CH_ID_UDP]        = {rb_provide_udp,        "rb_udp",   RB_SIZE_RJ45},
    [CH_ID_UDP_CQ]     = {rb_provide_udp_cq,     "rb_cq",    RB_SIZE_RJ45},
    [CH_ID_UDP_GZOL]   = {rb_provide_udp_gzol,   "rb_gzol",  RB_SIZE_RJ45},
    [CH_ID_MQTT]       = {rb_provide_mqtt,       "rb_mqtt",  RB_SIZE_RJ45},
};

/* ================================================================
 *  调度上下文 — 全部运行时的唯一状态聚合
 *
 *  新增调度相关字段只需在此结构体中增加即可，
 *  所有调度函数统一通过 g_dispatch 访问。
 * ================================================================ */

dispatch_ctx_t g_dispatch;           /**< 全局调度上下文 */
osThreadId_t g_dispatch_task_handle; /**< 帧分发任务句柄（外部用于 Suspend/Resume） */
volatile uint32_t g_dispatch_drop_count; /**< 推入协议队列失败（背压超时）丢帧数 */
volatile uint32_t g_dispatch_bind_fail_count;
volatile uint32_t g_dispatch_rx_drop_count[CH_ID_MAX];

/* ================================================================
 *  工具函数
 * ================================================================ */

/**
 * @brief 协议掩码 → 数组索引
 *
 * 通过 bit_ctz64 计算尾零位数，将 bitmask 映射为 0~63 的索引。
 *
 * @param mask  协议掩码（必须是 2 的幂或 0）
 * @return      对应的数组索引，mask=0 返回 0xFF
 */
uint8_t proto_index(proto_mask_t mask)
{
    if (mask == 0) return 0xff;
    return bit_ctz64(mask);
}

/* ================================================================
 *  协议注册 — 协议模块通过 sw_app_initcall 自注册
 *
 *  各协议模块的 init 函数中调用以下函数完成注册：
 *    1. app_proto_acquire_buf()  — 获取环形缓冲区
 *    2. app_proto_register()     — 注册探测函数 + 缓冲区，自动分配掩码并返回
 *    3. app_proto_bind_channel() — 声明该协议走哪些通道
 *    4. osThreadNew()            — 创建协议处理任务
 * ================================================================ */

/**
 * @brief 注册协议探测函数和环形缓冲区，自动分配掩码
 * @param probe  帧探测函数指针
 * @param rb     环形缓冲区指针
 * @return       自动分配的协议掩码（2 的幂），0 = 槽位已满
 */
proto_mask_t app_proto_register(proto_probe_fn_t probe, ring_buffer_t *rb)
{
    if (rb == nullptr || probe == nullptr)
        return 0;

    /* 找第一个空闲位（64 槽位图；最低空闲位由 bit_ctz64 定位） */
    proto_mask_t free_bits = ~g_dispatch.registered_mask;
    if (free_bits == 0) {
        g_dispatch_bind_fail_count++;
        return 0;
    }

    uint8_t idx       = bit_ctz64(free_bits);
    proto_mask_t mask = (proto_mask_t)((proto_mask_t)1U << idx);

    g_dispatch.proto_rb[idx]    = rb;
    g_dispatch.proto_probe[idx] = probe;
    g_dispatch.registered_mask |= mask;

    return mask;
}

/**
 * @brief 设置协议的帧消息队列
 * @param mask   协议掩码
 * @param queue  队列句柄（osMessageQueueId_t，存储为 void *）
 *
 * 协议处理任务创建队列后调用，框架据此将完整帧推入对应队列。
 */
void app_proto_set_frame_queue(proto_mask_t mask, osMessageQueueId_t queue)
{
    uint8_t idx = proto_index(mask);
    if (idx >= PROTO_MAX_COUNT) return;
    g_dispatch.frame_queue[idx] = queue;
}

/* 注册只发生在启动期。一个 mask 只能关联其注册时的槽。 */
void app_proto_bind_channel(proto_mask_t mask, channel_id_t id)
{
    if ((unsigned)id >= CH_ID_MAX || id == CH_ID_RS232_1 || mask == 0 ||
        (mask & (mask - 1U)) || !(mask & g_dispatch.registered_mask) ||
        g_dispatch.proto_rb[proto_index(mask)] != g_dispatch.buf_pool[id]) {
        g_dispatch_bind_fail_count++;
        return;
    }
    g_dispatch.ch_proto_map[id] |= mask;
}

proto_mask_t app_proto_register_channel(proto_probe_fn_t probe, channel_id_t id)
{
    if ((unsigned)id >= CH_ID_MAX || id == CH_ID_RS232_1 || probe == nullptr) {
        g_dispatch_bind_fail_count++;
        return 0;
    }
    ring_buffer_t *rb = app_proto_acquire_buf(id, s_slots[id].size);
    if (rb == nullptr)
        return 0;
    proto_mask_t mask = app_proto_register(probe, rb);
    if (mask)
        app_proto_bind_channel(mask, id);
    return mask;
}

/**
 * @brief 查询某通道是否已有协议绑定（只读；越界返回 false）
 *
 * 供 app_boot.c 的通道启动编排使用：绑定关系全部由协议模块在 sw_board_init()
 * （sw_app_initcall）中声明，早于通道启动；未绑定的通道启动后无人消费数据，
 * 不启动可同时省下 netconn / DMA RX。
 */
bool app_dispatch_channel_has_proto(channel_id_t ch_id)
{
    if ((uint32_t)ch_id >= (uint32_t)CH_ID_MAX)
        return false;
    return g_dispatch.ch_proto_map[ch_id] != 0U;
}

/* 缓冲体为普通 SRAM，首次申请才建立本通道的优先级继承互斥量。 */
ring_buffer_t *app_proto_acquire_buf(uint8_t id, uint16_t size)
{
    if (id < CH_ID_MAX && s_slots[id].provide != nullptr && size <= s_slots[id].size) {
        ring_buffer_t *rb = g_dispatch.buf_pool[id];
        if (rb != nullptr)
            return rb;
        rb = s_slots[id].provide();
        if (rb != nullptr && rb->data != nullptr && rb->size == s_slots[id].size) {
            rb_init(rb, s_slots[id].name);
            if (rb->mutex != nullptr) {
                g_dispatch.buf_pool[id] = rb;
                return rb;
            }
        }
    }
    g_dispatch_bind_fail_count++;
    return nullptr;
}

/* ================================================================
 *  调度系统初始化 — sw_app_initcall(3)，同层按符号名字母序先于协议注册
 *
 *  创建 ch_queue → 创建 frame_dispatch_task → 返回。
 * ================================================================ */

void app_dispatch_init(void)
{
    g_dispatch.ch_queue = osMessageQueueNew(1U, sizeof(uint32_t), &s_ch_queue_attr);

    /* 帧分发任务：遍历 ring buffer，调用各协议的探测函数 */
    const osThreadAttr_t frame_dispatch_task_attr = {
        .name       = "frame_dispatch_task",
        .priority   = osPriorityNormal,
        PL_TASK_STATIC_ATTR(frame_dispatch, 256),
    };
    g_dispatch_task_handle = osThreadNew(frame_dispatch_task, nullptr, &frame_dispatch_task_attr);
}
sw_app_initcall(app_dispatch_init);

/* ================================================================
 *  frame_dispatch_task — 帧分发引擎（核心调度循环）
 *
 *  任意写入唤醒单消费者遍历已绑定槽。探测和取帧持同一把接收锁，
 *  队列背压和重新调度在锁外。通知不携带帧归属，旧唤醒不能恢复旧字节。
 * ================================================================ */

/**
 * @brief  环形缓冲区头部前缀指纹（WAIT 预算进度判据；调用者须已持 rb 锁）。
 *
 * 前 min(4, avail) 字节 + 参与字节数打包为 32 位指纹。判据意义：avail 增长
 *（数据变多）但头部不变时指纹不变——这正是区分「正常攒帧」与「残帧卡头」的关键。
 * @param  rb 环形缓冲区（持锁调用）；@param  avail 当前可读字节数。
 * @return 头部前缀指纹（avail==0 → 0）。
 */
static uint32_t _rb_head_fp(const ring_buffer_t *rb, uint16_t avail)
{
    uint8_t head[4];
    const uint16_t n = (avail < (uint16_t)sizeof(head)) ? avail : (uint16_t)sizeof(head);
    if (n == 0U)
        return 0U;
    rb_peek(rb, 0U, head, n, nullptr);

    uint32_t fp = (uint32_t)n;
    for (uint16_t i = 0U; i < n; i++)
        fp = (fp << 8) | head[i];
    return fp;
}

/**
 * @brief  WAIT 头阻塞预算检查（通知唤醒与空闲超时两条路径共用同一判据）。
 *
 * 判据 = 头部前缀指纹：指纹不变（头部无前进）且距预算起点超过
 * FRAME_WAIT_BUDGET_MS → 判「残帧卡头」，强制 skip 1 字节重同步；
 * 首次等待 / 头部已前进 → 重置本 RB 的预算起点。
 *
 * @param slot   逻辑通道 ID，预算状态按通道独立。
 * @param rb     环形缓冲区（**调用者须已持 rb 锁**；nullptr / 空缓冲直接返回 0）。
 * @param avail  当前可读字节数（调用者已取，避免重复 rb_avail）。
 * @return 强制重同步消费的字节数（0 = 未触发；1 = 已 skip 1 字节）。
 */
static uint16_t _wait_budget_poll(uint8_t slot, ring_buffer_t *rb, uint16_t avail)
{
    if (rb == nullptr || avail == 0U || slot >= CH_ID_MAX)
        return 0U;

    const uint32_t now = osKernelGetTickCount();
    const uint32_t fp  = _rb_head_fp(rb, avail);
    if (s_rx_state[slot] != RX_WAIT_HEAD || fp != s_wait_head_fp[slot]) {
        /* 首次等待 / 头部已前进 → 重置本 RB 的预算起点 */
        s_rx_state[slot]     = RX_WAIT_HEAD;
        s_wait_tick[slot]    = now;
        s_wait_head_fp[slot] = fp;
        return 0U;
    }
    if ((now - s_wait_tick[slot]) > pdMS_TO_TICKS(FRAME_WAIT_BUDGET_MS)) {
        /* 预算到期：头部前缀在预算时间内无任何前进 → 判残帧卡头，强制重同步 */
        return rb_skip(rb, 1, nullptr);
    }
    return 0U;
}

/* 写入已在锁内发布。令牌已满表示至少还有一次全通道扫描待执行。 */
static void dispatch_wake(void)
{
    const uint32_t wake = 1U;
    (void)osMessageQueuePut(g_dispatch.ch_queue, &wake, 0U, 0U);
}

/* 调用者持锁。每轮只处理一个候选，WAIT 超时后立即重试剩余字节。 */
static bool dispatch_one(uint8_t id, ring_buffer_t *rb, frame_msg_t *msg, osMessageQueueId_t *ready)
{
    uint16_t avail = rb_avail(rb, nullptr);
    channel_t *ch = app_channel_get(id);
    if (!avail || ch == nullptr)
        return false;

    bool wait = false;
    proto_mask_t probes = g_dispatch.ch_proto_map[id];
    while (probes) {
        uint8_t j = bit_ctz64(probes);
        probes &= probes - 1U;
        uint32_t len = 0;
        uint8_t aux = 0;
        proto_probe_sta_t state = g_dispatch.proto_probe[j](ch, rb, &len, &aux);
        if (state == PROTO_PROBE_WAIT) {
            wait = true;
            continue;
        }
        if (state != PROTO_PROBE_READY && state != PROTO_PROBE_SKIP)
            continue;
        if (!len || len > FRAME_DATA_MAX_LEN)
            continue;
        if (len > avail) {
            wait = true;
            continue;
        }

        if (state == PROTO_PROBE_SKIP) {
            rb_skip(rb, len, nullptr);
        } else {
            msg->ch = ch;
            msg->link_gen = app_channel_link_gen(id);
            msg->data_len = len;
            rb_read(rb, msg->data, len, nullptr);
            *ready = g_dispatch.frame_queue[j];
            if (*ready == nullptr)
                g_dispatch_drop_count++;
        }
        return true;
    }

    if (wait && s_rx_state[id] == RX_DRAIN_GAP) {
        /* 所有探测器都未取走完整帧，缺失的后缀已经无法补回。 */
        rb_flush(rb, nullptr);
        return true;
    }
    if (wait)
        return _wait_budget_poll(id, rb, avail) != 0U;

    /* 所有探测器拒绝。保留原有候选帧头集合，避免跳过坏帧后的短前缀。 */
    uint16_t k = 1U;
    while (k < avail && k < 64U) {
        uint8_t b;
        if (!rb_peekc(rb, k, &b, nullptr) || b == 0xFFU || b == 0x7BU || b == 0x5AU ||
            b == 0x0AU || b == 0x54U || b == 0xAAU)
            break;
        k++;
    }
    rb_skip(rb, k, nullptr);
    return true;
}

void frame_dispatch_task(void *argument)
{
    (void)argument;
    frame_msg_t *msg = (frame_msg_t *)(void *)_msg_dispatch_buf;
    for (;;) {
        uint32_t wake;
        (void)osMessageQueueGet(g_dispatch.ch_queue, &wake, NULL, pdMS_TO_TICKS(DISPATCH_IDLE_POLL_MS));
        for (uint8_t id = 0; id < CH_ID_MAX; id++) {
            ring_buffer_t *rb = g_dispatch.buf_pool[id];
            if (!rb || !g_dispatch.ch_proto_map[id])
                continue;
            /* 限制单槽连续消费，避免繁忙 TCP 或满协议队列独占分发任务。 */
            for (unsigned n = 0; n < 4U; n++) {
                osMessageQueueId_t ready = nullptr;
                rb_lock(rb);
                bool progress = dispatch_one(id, rb, msg, &ready);
                bool more = !rb_empty(rb, nullptr);
                /* 消费后重置头部计时，串口缺口则必须等到本槽排空。 */
                if (!more || (progress && s_rx_state[id] == RX_WAIT_HEAD))
                    s_rx_state[id] = RX_IDLE;
                rb_unlock(rb);
                if (ready != nullptr &&
                    (osMessageQueueGetMsgSize(ready) < sizeof(*msg) + msg->data_len ||
                     osMessageQueueGetMsgSize(ready) > sizeof(_msg_dispatch_buf) ||
                     osMessageQueuePut(ready, msg, 0, pdMS_TO_TICKS(10)) != osOK))
                    g_dispatch_drop_count++;
                if (!progress || !more)
                    break;
                if (n == 3U)
                    dispatch_wake();
            }
        }
    }
}

/* 注册/撤销和取帧在同一把锁下。指针和代次也供协议、发送任务独立回验。 */
void app_channel_register(channel_id_t id, channel_t *ch)
{
    if ((unsigned)id >= CH_ID_MAX || (ch && ch->ch_id != id))
        return;
    ring_buffer_t *rb = g_dispatch.buf_pool[id];
    if (rb)
        rb_lock(rb);
    __atomic_store_n(&g_dispatch.channels[id], nullptr, __ATOMIC_RELEASE);
    if (rb)
        rb_flush(rb, nullptr);
    s_rx_state[id] = RX_IDLE;
    __atomic_add_fetch(&s_link_gen[id], 1U, __ATOMIC_RELEASE);
    __atomic_store_n(&g_dispatch.channels[id], ch, __ATOMIC_RELEASE);
    if (rb)
        rb_unlock(rb);
}

channel_t *app_channel_get(channel_id_t id)
{
    if ((unsigned)id >= CH_ID_MAX)
        return nullptr;
    return __atomic_load_n(&g_dispatch.channels[id], __ATOMIC_ACQUIRE);
}

uint32_t app_channel_link_gen(channel_id_t id)
{
    if ((unsigned)id >= CH_ID_MAX)
        return 0;
    return __atomic_load_n(&s_link_gen[id], __ATOMIC_ACQUIRE);
}

static bool channel_current(const channel_t *ch, uint32_t gen)
{
    return ch != nullptr && app_channel_get(ch->ch_id) == ch && app_channel_link_gen(ch->ch_id) == gen;
}

bool app_frame_current(const frame_msg_t *msg)
{
    return msg != nullptr && channel_current(msg->ch, msg->link_gen);
}

int32_t channel_send_gen(channel_t *ch, const uint8_t *data, uint16_t len, uint32_t gen)
{
    if (!data || !len || !channel_current(ch, gen))
        return -1;
    const ch_ops_t *ops = ch->ops;
    if (!ops)
        return -1;
    if (ops->send_gen)
        return ops->send_gen(ch, data, len, gen);
    return ops->send ? ops->send(ch, data, len) : -1;
}

int32_t channel_send(channel_t *ch, uint8_t *data, uint16_t len)
{
    return ch ? channel_send_gen(ch, data, len, app_channel_link_gen(ch->ch_id)) : -1;
}

/* 调用者持锁并已确认整报空间。跨环尾的两段都复制成功后才发布写指针。 */
static bool copy_packet(ring_buffer_t *rb, const void *src, uint16_t len, dispatch_copy_fn_t copy)
{
    if (!copy)
        return rb_write(rb, src, len, nullptr) == len;
    uint16_t pos = rb->write_index;
    uint16_t first = rb->size - pos;
    if (first > len)
        first = len;
    if (copy(src, rb->data + pos, first, 0U) != first ||
        (len > first && copy(src, rb->data, len - first, first) != len - first))
        return false;
    rb->write_index = (pos + len) % rb->size;
    return true;
}

bool app_channel_dispatch_packet(const channel_t *ch, const void *src, uint16_t len,
                                 dispatch_copy_fn_t copy)
{
    if (!ch || !src || !len || !g_dispatch.ch_queue || !app_dispatch_channel_has_proto(ch->ch_id))
        return false;
    const uint8_t id = ch->ch_id;
    ring_buffer_t *rb = g_dispatch.buf_pool[id];
    const uint32_t gen = app_channel_link_gen(id);
    const bool tcp = id == CH_ID_TCP_SERVER || id == CH_ID_TCP_CLIENT;
    const bool uart = id == CH_ID_RS485 || id == CH_ID_RS232;
    const bool stream = tcp || uart;
    const uint32_t wait_ms = tcp ? DISPATCH_TCP_WAIT_MS : uart ? DISPATCH_UART_WAIT_MS :
                             id == CH_ID_MQTT ? 0U : DISPATCH_UDP_WAIT_MS;
    const uint32_t start = osKernelGetTickCount();
    uint16_t done = 0U;
    if (!rb || (stream && copy))
        return false;
    app_factory_mode_interrupt();
    do {
        /* MQTT 从 tcpip 线程投递，绝不在这里等锁、队列或空间。 */
        if (osMutexAcquire(rb->mutex, id == CH_ID_MQTT ? 0U : osWaitForever) != osOK)
            break;
        if (!channel_current(ch, gen)) {
            rb_unlock(rb);
            break;
        }
        if (stream) {
            /* 缺口前的完整帧仍由分发任务按序处理，新块在锁外等它排空。 */
            if (s_rx_state[id] != RX_DRAIN_GAP)
                done += rb_write(rb, (const uint8_t *)src + done, len - done, nullptr);
        } else if (rb_space(rb, nullptr) >= len) {
            /* 复制失败时写指针未发布。短复制不可当作空间不足重试。 */
            if (!copy_packet(rb, src, len, copy)) {
                rb_unlock(rb);
                break;
            }
            done = len;
        }
        /* 串口必须在解锁前标记缺口，防止分发任务已排空后才设标记。 */
        const bool uart_timeout = uart && done < len && osKernelGetTickCount() - start >= pdMS_TO_TICKS(wait_ms);
        if (uart_timeout)
            s_rx_state[id] = RX_DRAIN_GAP;
        rb_unlock(rb);
        if (done == len) {
            dispatch_wake();
            return true;
        }
        if (!wait_ms || (!stream && len >= rb->size))
            break;
        dispatch_wake();
        if (uart ? uart_timeout : osKernelGetTickCount() - start >= pdMS_TO_TICKS(wait_ms))
            break;
        osDelay(1U);
    } while (done < len);

    g_dispatch_rx_drop_count[id]++;
    return false;
}

bool app_channel_dispatch(const channel_t *ch, const uint8_t *data, uint16_t len)
{
    return app_channel_dispatch_packet(ch, data, len, nullptr);
}
