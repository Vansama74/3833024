/**
 * @file    app_ldi_etc_bridge.c
 * @brief   LDI → 四川 ETC 费显协议转义钩子实现（组帧 + RS485/RS232 双口发送）
 *
 * LDI 执行层在命令成功执行后调用（钩子声明见 app_ldi_etc_bridge.h）；
 * 本模块把业务内容翻译为四川 ETC 出站帧（0A 命令 载荷 0D）从双口同发。
 * 映射表、默认口径、EIDE 开关与已知限制见 doc/20_LDI到四川ETC协议转义/README.md。
 */

#include "app_ldi_etc_bridge.h"

#include "app_dispatch.h"

/* 四川 ETC 出站帧字节（帧结构见 app_sc_etc_proto_parse.c） */
#define ETC_FRAME_HEAD      (0x0AU)
#define ETC_FRAME_TAIL      (0x0DU)
#define ETC_MODE_STATIC     (0x00U)
#define ETC_CMD_LIGHT_RED   (0x36U)
#define ETC_CMD_LIGHT_GREEN (0x37U)
#define ETC_CMD_ALARM_ON    (0x38U) /* 黄闪开 */
#define ETC_CMD_ALARM_OFF   (0x39U) /* 黄闪关 */
#define ETC_CMD_HEARTBEAT   (0x08U) /* 周期心跳（现场口径，非协议文档 0x50） */
#define ETC_CLEAR_BYTE      (0x20U) /* 显示数据首字节 0x20 = 清屏 */
#define ETC_PAD_BYTE        (0x20U) /* 定长数据区的尾部填充 */
#define ETC_ROW_FULL        (0x00U)
#define ETC_ROW_LINE_MAX    (0x06U) /* LDI 行号上限（对端实有 4 行，见 doc/20 §6） */
#define ETC_LINE_BREAK      (0x0AU) /* LDI 换行（执行层由 '_' 就地改写而来） */
#define ETC_LINE_SEP        (0x5FU) /* 旧版对端可识别的行分隔符 '_' */

/* 数据区为定长字段（1D 协议：全屏 56B = 28 汉字 / 单行 14B = 7 汉字）。
 * 超过字段长度的显示帧对端判「协议无效」，短于字段长度则按顺序续显 →
 * 组帧一律截断并按字段长度以 0x20 补齐。 */
#define ETC_DATA_LEN_FULL (56U)
#define ETC_DATA_LEN_LINE (14U)
#define ETC_FRAME_MAX     (ETC_DATA_LEN_FULL + 4U)

/** GBK 双字节首字节下限（≥ 0x81 视为与后一字节合成一个汉字） */
#define ETC_GBK_LEAD_MIN (0x81U)

/**
 * @brief  把 LDI 文本写入 ETC 定长数据区。
 * @param  dst    数据区（容量 ≥ width）
 * @param  width  字段长度（全屏 56 / 单行 14）
 * @param  text   源 GBK 文本
 * @param  len    源有效字节数
 * @return 写入的文本字节数（不含尾部填充；0 = 文本被过滤为空）
 * @note   0x0D 一律丢弃（与 ETC 帧尾定界符冲突）；0x0A 还原为旧版行分隔符 '_'
 *         （对端无换行语义，单字节控制符会被跳过或触发重同步）→ 数据区保证
 *         不含 0x0A / 0x0D；截断点落在 GBK 双字节汉字中间时回退 1 字节；
 *         余下空间以 0x20 填满字段。
 */
