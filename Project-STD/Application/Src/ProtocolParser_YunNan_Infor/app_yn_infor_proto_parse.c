/**
 * @file    app_yn_infor_proto_parse.c
 * @brief   云南信息提示屏帧校验与参数拆分，不读写外设
 */

#include "app_yn_infor_proto_parse.h"

#include <string.h>

bool yn_infor_header_valid(uint8_t code, const uint8_t *len)
{
    switch (code) {
        case YN_INFOR_PCMD_HOST_QUERY:
        case YN_INFOR_PCMD_SELF_CHECK:
        case YN_INFOR_PCMD_CLEAR:
            return !len || *len == 0U;
        case YN_INFOR_PCMD_ONE_LINE:
            return !len || *len > YN_INFOR_ONE_LINE_PREFIX_LEN;
        case YN_INFOR_PCMD_FULL_SCREEN:
            return !len || *len > YN_INFOR_FULL_SCREEN_PREFIX_LEN;
        case YN_INFOR_PCMD_FIXED_FMT:
            /* 最短客车帧含颜色、方式、三个数字和四个分隔符。 */
            return !len || *len >= YN_INFOR_FIXED_HDR_LEN + 7U;
        case YN_INFOR_PCMD_QUERY_IP:
            return !len || *len <= 1U;
        case YN_INFOR_PCMD_SET_IP:
            return !len || *len == YN_INFOR_NET_PAYLOAD_LEN;
        case YN_INFOR_PCMD_CIVIL_VOICE:
        case YN_INFOR_PCMD_BRIGHTNESS:
        case YN_INFOR_PCMD_VOLUME:
        case YN_INFOR_PCMD_PERIPHERAL:
        case YN_INFOR_PCMD_FONT_SIZE:
        case YN_INFOR_PCMD_FILL_ALL:
        case YN_INFOR_PCMD_VERSION:
            return !len || *len == 1U;
        default:
            return false; /* 包括仅作应答的 'C' */
    }
}

/* 只校验十进制语法。点两侧均须有数字，显示保留前导零和小数位。 */
static bool _number(const uint8_t *s, uint16_t n, bool allow_dot)
{
    if (!n)
        return false;
    for (uint16_t i = 0; i < n; ++i) {
        if (s[i] >= '0' && s[i] <= '9')
            continue;
        if (!allow_dot || s[i] != '.' || i == 0U || i + 1U == n)
            return false;
        allow_dot = false;
    }
    return true;
}

static bool _fixed(const uint8_t *data, uint16_t len, yn_infor_fixed_t *out)
{
    if (data[0] < '0' || data[0] > '2' || (data[1] != '0' && data[1] != '1'))
        return false;
    out->color = data[0] - '0';
    out->vehicle = data[1] - '0';

    /* 仅 ASCII 的竖线是分隔符，GBK 双字节的低字节也可能是 0x7C。 */
    const uint8_t *field[5] = {data + YN_INFOR_FIXED_HDR_LEN};
    uint16_t n[5];
    uint8_t k = 0;
    for (uint16_t i = YN_INFOR_FIXED_HDR_LEN; i < len; ++i) {
        if (data[i] == '|') {
            if (k == 4U)
                return false;
            n[k] = (uint16_t)(data + i - field[k]);
            field[++k] = data + i + 1U;
        } else if (data[i] >= 0x81U && data[i] <= 0xFEU) {
            if (++i == len || data[i] < 0x40U || data[i] > 0xFEU || data[i] == 0x7FU)
                return false;
        } else if (data[i] < 0x20U || data[i] > 0x7EU) {
            return false;
        }
    }
    if (k != 4U)
        return false;
    n[4] = (uint16_t)(data + len - field[4]);
    if (!_number(field[0], n[0], false) || !_number(field[1], n[1], true) ||
        !_number(field[2], n[2], true))
        return false;
    if (out->vehicle && (!_number(field[3], n[3], true) || !_number(field[4], n[4], true)))
        return false;

    out->f = (yn_infor_fixed_fields_t){
        .vehicle_type = field[0], .vehicle_type_len = n[0],
        .amount = field[1], .amount_len = n[1],
        .balance = field[2], .balance_len = n[2],
        .field4 = field[3], .field4_len = n[3],
        .field5 = field[4], .field5_len = n[4],
    };
    return true;
}

