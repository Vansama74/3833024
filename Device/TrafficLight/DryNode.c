/**
 * @file    DryNode.c
 * @brief   车道灯后端 2：三路干接点 PE12/PE11/PE10（红 / 左下箭头 / 右下箭头）
 *
 * capability = RED | ARROW_LEFT | ARROW_RIGHT；推挽、无上下拉、低速。
 * **极性由 `_DRY_NODE_ACTIVE_LOW` 单一开关决定**：0 = 引脚高 = 点亮（当前文件值，
 * 与缅甸灯板定标口径一致）；1 = 引脚低 = 点亮（光耦/三极管输入常见接法）。
 * 引脚与接管顺序与缅甸协议 `app_mm_proto_cmd.c` 一致（同一组脚被两层各自接管）。
 * **极性各自独立**：本后端当前为高有效（`_DRY_NODE_ACTIVE_LOW = 0`），缅甸协议
 * `s_mm_lamp_map` 亦为高有效；同编时必须对齐极性（把本宏改 1 会与缅甸协议互相覆盖），
 * 否则二选一。
 * 上电默认态 = 红灯亮、两箭头灭（设备层互锁保证只有红灯一个态势）。
 * 灯板是单态势图形器件：基类 `TrafficLight.c` 已把态势组归一化为 one-hot（RED 优先），
 * 本后端按位逐线输出（收到多位 = 多位同亮属越权输入，正常路径不会出现）。
 *
 * 上电两段：① hw 段 `dev_traffic_light_dry_node_init`（`hw_dev_initcall`）接管引脚并点亮红灯；
 * ② sw 段 `_dry_node_default_state_assert`（`sw_post_initcall`，sw 段最后一级）再落一次默认态，
 * 保证同编的后来者（缅甸 `mm_apply_init()` 等在 `sw_app` 级接管同一组脚）不会改变最终稳态。
 * 复位到 ① 之间三根脚仍是 `Core/Src/gpio.c` 的 EXTI 输入 + 上拉；该窗口的实际灯态取决于
 * 极性开关（低有效 = 高 = 灭 ⇒ 上电全灭；高有效 = 高 = 亮 ⇒ 上电三图形短暂全亮），
 * 该窗口无法在设备层提前（`MX_GPIO_Init` 在 `hw_pl_initcall` 才配置）。
 *
 * 构建纪律：编入本后端时必须同时排除 RLS（RLS 干接点轮询会读回本板驱动电平），
 * 见 doc/构建开关总表.md §7.2。
 */

#include "dev_traffic_light.h"

#include "initcall.h"
#include "pl_gpio.h"

/* 极性单一开关：1 = 引脚低 = 点亮（低有效）；0 = 引脚高 = 点亮（高有效）。
 * 当前文件值 = 0（高有效，与缅甸灯板 2026-09-28 定标一致）。
 * 2026-11-11 J-Link 读回（本值 = 0）：GPIOE MODER=0x01501555（PE10/11/12 均输出）、
 * ODR=0x00001006 ⇒ PE12=1 / PE11=0 / PE10=0；把本值改 1 会翻成 PE12=0 / PE11=PE10=1。
 * 若现场灯板为低有效，改为 1 并同步 doc/16 §4.1 / doc/CLAUDE.md。 */
#define _DRY_NODE_ACTIVE_LOW 0U

/* 灯位 → 干接点引脚（唯一真源；改脚位只改本表） */
typedef struct {
    pl_port_t port;
    uint8_t   pin;
    uint32_t  lamp; /**< 对应 DEV_TL_* 位 */
} dry_node_line_t;

static const dry_node_line_t s_lines[] = {
    {.port = PL_PORT_E, .pin = 12U, .lamp = DEV_TL_RED},
    {.port = PL_PORT_E, .pin = 11U, .lamp = DEV_TL_ARROW_LEFT},
    {.port = PL_PORT_E, .pin = 10U, .lamp = DEV_TL_ARROW_RIGHT},
};

#define _DRY_NODE_COUNT (sizeof(s_lines) / sizeof(s_lines[0]))

typedef struct {
    dev_traffic_light_t me;
} dry_node_t;

/* 按位逐线输出：位为 1 = 点亮，位为 0 = 熄灭；电平由 `_DRY_NODE_ACTIVE_LOW` 推导。
 * 基类保证态势组至多一位 ⇒ 至多一条干接点处于点亮电平（单态势图形）。 */
