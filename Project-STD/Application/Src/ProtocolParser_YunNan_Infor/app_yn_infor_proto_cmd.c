/**
 * @file    app_yn_infor_proto_cmd.c
 * @brief   云南信息提示屏命令执行。所有请求在同一个协议任务内串行处理。
 */

#include "app_yn_infor_proto_cmd.h"

#include <string.h>

#include "app_board_net_cfg.h"
#include "app_boot.h"
#include "app_ldi_int_cfg.h"
#include "app_light_sensor.h"
#include "app_render.h"
#include "app_scroll.h"
#include "dev_io_ctrl.h"
#include "dev_lane_light.h"
#include "dev_rs232_voice.h"
#include "stm32f4xx_hal.h"
#include "text_cvt.h"

static font_size_t s_size = FONT_16;
static const display_color_t s_colors[] = {COLOR_RED, COLOR_GREEN, COLOR_YELLOW};

/* 只在协议初始化时装载。'E' 保存的值等下次启动才生效。 */
bool yn_infor_font_cfg_load(void)
{
    static const font_size_t sizes[] = {FONT_16, FONT_24, FONT_32};
    uint8_t idx;
    bool valid = app_yn_infor_font_cfg_load(&idx) && idx < 3U;
    s_size = valid ? sizes[idx] : FONT_16;
    return valid;
}

/* 发送缓冲留在 SRAM，不能把 CCM 任务栈或接收队列的指针交给网口。 */
static void _reply(const frame_msg_t *source, uint8_t code, const uint8_t *data, uint8_t len)
{
    static uint8_t tx[YN_INFOR_NET_PAYLOAD_LEN + YN_INFOR_FRAME_OVERHEAD];
    if (len > YN_INFOR_NET_PAYLOAD_LEN)
        return;
    tx[0] = YN_INFOR_STX;
    tx[1] = code;
    tx[2] = len;
    memcpy(tx + YN_INFOR_DATA_OFFSET, data, len);
    tx[YN_INFOR_DATA_OFFSET + len] = YN_INFOR_ETX;
    channel_send_gen(source->ch, tx, len + YN_INFOR_FRAME_OVERHEAD, source->link_gen);
}

static void _query_ip(const frame_msg_t *source)
{
    app_board_net_cfg_t cfg;
    uint8_t payload[YN_INFOR_NET_PAYLOAD_LEN] = {0};
    if (app_board_net_cfg_get(&cfg) == 0) {
        memcpy(payload, cfg.ip, 4);
        memcpy(payload + 4, cfg.mask, 4);
        memcpy(payload + 8, cfg.gw, 4);
        payload[12] = (uint8_t)(cfg.port >> 8);
        payload[13] = (uint8_t)cfg.port;
    }
    _reply(source, YN_INFOR_PCMD_GET_IP_ACK, payload, sizeof(payload));
}

static int _set_ip(const frame_msg_t *source, const yn_infor_parsed_cmd_t *cmd)
{
    const yn_infor_setip_t *p = &cmd->p.setip;
    app_board_net_cfg_t cfg;
    /* 14B 网络参数只含 TCP 口，保留板级配置中独立的 UDP 口。 */
    const uint32_t udp = app_board_net_cfg_get(&cfg) == 0 ? cfg.udp_port : 20103U;
    if (app_board_net_cfg_update(p->ip, p->mask, p->gw, p->port, udp) != 0 ||
        app_board_net_cfg_get(&cfg) != 0 || cfg.port != p->port || cfg.udp_port != udp ||
        memcmp(cfg.ip, p->ip, 4) || memcmp(cfg.mask, p->mask, 4) || memcmp(cfg.gw, p->gw, 4))
        return YN_INFOR_EXEC_BAD_PARAM;

    _reply(source, cmd->cmd, cmd->data, YN_INFOR_NET_PAYLOAD_LEN);
    osDelay(100U);
    NVIC_SystemReset();
    return YN_INFOR_EXEC_OK;
}

static bool _positive(const uint8_t *s, uint16_t n)
{
    for (uint16_t i = 0; i < n; ++i)
        if (s[i] >= '1' && s[i] <= '9')
            return true;
    return false;
}

static void _speak(const char *text)
{
    uint8_t gbk[DEV_RS232_VOICE_MAX_TEXT];
    uint32_t len = sizeof(gbk);
    UTF8ToGBK(text, strlen(text), (char *)gbk, &len);
    dev_rs232_voice_play(gbk, (uint16_t)len);
}

/* 只修剪小数末尾的零，不经整数或浮点转换，不改变屏显原串。 */
static void _speak_fee(const uint8_t *amount, uint16_t n)
{
    if (!_positive(amount, n))
        return;
    if (memchr(amount, '.', n)) {
        while (n && amount[n - 1U] == '0')
            --n;
        if (n && amount[n - 1U] == '.')
            --n;
    }
    /* 语音板一次最多 200B，前后共六个 GBK 汉字，不截断金额。 */
    if (n > DEV_RS232_VOICE_MAX_TEXT - 12U)
        return;
    static const char prefix[] = "您好请交费";
    char text[sizeof(prefix) + DEV_RS232_VOICE_MAX_TEXT + sizeof("元")];
    memcpy(text, prefix, sizeof(prefix) - 1U);
    memcpy(text + sizeof(prefix) - 1U, amount, n);
    memcpy(text + sizeof(prefix) - 1U + n, "元", sizeof("元"));
    _speak(text);
}

