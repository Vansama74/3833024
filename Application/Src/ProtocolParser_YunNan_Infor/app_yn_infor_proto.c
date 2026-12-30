/**
 * @file    app_yn_infor_proto.c
 * @brief   云南信息提示屏 — 注册 / 探测 / 帧任务
 *
 * 四个独立 mask 共用深度 3 的静态队列，缓冲串口和 TCP 粘包。
 * 源 RB 须 ≥259B/帧（与 doc/08 协议骨架 payload 上限一致）。
 */

#include "app_yn_infor_proto.h"

#include "FreeRTOS.h"
#include "initcall.h"
#include "pl_task_guard.h"
#include "pl_task_static.h"

#include "app_yn_infor_proto_cmd.h"
#include "app_yn_infor_proto_parse.h"

PL_TASK_STATIC_STORAGE(yn_infor_handle, 512);

#ifndef STD_ALL_PROTO
__attribute__((used)) char g_brace_proto_guard;
#endif

RB_PROVIDE_WEAK(rb_provide_rs485, RB_SIZE_RS485);
RB_PROVIDE_WEAK(rb_provide_rs232, RB_SIZE_RS232);
RB_PROVIDE_WEAK(rb_provide_tcp_server, RB_SIZE_TCP);
RB_PROVIDE_WEAK(rb_provide_tcp_client, RB_SIZE_TCP);

static osMessageQueueId_t s_yn_infor_queue;

[[gnu::section(".ccmram")]] static StaticQueue_t s_yn_infor_queue_cb;
[[gnu::section(".ccmram")]] static uint8_t s_yn_infor_queue_buf[YN_INFOR_QUEUE_DEPTH * YN_INFOR_MSG_SIZE];
static const osMessageQueueAttr_t s_yn_infor_queue_attr = {
    .name    = "yn_infor_q",
    .cb_mem  = &s_yn_infor_queue_cb,
    .cb_size = sizeof(s_yn_infor_queue_cb),
    .mq_mem  = s_yn_infor_queue_buf,
    .mq_size = sizeof(s_yn_infor_queue_buf),
};

/* 长度定界，数据内允许出现花括号。仅 READY 路径写 total_len。 */
static proto_probe_sta_t yn_infor_probe_frame(const channel_t *ch, const ring_buffer_t *rb,
                                              uint32_t *total_len, uint8_t *aux)
{
    (void)ch;
    (void)aux;
    const uint32_t avail = rb_avail(rb, NULL);
    if (!avail)
        return PROTO_PROBE_FAKE;

    uint8_t head[YN_INFOR_HEAD_LEN];
    rb_peek(rb, 0U, head, avail < sizeof(head) ? avail : sizeof(head), NULL);
    if (head[0] != YN_INFOR_STX)
        return PROTO_PROBE_FAKE;
    if (avail < 2U)
        return PROTO_PROBE_WAIT;
    const uint8_t *len = avail < sizeof(head) ? NULL : &head[YN_INFOR_LEN_OFFSET];
    if (!yn_infor_header_valid(head[YN_INFOR_CMD_OFFSET], len))
        return PROTO_PROBE_FAKE;
    if (!len || avail < *len + YN_INFOR_FRAME_OVERHEAD)
        return PROTO_PROBE_WAIT;

    const uint32_t n = *len + YN_INFOR_FRAME_OVERHEAD;
    uint8_t tail;
    rb_peek(rb, n - 1U, &tail, 1U, NULL);
    if (tail != YN_INFOR_ETX)
        return PROTO_PROBE_FAKE;
    *total_len = n;
    return PROTO_PROBE_READY;
}

static void _bind(ring_buffer_t *rb, channel_id_t channel)
{
    if (!rb)
        return;
    proto_mask_t mask = app_proto_register(yn_infor_probe_frame, rb);
    if (mask) {
        app_proto_set_frame_queue(mask, s_yn_infor_queue);
        app_proto_bind_channel(mask, channel);
    }
}

static void yn_infor_proto_handle_task(void *argument)
{
    (void)argument;
    [[gnu::section(".ccmram")]] static _Alignas(frame_msg_t) uint8_t msg_buf[YN_INFOR_MSG_SIZE]
        __attribute__((aligned(4)));
    frame_msg_t *msg = (frame_msg_t *)(void *)msg_buf;

    for (;;) {
        if (osOK != osMessageQueueGet(s_yn_infor_queue, msg, NULL, osWaitForever))
            continue;
        if (!app_frame_current(msg))
            continue;

        const yn_infor_parsed_cmd_t cmd = yn_infor_parse_frame(msg->data, (uint16_t)msg->data_len);
        if (cmd.sta == YN_INFOR_PARSE_OK)
            (void)yn_infor_execute_cmd(msg, &cmd);
    }
}

void yn_infor_proto_init(void)
{
    s_yn_infor_queue = osMessageQueueNew(YN_INFOR_QUEUE_DEPTH, YN_INFOR_MSG_SIZE, &s_yn_infor_queue_attr);
    if (s_yn_infor_queue == nullptr)
        return;

    (void)yn_infor_font_cfg_load();

    static const osThreadAttr_t s_yn_infor_task_attr = {
        .name       = "yn_infor_task",
        .priority   = osPriorityNormal,
        PL_TASK_STATIC_ATTR(yn_infor_handle, 512),
    };
    if (pl_task_create_checked(osThreadNew(yn_infor_proto_handle_task, NULL, &s_yn_infor_task_attr),
                               "yn_infor_task") == nullptr)
        return;

    _bind(app_proto_acquire_buf(RB_SLOT_RS485, RB_SIZE_RS485), CH_ID_RS485);
    _bind(app_proto_acquire_buf(RB_SLOT_RS232, RB_SIZE_RS232), CH_ID_RS232);
    proto_mask_t server = app_proto_register_channel(yn_infor_probe_frame, CH_ID_TCP_SERVER);
    proto_mask_t client = app_proto_register_channel(yn_infor_probe_frame, CH_ID_TCP_CLIENT);
    app_proto_set_frame_queue(server, s_yn_infor_queue);
    app_proto_set_frame_queue(client, s_yn_infor_queue);
}
sw_app_initcall(yn_infor_proto_init);
