/**
 * @file    app_yn_infor_proto.h
 * @brief   云南信息提示屏协议（`{` 帧族）公共定义
 *
 * 入站 '1'~'9'、'A'、'B'、'D'、'E'、0x01/0x02；四通道 RS485/RS232/TCP_S/TCP_C；
 * 'E' 字号持久化在 Sector11 与 LDI 共库（独立魔数记录）。
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "app_dispatch.h"

#define YN_INFOR_STX (0x7BU)
#define YN_INFOR_ETX (0x7DU)
#define YN_INFOR_HEAD_LEN (3U)
#define YN_INFOR_CMD_OFFSET (1U)
#define YN_INFOR_LEN_OFFSET (2U)
#define YN_INFOR_DATA_OFFSET (3U)
#define YN_INFOR_FRAME_OVERHEAD (4U)

#define YN_INFOR_PAYLOAD_MAX (255U)
#define YN_INFOR_FRAME_LEN_MAX (YN_INFOR_PAYLOAD_MAX + YN_INFOR_FRAME_OVERHEAD)
#define YN_INFOR_QUEUE_DEPTH (3U)
#define YN_INFOR_MSG_SIZE (sizeof(frame_msg_t) + YN_INFOR_FRAME_LEN_MAX)

#define YN_INFOR_ONE_LINE_PREFIX_LEN (2U)
#define YN_INFOR_FULL_SCREEN_PREFIX_LEN (3U)
#define YN_INFOR_NET_PAYLOAD_LEN (14U)
#define YN_INFOR_FIXED_HDR_LEN (2U) /* 颜色、客货标志 */

typedef struct {
    const uint8_t *vehicle_type;
    uint16_t vehicle_type_len;
    const uint8_t *amount;
    uint16_t amount_len;
    const uint8_t *balance;
    uint16_t balance_len;
    const uint8_t *field4;
    uint16_t field4_len;
    const uint8_t *field5;
    uint16_t field5_len;
} yn_infor_fixed_fields_t;

typedef struct {
    uint8_t color;
    uint8_t vehicle;
    yn_infor_fixed_fields_t f;
} yn_infor_fixed_t;

typedef enum {
    YN_INFOR_PCMD_HOST_QUERY  = '1',
    YN_INFOR_PCMD_SELF_CHECK  = '2',
    YN_INFOR_PCMD_ONE_LINE    = '3',
    YN_INFOR_PCMD_FULL_SCREEN = '4',
    YN_INFOR_PCMD_CLEAR       = '5',
    YN_INFOR_PCMD_FIXED_FMT   = '6',
    YN_INFOR_PCMD_CIVIL_VOICE = '7',
    YN_INFOR_PCMD_BRIGHTNESS  = '8',
    YN_INFOR_PCMD_VOLUME      = '9',
    YN_INFOR_PCMD_PERIPHERAL  = 'A',
    YN_INFOR_PCMD_QUERY_IP    = 'B',
    YN_INFOR_PCMD_GET_IP_ACK  = 'C', /**< 仅出站 */
    YN_INFOR_PCMD_SET_IP      = 'D',
    YN_INFOR_PCMD_FONT_SIZE   = 'E',
    YN_INFOR_PCMD_FILL_ALL    = 0x01,
    YN_INFOR_PCMD_VERSION     = 0x02,
} yn_infor_pcmd_t;

typedef enum {
    YN_INFOR_PARSE_OK = 0,
    YN_INFOR_PARSE_ERR_FRAME,
    YN_INFOR_PARSE_ERR_CMD,
    YN_INFOR_PARSE_ERR_PARAM,
} yn_infor_parse_sta_t;

typedef enum {
    YN_INFOR_EXEC_OK         = 0,
    YN_INFOR_EXEC_NO_DISPLAY = -1,
    YN_INFOR_EXEC_BAD_PARAM  = -2,
    YN_INFOR_EXEC_NOT_RUN    = -3,
    YN_INFOR_EXEC_NOT_MATCH  = -4,
} yn_infor_exec_ret_t;

typedef struct {
    uint8_t color;
    uint8_t row;
    const uint8_t *text;
    uint16_t text_len;
} yn_infor_one_line_t;

typedef struct {
    uint8_t color;
    uint8_t x;
    uint8_t y;
    const uint8_t *text;
    uint16_t text_len;
} yn_infor_full_screen_t;

typedef struct {
    uint8_t ip[4];
    uint8_t mask[4];
    uint8_t gw[4];
    uint16_t port;
} yn_infor_setip_t;

typedef struct {
    uint8_t font_idx; /**< 0→16 / 1→24 / 2→32 */
} yn_infor_font_t;

typedef struct {
    yn_infor_pcmd_t cmd;
    yn_infor_parse_sta_t sta;
    uint16_t data_len;
    const uint8_t *data;
    union {
        yn_infor_one_line_t one_line;
        yn_infor_full_screen_t full_screen;
        yn_infor_fixed_t fixed;
        yn_infor_setip_t setip;
        yn_infor_font_t font;
        uint8_t brightness;
        uint8_t volume;
        uint8_t peripheral;
        uint8_t civil_idx;
        uint8_t fill_color;
    } p;
} yn_infor_parsed_cmd_t;

void yn_infor_proto_init(void);