/* app_render 文字按绝对右边界和下边界裁剪。每次只绘制一行。 */
static void _line(dev_display_t *d, uint16_t x, uint16_t y, display_color_t color,
                  const void *text, uint16_t len, font_enc_t enc)
{
    if (y >= d->screen_cols || x >= d->screen_rows || !len)
        return;
    app_render(&(render_cfg_t){
        .type = RENDER_TEXT, .x = x, .y = y, .w = d->screen_rows, .h = d->screen_cols,
        .color = color, .text = text, .len = len, .text_enc = enc,
        .font_size = s_size, .font_type = FONT_ST,
    });
}

static void _begin(dev_display_t *d, display_color_t background)
{
    app_scroll_render_lock();
    app_scroll_stop_all_nolock();
    dev_display_fill(d, 0, 0, d->screen_rows, d->screen_cols, background);
}

static void _coordinate(dev_display_t *d, const yn_infor_full_screen_t *p)
{
    if (p->x >= d->screen_rows || p->y >= d->screen_cols)
        return;
    _begin(d, COLOR_BLACK);
    uint16_t y = p->y;
    for (uint16_t i = 0; i < p->text_len && y < d->screen_cols; y += s_size) {
        const uint16_t start = i;
        while (i < p->text_len && p->text[i] != '\r' && p->text[i] != '\n')
            ++i;
        _line(d, p->x, y, s_colors[p->color], p->text + start, i - start, FONT_ENC_GBK);
        if (i == p->text_len)
            break;
        const uint8_t sep = p->text[i++];
        /* CRLF 和 LFCR 分别只换一行，连续同种换行仍保留空行。 */
        if (i < p->text_len && p->text[i] == (sep == '\r' ? '\n' : '\r'))
            ++i;
    }
    dev_display_commit_frame(d);
    app_scroll_render_unlock();
}

static void _value_row(dev_display_t *d, uint8_t row, display_color_t color,
                       const char *label, const uint8_t *value, uint16_t n, const char *unit)
{
    /* 数字为已校验的 ASCII。标签及单位是 UTF-8，整行交给渲染层转码。 */
    char text[YN_INFOR_PAYLOAD_MAX + sizeof("金额：元")];
    const size_t a = strlen(label);
    const size_t b = strlen(unit);
    if (a + n + b > sizeof(text))
        return;
    memcpy(text, label, a);
    memcpy(text + a, value, n);
    memcpy(text + a + n, unit, b);
    _line(d, 0, row * s_size, color, text, (uint16_t)(a + n + b), FONT_ENC_UTF8);
}

static void _fixed(dev_display_t *d, const yn_infor_fixed_t *p)
{
    const yn_infor_fixed_fields_t *f = &p->f;
    const display_color_t color = s_colors[p->color];
    const uint8_t *info[] = {f->field4, f->field5};
    const uint16_t len[] = {f->field4_len, f->field5_len};
    bool scroll[2] = {false, false};

    _begin(d, COLOR_BLACK);
    _value_row(d, 0, color, "车型：", f->vehicle_type, f->vehicle_type_len, "型");
    _value_row(d, 1, color, "金额：", f->amount, f->amount_len, "元");
    _value_row(d, 2, color, "余额：", f->balance, f->balance_len, "元");
    for (uint8_t i = 0; i < 2U; i++) {
        const uint16_t y = (3U + i) * s_size;
        if (y >= d->screen_cols || !len[i] || info[i][0] == ' ')
            continue;
        if (p->vehicle) {
            if (_positive(info[i], len[i]))
                _value_row(d, 3U + i, color, i ? "超重：" : "总重：", info[i], len[i], "吨");
        } else if (len[i] > 12U) {
            scroll[i] = true;
        } else {
            _line(d, 0, y, color, info[i], len[i], FONT_ENC_GBK);
        }
    }
    dev_display_commit_frame(d);
    app_scroll_render_unlock();

    /* start 可能创建引擎或停止旧槽。释放渲染锁后启动，两个槽各自复制帧中内容。 */
    for (uint8_t i = 0; i < 2U; i++)
        if (scroll[i])
            app_scroll_start(i, 0, (3U + i) * s_size, d->screen_rows, s_size, info[i], len[i],
                             SCROLL_DIR_LEFT, color, s_size, FONT_ST, 30U, 0U);
}