static void _dry_node_apply(dev_traffic_light_t *dev, uint32_t mask)
{
    (void)dev;
    for (unsigned i = 0U; i < _DRY_NODE_COUNT; i++) {
        const bool on = (mask & s_lines[i].lamp) != 0U;
        pl_gpio_write(s_lines[i].port, s_lines[i].pin, on != (_DRY_NODE_ACTIVE_LOW != 0U));
    }
}

static const dev_traffic_light_ops_t _dry_node_ops = {
    .apply = _dry_node_apply,
};

static dry_node_t g_dry_node = {
    .me = {.ops = &_dry_node_ops, .capability = DEV_TL_RED | DEV_TL_ARROW_LEFT | DEV_TL_ARROW_RIGHT},
};

/**
 * @brief 接管三路干接点为推挽输出并建立上电默认红灯。
 *
 * 顺序（无毛刺）：① 写「灭」电平（引脚仍为输入 + 上拉，写 ODR 不驱动引脚）
 * → ② 按线摘 EXTI（不碰其它线、不碰 NVIC）→ ③ 切推挽输出（此刻起驱动「灭」）
 * → ④ 点亮红灯（发生在切成输出之后，「灭 → 亮」单调切换，无竞争窗口）。
 * 「灭」电平 = 低有效 ? 高 : 低，由 `_DRY_NODE_ACTIVE_LOW` 推导。
 * 收尾态由基类互锁落定为唯一态势 ⇒ 只有红灯一路为点亮电平，两箭头确定为熄灭电平。
 */
void dev_traffic_light_dry_node_init(void)
{
    for (unsigned i = 0U; i < _DRY_NODE_COUNT; i++) {
        pl_gpio_write(s_lines[i].port, s_lines[i].pin,
                      _DRY_NODE_ACTIVE_LOW != 0U); /* ① 灭 = 低有效时的高电平 */
        pl_gpio_release_exti(s_lines[i].port, s_lines[i].pin); /* ② 摘本线 EXTI */
        pl_gpio_config_output(s_lines[i].port, s_lines[i].pin); /* ③ 推挽输出 */
    }

    dev_traffic_light_register(&g_dry_node.me);
    dev_traffic_light_apply(DEV_TL_RED); /* ④ 上电默认红灯亮（车道关闭态） */
}
hw_dev_initcall(dev_traffic_light_dry_node_init);

/**
 * @brief 上电默认态的「最后写入」保证（幂等收尾）。
 *
 * 挂 `sw_post_initcall`（sw 段最后一级，晚于全部 `sw_app` 级 initcall）：本后端的三根脚与
 * 缅甸协议 `mm_apply_init()`（`sw_app` 级）共用，若同一固件把两层都编进来，最终电平取决于
 * 谁最后写。本函数把默认态再落一次，保证 sw 段结束时的稳态恒为「红灯点亮电平 + 两箭头熄灭电平」
 * 且三路为**推挽输出**（不依赖「恰好没人覆盖」）。
 *
 * 无毛刺：先按目标电平写 ODR（引脚若仍是输入则不驱动；已是输出则只重写同值），再把三路恢复
 * 成推挽输出——正常路径（无二次接管）六次写都是同值重写，三根脚电平零变化。
 * 目标电平 = 「红灯亮 + 两箭头灭」，再按 `_DRY_NODE_ACTIVE_LOW` 翻转。
 * 活动后端不是本后端时直接返回（后端互斥，正常不可达）。
 */
static void _dry_node_default_state_assert(void)
{
    if (dev_traffic_light_get() != &g_dry_node.me)
        return;

    for (unsigned i = 0U; i < _DRY_NODE_COUNT; i++) {
        const bool on = s_lines[i].lamp == DEV_TL_RED;
        pl_gpio_write(s_lines[i].port, s_lines[i].pin, on != (_DRY_NODE_ACTIVE_LOW != 0U));
    }
    for (unsigned i = 0U; i < _DRY_NODE_COUNT; i++)
        pl_gpio_config_output(s_lines[i].port, s_lines[i].pin);

    dev_traffic_light_apply(DEV_TL_RED);
}
sw_post_initcall(_dry_node_default_state_assert);