yn_infor_parsed_cmd_t yn_infor_parse_frame(const uint8_t *raw, uint16_t raw_len)
{
    yn_infor_parsed_cmd_t cmd = {.sta = YN_INFOR_PARSE_ERR_FRAME};
    if (!raw || raw_len < YN_INFOR_FRAME_OVERHEAD || raw[0] != YN_INFOR_STX ||
        raw[raw_len - 1U] != YN_INFOR_ETX || raw_len != raw[YN_INFOR_LEN_OFFSET] + YN_INFOR_FRAME_OVERHEAD)
        return cmd;

    const uint8_t code = raw[YN_INFOR_CMD_OFFSET];
    if (!yn_infor_header_valid(code, raw + YN_INFOR_LEN_OFFSET)) {
        cmd.sta = yn_infor_header_valid(code, NULL) ? YN_INFOR_PARSE_ERR_PARAM : YN_INFOR_PARSE_ERR_CMD;
        return cmd;
    }
    const uint8_t *p = raw + YN_INFOR_DATA_OFFSET;
    const uint8_t n = raw[YN_INFOR_LEN_OFFSET];
    cmd.cmd = (yn_infor_pcmd_t)code;
    cmd.data = p;
    cmd.data_len = n;
    cmd.sta = YN_INFOR_PARSE_ERR_PARAM;
    switch (cmd.cmd) {
        case YN_INFOR_PCMD_ONE_LINE:
            if (p[0] < '0' || p[0] > '2' || p[1] < '1' || p[1] > '5')
                return cmd;
            cmd.p.one_line = (yn_infor_one_line_t){
                .color = p[0] - '0', .row = p[1] - '1',
                .text = p + YN_INFOR_ONE_LINE_PREFIX_LEN, .text_len = n - YN_INFOR_ONE_LINE_PREFIX_LEN,
            };
            break;
        case YN_INFOR_PCMD_FULL_SCREEN:
            if (p[0] < '0' || p[0] > '2')
                return cmd;
            cmd.p.full_screen = (yn_infor_full_screen_t){
                .color = p[0] - '0', .x = p[1], .y = p[2],
                .text = p + YN_INFOR_FULL_SCREEN_PREFIX_LEN, .text_len = n - YN_INFOR_FULL_SCREEN_PREFIX_LEN,
            };
            break;
        case YN_INFOR_PCMD_FIXED_FMT:
            if (!_fixed(p, n, &cmd.p.fixed))
                return cmd;
            break;
        case YN_INFOR_PCMD_CIVIL_VOICE:
            if (p[0] < '0' || p[0] > '9')
                return cmd;
            cmd.p.civil_idx = p[0] - '0';
            break;
        case YN_INFOR_PCMD_BRIGHTNESS:
            if (p[0] < '0' || p[0] > '5')
                return cmd;
            cmd.p.brightness = p[0] - '0';
            break;
        case YN_INFOR_PCMD_VOLUME:
            if (p[0] < '1' || p[0] > '5')
                return cmd;
            cmd.p.volume = p[0] - '0';
            break;
        case YN_INFOR_PCMD_PERIPHERAL:
            cmd.p.peripheral = p[0];
            break;
        case YN_INFOR_PCMD_SET_IP:
            memcpy(cmd.p.setip.ip, p, 4);
            memcpy(cmd.p.setip.mask, p + 4, 4);
            memcpy(cmd.p.setip.gw, p + 8, 4);
            cmd.p.setip.port = (uint16_t)((p[12] << 8) | p[13]);
            if (!(p[0] | p[1] | p[2] | p[3]) || !cmd.p.setip.port)
                return cmd;
            break;
        case YN_INFOR_PCMD_FONT_SIZE:
            if (p[0] <= 2U)
                cmd.p.font.font_idx = p[0];
            else if (p[0] >= '0' && p[0] <= '2')
                cmd.p.font.font_idx = p[0] - '0';
            else
                return cmd;
            break;
        case YN_INFOR_PCMD_FILL_ALL:
            if (p[0] < 1U || p[0] > 7U)
                return cmd;
            cmd.p.fill_color = p[0];
            break;
        default:
            /* '1'、'2'、'5' 无参数，'B' 和版本查询忽略占位字节。 */
            break;
    }
    cmd.sta = YN_INFOR_PARSE_OK;
    return cmd;
}