static int _display(const yn_infor_parsed_cmd_t *cmd)
{
    dev_display_t *d = dev_display_get();
    if (!d)
        return YN_INFOR_EXEC_NO_DISPLAY;
    switch (cmd->cmd) {
        case YN_INFOR_PCMD_ONE_LINE: {
            const yn_infor_one_line_t *p = &cmd->p.one_line;
            const uint16_t y = p->row * s_size;
            if (y >= d->screen_cols)
                break;
            app_scroll_render_lock();
            app_scroll_stop_all_nolock();
            dev_display_fill(d, 0, y, d->screen_rows, s_size, COLOR_BLACK);
            _line(d, 0, y, s_colors[p->color], p->text, p->text_len, FONT_ENC_GBK);
            app_scroll_render_unlock();
            break;
        }
        case YN_INFOR_PCMD_FULL_SCREEN:
            _coordinate(d, &cmd->p.full_screen);
            break;
        case YN_INFOR_PCMD_FIXED_FMT:
            _fixed(d, &cmd->p.fixed);
            break;
        case YN_INFOR_PCMD_CLEAR:
        case YN_INFOR_PCMD_FILL_ALL:
        case YN_INFOR_PCMD_VERSION: {
            _begin(d, cmd->cmd == YN_INFOR_PCMD_FILL_ALL ? (display_color_t)cmd->p.fill_color : COLOR_BLACK);
            if (cmd->cmd == YN_INFOR_PCMD_VERSION) {
                static const char text[] = "版本:" PROGRAM_CODE;
                _line(d, 0, 0, COLOR_RED, text, sizeof(text) - 1U, FONT_ENC_UTF8);
            }
            dev_display_commit_frame(d);
            app_scroll_render_unlock();
            break;
        }
        default:
            return YN_INFOR_EXEC_NOT_MATCH;
    }
    return YN_INFOR_EXEC_OK;
}

static int _brightness(uint8_t level)
{
    static const uint8_t map[] = {0, 3, 4, 5, 7, 8};
    dev_display_t *d = dev_display_get();
    if (!d)
        return YN_INFOR_EXEC_NO_DISPLAY;
    if (g_light_sensor_task_handle) {
        if (level == 0)
            osThreadResume(g_light_sensor_task_handle);
        else
            osThreadSuspend(g_light_sensor_task_handle);
    }
    if (level)
        dev_display_set_brightness(d, map[level]);
    return YN_INFOR_EXEC_OK;
}

int yn_infor_execute_cmd(const frame_msg_t *source, const yn_infor_parsed_cmd_t *cmd)
{
    if (!cmd || cmd->sta != YN_INFOR_PARSE_OK)
        return YN_INFOR_EXEC_NOT_RUN;

    switch (cmd->cmd) {
        case YN_INFOR_PCMD_HOST_QUERY: {
            const uint8_t ok = 0;
            _reply(source, cmd->cmd, &ok, 1U);
            break;
        }
        case YN_INFOR_PCMD_SELF_CHECK:
            /* 沿用系统上电流程，协议自检预留。 */
            break;
        case YN_INFOR_PCMD_FIXED_FMT: {
            const int result = _display(cmd);
            _speak_fee(cmd->p.fixed.f.amount, cmd->p.fixed.f.amount_len);
            return result;
        }
        case YN_INFOR_PCMD_CIVIL_VOICE: {
            static const char *const phrases[] = {
                "您好！欢迎行驶云南高速公路", "请出示通行卡",
                "谢谢合作祝您一路平安", "交易不成功请走人工车道",
            };
            if (cmd->p.civil_idx < 4U)
                _speak(phrases[cmd->p.civil_idx]);
            break;
        }
        case YN_INFOR_PCMD_BRIGHTNESS:
            return _brightness(cmd->p.brightness);
        case YN_INFOR_PCMD_VOLUME: {
            static const uint8_t map[] = {1, 3, 5, 7, 9};
            dev_rs232_voice_volume(map[cmd->p.volume - 1U]);
            break;
        }
        case YN_INFOR_PCMD_PERIPHERAL:
            if (cmd->p.peripheral & 2U)
                dev_lane_light_set(DEV_LANE_LIGHT_RED_CROSS);
            else if (cmd->p.peripheral & 1U)
                dev_lane_light_set(DEV_LANE_LIGHT_GREEN_ARROW);
            dev_io_flash_light((cmd->p.peripheral & 4U) != 0);
            break;
        case YN_INFOR_PCMD_QUERY_IP:
            _query_ip(source);
            break;
        case YN_INFOR_PCMD_SET_IP:
            return _set_ip(source, cmd);
        case YN_INFOR_PCMD_FONT_SIZE:
            if (app_yn_infor_font_cfg_save(cmd->p.font.font_idx) != 0)
                return YN_INFOR_EXEC_BAD_PARAM;
            _reply(source, cmd->cmd, cmd->data, 1U);
            break;
        case YN_INFOR_PCMD_VERSION: {
            static uint8_t version[] = PROGRAM_CODE;
            channel_send_gen(source->ch, version, sizeof(version) - 1U, source->link_gen);
            return _display(cmd);
        }
        default:
            return _display(cmd);
    }
    return YN_INFOR_EXEC_OK;
}