static uint16_t _etc_fill_data(uint8_t *dst, uint16_t width, const uint8_t *text, uint16_t len)
{
    uint16_t n = 0;

    for (uint16_t i = 0; i < len;) {
        uint8_t c = text[i];

        if (c == ETC_FRAME_TAIL) { /* 0x0D 丢弃，避免破坏帧定界 */
            i++;
            continue;
        }
        if (c == ETC_LINE_BREAK)
            c = ETC_LINE_SEP;

        if (c >= ETC_GBK_LEAD_MIN) {
            /* 双字节汉字：尾字节缺失、为 0x0D 或为 0x0A（非法 GBK 序列）时只丢首字节 */
            if ((uint16_t)(i + 1U) >= len || text[i + 1U] == ETC_FRAME_TAIL ||
                text[i + 1U] == ETC_LINE_BREAK) {
                i++;
                continue;
            }
            if ((uint16_t)(n + 2U) > width)
                break; /* 放不下整个汉字 → 截断 */
            dst[n++] = c;
            dst[n++] = text[i + 1U];
            i += 2U;
        } else {
            if ((uint16_t)(n + 1U) > width)
                break;
            dst[n++] = c;
            i++;
        }
    }

    const uint16_t used = n;
    while (n < width)
        dst[n++] = ETC_PAD_BYTE;

    return used;
}

/**
 * @brief  向 RS485 / RS232 双口发送同一份帧。
 * @param  data 帧字节（仅调用期间使用）
 * @param  len  帧长度
 * @note   通道未启动/未注册（指针为空）时静默跳过，发送返回值忽略。
 */
static void _etc_send(const uint8_t *data, uint16_t len)
{
    static const channel_id_t ids[] = {CH_ID_RS485, CH_ID_RS232};

    for (size_t i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
        channel_t *ch = app_channel_get(ids[i]);
        if (ch == nullptr)
            continue;
        (void)channel_send(ch, (uint8_t *)data, len);
    }
}

/** @brief 发送 ETC 无载荷命令帧：`0A 命令 0D` */
static void _etc_send_cmd(uint8_t cmd)
{
    const uint8_t frame[3] = {ETC_FRAME_HEAD, cmd, ETC_FRAME_TAIL};

    _etc_send(frame, sizeof(frame));
}

void app_ldi_etc_display(uint8_t row, const uint8_t *text, uint16_t len)
{
    if (text == nullptr || len == 0U || row > ETC_ROW_LINE_MAX)
        return;

    uint16_t width = (row == ETC_ROW_FULL) ? ETC_DATA_LEN_FULL : ETC_DATA_LEN_LINE;

    uint8_t frame[ETC_FRAME_MAX]; /* 定长字段 + 头尾，栈上；文本就地过滤入帧 */
    if (_etc_fill_data(&frame[3], width, text, len) == 0U)
        return; /* 文本被过滤为空 → 不发帧（整段 0x20 会被对端当清屏） */

    frame[0]          = ETC_FRAME_HEAD;
    frame[1]          = ETC_MODE_STATIC;
    frame[2]          = row;
    frame[3U + width] = ETC_FRAME_TAIL;

    _etc_send(frame, (uint16_t)(width + 4U));
}

void app_ldi_etc_clear(void)
{
    const uint8_t frame[5] = {
        ETC_FRAME_HEAD, ETC_MODE_STATIC, ETC_ROW_FULL, ETC_CLEAR_BYTE, ETC_FRAME_TAIL};

    _etc_send(frame, sizeof(frame));
}

void app_ldi_etc_lamp(uint8_t color)
{
    switch (color) {
        case 0x01: /* 绿 — 通行 */
            _etc_send_cmd(ETC_CMD_LIGHT_GREEN);
            break;
        case 0x02: /* 红 — 禁行 */
            _etc_send_cmd(ETC_CMD_LIGHT_RED);
            break;
        default: /* 03H 黄无 ETC 对应帧 → 不发 */
            break;
    }
}

void app_ldi_etc_alarm(bool on)
{
    _etc_send_cmd(on ? ETC_CMD_ALARM_ON : ETC_CMD_ALARM_OFF);
}

/** @brief 周期心跳：双口发送 `0A 08 0D`（由 LDI 定时任务每 3 秒调用一次） */
void app_ldi_etc_heartbeat(void)
{
    _etc_send_cmd(ETC_CMD_HEARTBEAT);
}
