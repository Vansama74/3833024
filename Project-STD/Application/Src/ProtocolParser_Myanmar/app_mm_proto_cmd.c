/**
 * @file    app_mm_proto_cmd.c
 * @brief   缅甸 2D 费显协议 — 帧解析 + DryNode 车道灯调用
 *
 * 缅甸协议只把命令映射为 DEV_TL_* 灯位，硬件引脚、极性、互锁和切换死区
 * 由 Device/TrafficLight/DryNode 统一管理，不再直接接管 GPIO 或 EXTI。
 */

#include "app_mm_proto.h"

#include "dev_traffic_light.h"

/* 箭头落点交换开关（默认 false = 0x0A→左箭、0x0B→右箭）。
 * 由 mm_arrow_map_toggle() 翻转、mm_apply_init() 开机复位，不持久化。 */
static volatile bool s_mm_arrow_swapped;

/** @brief 缅甸灯位到 Device/TrafficLight 能力位的唯一映射。 */
static uint32_t _mm_tl_lamp(mm_lamp_t lamp)
{
    switch (lamp) {
        case MM_LAMP_RED: return DEV_TL_RED;
        case MM_LAMP_LEFT: return DEV_TL_ARROW_LEFT;
        case MM_LAMP_RIGHT: return DEV_TL_ARROW_RIGHT;
        default: return 0U;
    }
}

/**
 * @brief 通过 DryNode 后端驱动单个灯位。
 * @param lamp 目标灯位。
 * @param on true=开灯，false=关灯。
 */
void mm_apply_lamp(mm_lamp_t lamp, bool on)
{
    const uint32_t bit = _mm_tl_lamp(lamp);
    if (bit != 0U)
        (void)dev_traffic_light_set(bit, on);
}

/**
 * @brief 复位缅甸协议运行态箭头映射。
 * @note DryNode 的引脚接管和上电红灯由 hw_dev_initcall 完成，本函数不直接操作 GPIO。
 */
void mm_apply_init(void)
{
    s_mm_arrow_swapped = false;
}

/* ==========================================================================
 * ①b 箭头落点运行时交换（出厂测试开关；不做持久化）
 * ========================================================================== */

/**
 * @brief  命令 → 灯位的「箭头落点交换」唯一生效点（红灯原样返回）。
 * @param  lamp  `mm_parse_frame()` 得到的灯位。
 * @return 本次应按哪个灯位驱动（默认态原样返回；交换态 LEFT ⇄ RIGHT，语义详见
 *         doc/16_缅甸2D费显协议/README.md §13.2）。
 */
static mm_lamp_t _mm_effective_lamp(mm_lamp_t lamp)
{
    if (!s_mm_arrow_swapped)
        return lamp;
    if (lamp == MM_LAMP_LEFT)
        return MM_LAMP_RIGHT;
    if (lamp == MM_LAMP_RIGHT)
        return MM_LAMP_LEFT;
    return lamp; /* 红灯（0x90）不参与交换 */
}

bool mm_arrow_map_is_swapped(void)
{
    return s_mm_arrow_swapped;
}

bool mm_arrow_map_toggle(void)
{
    s_mm_arrow_swapped = !s_mm_arrow_swapped;


    return s_mm_arrow_swapped;
}

/* ==========================================================================
 * ② 帧解析（纯函数）
 * ========================================================================== */

/**
 * @brief  解析定长帧的字段与车道灯命令（纯函数；不校验结束码、无 XOR——文档未定义校验，
 *         详见 doc/16_缅甸2D费显协议/README.md §6）。
 */
mm_parsed_cmd_t mm_parse_frame(const uint8_t *raw, uint16_t raw_len)
{
    mm_parsed_cmd_t out = {
        .parsed = false,
        .cmd    = MM_CMD_OTHER,
        .lamp   = MM_LAMP_RED,
        .on     = false,
    };

    /* probe 已保证长度与结构，这里再护一道（纯函数须自洽，便于宿主推演直接调用） */
    if (raw == NULL || raw_len != MM_FRAME_LEN)
        return out;
    if (raw[0] != MM_FRAME_HEAD || raw[1] != MM_FRAME_ADDR)
        return out;

    const uint8_t cmd_byte = raw[MM_CMD_OFFSET];
    const uint8_t arg      = raw[MM_ARG_OFFSET];

    switch (cmd_byte) {
        case (uint8_t)MM_CMD_LANE_RED: out.lamp = MM_LAMP_RED; break;
        case (uint8_t)MM_CMD_LANE_LEFT: out.lamp = MM_LAMP_LEFT; break;
        case (uint8_t)MM_CMD_LANE_RIGHT: out.lamp = MM_LAMP_RIGHT; break;
        default:
            /* 非本模块命令字：probe 已 SKIP，不会进队列；此处兜底返回未解析 */
            return out;
    }

    out.parsed = true;
    out.cmd    = (mm_cmd_t)cmd_byte;
    out.on     = (arg == 0x01U);
    return out;
}

/**
 * @brief  执行解析后的车道灯命令（无应答、无显示、无语音）。
 * @note   落点先经 `_mm_effective_lamp()` 交换单点再驱动（红灯不受影响，详见
 *         doc/16_缅甸2D费显协议/README.md §13）。
 */
void mm_execute_cmd(const mm_parsed_cmd_t *cmd)
{
    if (cmd == NULL || !cmd->parsed)
        return;

    mm_apply_lamp(_mm_effective_lamp(cmd->lamp), cmd->on);
}
