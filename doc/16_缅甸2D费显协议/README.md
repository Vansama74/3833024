# 16 缅甸 2D 费显协议（车道灯开关量控制，RS232 定长 20 字节帧）

**现行配方（2026-12-30）**　在 EIDE 唯一的 `Debug` 目标上按[构建开关总表 §7.2 第 5 条](../构建开关总表.md#分项选择与其他组合)选编。默认目标编云南信息，制作缅甸固件时需切换业务协议。

- 编入 `ProtocolParser_Myanmar` 的两个源文件、缅甸厂测 `app_factory_test_mm.c`、`TrafficLight.c` 和三线后端 `DryNode.c`，保留 IAP 和显示基类。
- 排除云南信息、RLS 等其他业务协议、标准厂测、`DefaultTL.c`、`DryContact2.c` 及全部显示模组驱动。移除 `PROTO_CHONGQING`。
- 通信采用 RS232，DIP1 置 OFF，9600 8N1。现场测试帧见 §11，TEST 键交换箭头见 §13，上电红叉见 §14。
- 缅甸协议通过 `dev_traffic_light_set()` 申请灯位。DryNode 负责引脚，TrafficLight 负责互锁及切换死区。默认高有效。

协议依据为《2D缅甸费显协议》及现场命令约定。本文涉及 `mm_` 模块，与 doc/12 的 `app_md_*` 适配方案分开。
2026 年 9 至 10 月的目标、脚本、指令和诊断输出仅供追溯。构建只用 EIDE，仓库已移除旧构建入口和 `.analysis/`，业务层不再输出 RTT。

---

## 1. 功能范围

1. 新建缅甸费显协议解析模块，**只使用 RS232 通信**（`CH_ID_RS232`），**默认 9600 波特率**。
2. **只解析车道灯控制指令**：
   - `90 01` 红灯开 / `90 00` 红灯关
   - `0a 01` 左下箭头灯开 / `0a 00` 左下箭头灯关
   - `0b 01` 右下箭头灯开 / `0b 00` 右下箭头灯关
3. DryNode 独占 S1/S2/S3。红灯、左下箭头、右下箭头分别对应 S1、S2、S3，同时最多亮一盏。
4. TEST 键只互换后续两支箭头命令的落点，红灯不变，重启后恢复默认映射。

---

## 2. 协议事实（文档全文实读）

### 2.1 通信参数（文档第 2 节原文）

| 项 | 文档值 |
|---|---|
| 接口 | **RS232 标准接口** |
| 波特率 | **9600** |
| 数据位 / 校验位 / 停止位 | 8 BIT / 无 / 1 BIT |
| 起始码 | **0xFFH** |
| 机器地址 | **0xE0H** |
| 命令长度 | **20 字节** |
| 结束码 | **5 字节** |

文档第 3 节另规定：费显处理器若不能及时处理，需对收到的命令**按队列「先到先处理」缓存**
（本实现用 FreeRTOS 静态消息队列，深度 3，语义一致）。

### 2.2 帧格式（文档第 4 节原文 = 定长 20 字节）

> 原文：**起始码，机器地址，命令方式字，[命令内容]，结束码** / 1字节 1字节 1字节 12字节 5字节
> 结束码：`00 00 00 00 00`

| 偏移 | 长度 | 字段 | 取值 |
|---|---|---|---|
| 0 | 1B | 起始码 START | `0xFF` |
| 1 | 1B | 机器地址 ADDRESS | `0xE0` |
| 2 | 1B | 命令方式字 COMMAND | 见 §2.3 |
| 3 | 1B | DATA0（金额第 6 位／**车道灯开关量取值位**） | 见 §2.3 |
| 4..14 | 11B | DATA1~DATA11（金额其余位 + 重量位） | 数码管命令用；**车道灯命令位不参与** |
| 15..19 | 5B | 结束码（文档表内 = DATA12~DATA16 = 结束字符5..1） | `00 00 00 00 00` |

**无校验字段**（文档未定义 CRC/BCC/XOR）。文档示例逐字节核对均为 20 字节：

```
0x10 例1：FF E0 10 3A 3A 3A 3A 31 30 3A 3A 3A 3A 32 35 00 00 00 00 00   （金额10 / 总重25）
0x90 例1：FF E0 90 01 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 00 00 00 00 00   （红灯开）
0x0a 例2：FF E0 0a 00 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 00 00 00 00 00   （0x0a 关）
```

> **⚠ 用户口径与文档的差异**：用户写「`90 01`」，指的是**命令字 + DATA0 两字节**；
> 完整线上帧是**上行 20 字节**（`FF E0 90 01 3A×11 00×5`）。本模块按**完整 20 字节帧**
> 实现（文档第 4 节 + 例 1/例 2 均为 20 字节）。若现场上位机实际只发 2 字节裸命令，
> 则本 probe 判据需改 —— **列为 §8 Q2（最高优先级待确认项）**。

### 2.3 命令表（文档第 5 节：文档**只列出 5 条**）

| 命令字 | 文档标题 | 参数语义 | 本模块处理 |
|---|---|---|---|
| `0x10` | 数码管正常显示 | DATA0~DATA11 十二位，**每位低 4 位 BCD**，`0x3A` = 该位不显示 | **不处理**（整帧 SKIP 消费，不渲染） |
| `0x40` | LED 显示亮度设置 | DATA0 = 亮度 `0x00`~`0x0A`（`0x0A` 最亮） | **不处理**（SKIP） |
| `0x80` | 报警控制 | DATA0 的 **bit2 = 黄闪报警**：1 开 / 0 关 | **不处理**（SKIP；用户需求只列三个车道灯） |
| `0x90` | 红色车道灯控制 | DATA0：**1 开 / 0 关** | **红灯（S1）** |
| `0x0A` | 「红色车道灯控制命令」（标题）／注文写「1 为**绿色**车道灯开」（**文档自相矛盾**） | DATA0：1 开 / 0 关 | **左下箭头灯（S2）** |
| `0x0B` | **文档中不存在**（全文无 `0x0b`，文档在 `0x0a` 例 2 之后即结束） | — | **右下箭头灯（S3）——按用户口径实现** |

**应答**：文档**未定义任何应答**（无查询命令、无回执约定）→ 本模块**不回任何应答**。
**帧切分依据**：定长 20 字节 + 起始码/地址双重判别（无长度字段、无校验）。

### 2.4 同源 8051 固件交叉核对（3218008，MianDian_Fee）

该目录是缅甸费显上一代 8051 主板的**原始源码**（`C51_UART.C` / `main.c` / `PORT.H`），
与本文档帧结构一致，可作旁证：

- 接收状态机：`FRAME_HEAD(0xFF) → FRAME_ADDR(0xE0) → 收 17 字节 → 第 20 字节`，
  `g_u16ResvLen = 18`、`memcpy(..., 19)` ⇒ **同样是 20 字节定长帧**。
- `C51_UART.C` 里算了 XOR（`tempxor = buf[2] ^ buf[3..18]`）但**比对语句被注释**
  （`// if(tempxor == tmpsbuf)`）⇒ **XOR 从未生效**；文档也未定义校验。
  → 本模块**不校验**结束码/无 XOR（末字节不参与判别，见 §6）。
- 命令映射：`0x80`→C1、`0x90`→C2、`0x0A`→C3；上电 `C1=C2=C3=0`（**灯全灭**）。
- **注意差异**：8051 的三路开关量叫 **C1/C2/C3**（`PORT.H`：C1=P2^2、C2=P2^1、C3=P2^3，
  排线输出），个数与命令映射都**不是**用户口径的 S1/S2/S3（且**没有 0x0B**）——
  本次以**用户口径**为准，该差异列入 §8 Q1/Q3。

---

## 3. 命令、灯位和干接点的默认映射

| 命令字 | DATA0 | 灯位（用户口径） | 干接点 | MCU 引脚 | 本模块动作 |
|---|---|---|---|---|---|
| `0x90` | `0x01` / `0x00` | 红灯 | **S1** | **PE12** | 点亮（输出**高**）/ 熄灭（输出**低**） |
| `0x0A` | `0x01` / `0x00` | 左下箭头灯 | **S2** | **PE11** | 同上 |
| `0x0B` | `0x01` / `0x00` | 右下箭头灯 | **S3** | **PE10** | 同上 |

- `mm_execute_cmd()` 先按 TEST 键状态转换箭头方向，再由 `_mm_tl_lamp()` 映射到 `DEV_TL_RED`、`DEV_TL_ARROW_LEFT` 或 `DEV_TL_ARROW_RIGHT`。开、关命令都经过此次转换。
- 点亮另一灯位时先全灭，留足 10 ms 死区，再点亮目标。重复开同一盏灯不触发切换。关灯只清除指定灯位，关掉当前灯后保持全灭。紧接着开灯仍需补足剩余死区。
- 表中电平按高有效板填写。引脚表在 `Device/TrafficLight/DryNode.c`，极性由 `tl_dry_priv.h` 的 `DEV_TL_DRY_ACTIVE_LOW` 控制。低有效板设为 1，逻辑灯位不变，实际输出电平反转。
- 上电默认亮红灯。启动顺序见 §4，互锁实现见[通行灯抽象与实现](../02_LDI协议与外设接口/通行灯抽象与实现.md)。

---

## 4. 干接点 S1/S2/S3：2026-09-24 用户裁决、2026-09-28 现场实测修正

### 4.1 裁决内容（引脚 / 电气口径）

> **用户裁决（2026-09-24）**：三路干接点**复用原 SW1/SW2/SW3 端子**，方向**由输入改为输出**。
> **现场实测修正（2026-09-28，取代当日的「低有效」初判）**：极性为 **高有效** ——
> 复位板子、不发任何命令时**红灯（红叉）即亮**，此时固件按原「低有效」配置把三路输出**高电平
> 3.3V**（初始化即全「灭」档 = 输出高）；发 `FF E0 90 00 …`（红灯关）后 **65 脚（PE12）对地
> 仍是 3.3V、灯仍亮** ⇒ **3.3V = 点亮 = 该灯高电平点亮**，原 `active_low = true` 反了
> （解析/执行链本身正常，RTT `[mm]` 执行日志存在）。

| 干接点 | 灯位 | MCU 引脚 | 有效电平 | 驱动方式 | 上电初始态 | 关灯语义 |
|---|---|---|---|---|---|---|
| **S1** | 红灯（`0x90`） | **PE12** | **高有效**（点亮 = 输出**高**） | **推挽**（无上下拉、低速档） | **点亮（红叉，2026-09-29 起重为默认态）** | 断开（非脉冲） |
| **S2** | 左下箭头灯（`0x0A`） | **PE11** | 同上 | 同上 | 灭（输出低） | 断开 |
| **S3** | 右下箭头灯（`0x0B`） | **PE10** | 同上 | 同上 | 灭（输出低） | 断开 |

- `hw_dev_initcall` 执行 `_dry_node_init()`，先调用 `tl_dry_prepare()`，然后由 `dev_traffic_light_register()` 点亮红灯。
- `sw_dev_initcall` 创建带优先级继承的静态互斥锁。`sw_app_initcall` 中的 `mm_apply_init()` 只复位箭头交换标志。协议任务随后按帧切灯。

### 4.2 EXTI 接管与安全论证（阶段二核心，逐条可复核）

PE10/PE11/PE12 原来是 **SW1/SW2/SW3 输入**（`Core/Src/gpio.c`：`GPIO_MODE_IT_FALLING` + `GPIO_PULLUP`，
EXTI 线 10/11/12 汇入 `EXTI15_10_IRQn`；`Device/IO/dev_key.c` 注册回调）。接管为输出时必须**只摘这三条线**：

1. **先读 HAL 源码（不凭记忆）**：
   - `HAL_GPIO_DeInit()`（`Drivers/STM32F4xx_HAL_Driver/Src/stm32f4xx_hal_gpio.c`）—— 会清
     `EXTI->IMR/EMR/RTSR/FTSR` 与 `SYSCFG->EXTICR[n]`，但**只有在该线当前映射到本端口时才清**，
     且**全文件从不写 `EXTI->PR`**（grep 实证：该文件内无 `EXTI->PR`）；
   - `HAL_GPIO_Init()` —— 其 EXTI 配置块由 `if((GPIO_Init->Mode & EXTI_MODE) != 0)` 守卫，
     `GPIO_MODE_OUTPUT_PP` **不进入该分支** ⇒ 输出配置对 EXTI **零副作用**（同样不写 `PR`）。
   ⇒ 结论：**挂起标志必须自己清**，其余按线显式清最稳（不依赖 DeInit 的条件判断）。
2. **实现**（`Platform/Src/pl_gpio.c` 的 `pl_gpio_release_exti()`，逐线）：
   `EXTI->IMR &= ~line`（中断屏蔽）/ `EXTI->EMR &= ~line`（事件）/ `EXTI->RTSR &= ~line` 与
   `EXTI->FTSR &= ~line`（双边沿）/ `EXTI->PR = line`（**写 1 清挂起**；`rc_w1`）/
   `SYSCFG->EXTICR[pin >> 2]` 仅在「该线当前映射到本端口」时清 4 位（避免误清同号其它端口线）。
3. `tl_dry_prepare()` 先向三路预写灭电平，再逐线释放 EXTI，最后逐线切换到推挽输出。接管只涉及 PE12、PE11、PE10，不关闭共享的 NVIC 中断。TEST 键使用 PD8。
4. 从复位到 DryNode 接管之前，三脚曾由 `MX_GPIO_Init()` 配为上拉输入。复位瞬间是否闪亮还受外部灯板影响，需观察实际波形。

### 4.3 副作用与冲突后果（**预期行为**，非缺陷）

| 项 | 后果 | 处理 |
|---|---|---|
| SW1/SW2/SW3 | 已改作输出，读回值受本板输出电平影响 | 不能继续当干接点输入 |
| RLS | 轮询同组端子会误判 | 缅甸配方排除 RLS |
| TEST 键 | 独立于三路干接点 | 保留缅甸厂测，见 §13 |

### 4.4 历史调查（阶段一存档：为什么当时判「未查清」）

> 阶段一（本轮之前）曾按「查不清就不要猜」把输出层实现为**未接线占位**。下列调查路径保留，
> 供后续核对（引脚结论已由 §4.1 用户裁决取代）：

| 来源 | 结果 |
|---|---|
| `Core/Inc/main.h`、`Core/Src/gpio.c`（全部已配置引脚） | 无 `S1`/`S2`/`S3` 定义；DO 仅 `LED(PD9)` / `Lane_Light(PD14)` / `Flash_Light(PD15)` / `RS485_RE(PA8)` |
| `Device/IO/dev_io_ctrl.c` | 默认后端下的 `dev_io_lane_light`(PD14) / `dev_io_flash_light`(PD15) —— **用户已明确排除这一套** |
| `Device/IO/dev_key.c` + `Core/Inc/main.h` | `SW1/SW2/SW3` = **PE12/PE11/PE10**，`GPIO_MODE_IT_FALLING` + **内部上拉 = 输入**（本轮据此裁决复用为输出） |
| 协议文档 `2D缅甸费显协议.doc`（3 页全文） | **只定义 RS232 收发**，无任何输出端子/引脚/驱动方式描述 |
| 缅甸费显说明书（2024 版）接线座丝印图 | 只有 `RS232(RX/GND)` + `220V IN(L/N/⏚)`，**无 S1/S2/S3 端子** |
| 继电器控制板 `3015024` 丝印 DXF | `S1 / S2` 两个标号（无 S3），属 **AC220V 继电器板** |
| `2026-WS002 变更通知（2026-03-19）` | 「不带车道灯费显」「需要增加报警灯的外围控制命令」「RS232，9600」 |
| `2026-WS005 缅甸费显灯板` | 工作日志记载 2026-09-08 完成录入，**本机资料树中尚无该文件** |
| 桌面 `Netlist_主控板原理图_2026-09-24.tel` 的 `S1/S2/S3` | 器件为 `IRF7342`，属另一块「24V 网口版车道指示器控制板」，**不是 STD 费显主板 3833024**，不作依据 |
| STD 主板 `3833024` 丝印 DXF | 丝印存在 `S1/S2/S3`（器件注释 `Dz117-M33T6`），但不在 BOM 内、固件未配置 → 当时仅作线索 |

## 5. 帧头冲突纪律（RS232 槽 `0xFF` 家族）

RS232 槽（USART3）既有协议首字节：`0x0A`（四川 ETC）/ `0x5A`（安徽）/ `0x54`（贵州治超）/
`0x7B`（`{` 族：青海/山东/贵州/云南/四川 MTC/云南治超）/ **`0xFF`（四川治超 SC_OL）**。
本协议首字节 = **`0xFF`**，与**四川治超首字节重叠**（RLS 亦为 `0xFF`，但只绑 RS485，不同槽）。

四层判别如下。

| # | 事实 | 后果 |
|---|---|---|
| ① | SC_OL probe 见本协议帧：`byte[1] = 0xE0 = 224` 落在其长度合法域 `[7,255]`（仅 `0xFE` 排除） | SC_OL 返回 **WAIT**（不 FAKE、不写 `*total_len`） |
| ② | 链式契约（doc/05_协议模块多协议兼容优化/01_architecture.md §3.1）：**WAIT 继续试下一协议** | 本 probe 同轮被调用 → **READY(20) 认领** → `any_parsed` 终止本轮、WAIT 预算失效 |
| ③ | 本 probe 对 `byte[1] ≠ 0xE0` **立即 FAKE**；且 SC_OL 命令字集合 `{80~88,94,96,98,99,A0~A8,B6,B8,B9}` 与本模块 `{0x90,0x0A,0x0B}` **无交集** | **不会误吞 SC_OL 帧** |
| ④ | 反向：SC_OL 帧长恰为 `0xE0` 且**半帧到达**时（SC_OL WAIT，链式到本 probe） | 本 probe 对**非本模块命令**要求「**结束码正签名**」`byte[15..18] == 00 00 00 00`（文档「结束字符5..2」）才 SKIP；正签名不成立 → **FAKE（不消费任何字节）** → 治超帧不被截断。残余风险 = 治超帧 `[15..18]` 恰为 4 个 0x00（实测推演 §6.5 明确标为已知残余风险，概率 `(1/256)^4` 量级） |

**帧识别**：本协议不属于 `{` 帧族，不定义 `g_brace_proto_guard`。上述判据只区分协议帧。原接入时 `0x90`/`0x0B` 在全部槽位均无既有占用。
**后端独占**：缅甸配方编入 `DryNode.c`，排除 `DefaultTL.c`、`DryContact2.c` 和 RLS。协议层只调用
`dev_traffic_light_set()`，PE12/PE11/PE10 的接管、极性、互锁和 10ms 死区由 DryNode/TrafficLight 统一负责。
见[构建开关总表 §7.5](../构建开关总表.md#75-车道灯与黄闪)。

---

## 6. probe 判据（实现契约）

| # | 条件 | 返回 |
|---|---|---|
| ① | `avail == 0` | FAKE |
| ② | `byte[0] != 0xFF` | FAKE（首字节快拒） |
| ③ | `avail < 2` | WAIT |
| ④ | `byte[1] != 0xE0` | **FAKE**（机器地址不符；交外层按 1 字节重同步，**不消费整帧**） |
| ⑤ | `avail < 20` | WAIT（定长帧：帧长与命令无关，等齐再判） |
| ⑥ | `byte[2] ∉ {0x90,0x0A,0x0B}` **且** `byte[15..18] == 00 00 00 00` | **SKIP**（文档 0x10/0x40/0x80 等：结构合法、非本模块 → 整帧消费，避免 20 轮逐字节重同步噪声） |
| ⑦ | `byte[2] ∉ {…}` **且** 正签名不成立 | **FAKE**（见 §5 ④；防误吞同槽治超长帧） |
| ⑧ | `byte[3] > 0x01`（本模块命令但 DATA0 越界） | **SKIP**（SC_OL 命令集与 `0x90/0x0A/0x0B` 无交集 → 该分支无误吞风险） |
| ⑨ | 其余 | **READY**，`*total_len = 20` |

- **结束码不校验取值**：文档定义为 `00 00 00 00 00`，但同源 8051 把末字节当 XOR（算出但从不比对）；
  为免「上位机真填 XOR → 整帧全拒」，判别只用到 `byte[15..18]`（4 字节），**末字节 [19] 不参与**
  （`MM_TAIL_SIG_LEN = MM_TAIL_LEN - 1`）。
- `*total_len` 只在 SKIP / READY 分支写出（doc/05_协议模块多协议兼容优化/01_architecture.md §3.2 规则 3）。
- 队列深度为 3。每项由 12 B 帧头和 20 B 载荷组成，队列体共 96 B，另有 32 B 任务帧缓冲。两者与队列控制块均在 CCMRAM。

---

## 7. 模块设计与接入点

### 7.1 文件清单

| 文件 | 内容 |
|---|---|
| `Application/Inc/ProtocolParser_Myanmar/app_mm_proto.h` | 帧常量（定长 20B 契约注释）、命令/灯位枚举、解析结果、API、**干接点契约（PE12/PE11/PE10 高有效，2026-09-28 现场实测）** 说明 |
| `Application/Src/ProtocolParser_Myanmar/app_mm_proto.c` | **注册次序（as-built）**：DryNode 先在 hw initcall 接管干接点 → acquire RS232 槽 → `app_proto_register`（probe）→ `app_proto_bind_channel(CH_ID_RS232)` → 注册开机默认画面 → `mm_apply_init()` 复位箭头映射 → 建静态队列 → `app_proto_set_frame_queue` + 建处理任务（栈/TCB 静态落 CCMRAM） |
| `Application/Src/ProtocolParser_Myanmar/app_mm_proto_cmd.c` | 解析命令、交换箭头、调用 `dev_traffic_light_set()` |
| `Device/TrafficLight/TrafficLight.c` | 灯位互斥、加锁、关断计时和状态快照 |
| `Device/TrafficLight/DryNode.c`、`tl_dry_priv.h` | PE12/PE11/PE10、极性、按线释放 EXTI 和推挽输出 |
| `Application/Src/app_factory_test_mm.c` | **2026-09-28 起**：缅甸版出厂测试（TEST 键切换箭头落点；与标准版 `app_factory_test.c` **二选一编译**，见 §13）。不引用任何显示 API（无显示构建安全）；栈/TCB 静态落 CCMRAM（256 words，同标准版） |
| `Platform/Inc/pl_gpio.h` · `Platform/Src/pl_gpio.c` | **本轮增量**：`pl_gpio_config_output()`（推挽输出）+ `pl_gpio_release_exti()`（按线摘 EXTI） |
| `.eide/eide.yml` | `Debug` 的文件清单与选编，见 §9 |

### 7.2 接入清单（对照 doc/08_协议模块接入规则/04_接入检查清单.md）

- [x] probe 纯函数（只 `rb_peek`，无 `rb_read`/`rb_skip`/全局写）
- [x] `avail == 0` → FAKE；首字节快拒；`*total_len` 仅 READY/SKIP 写
- [x] 长度/地址上下界 + 正签名双重判别
- [x] 静态队列 + payload ≤ RB_SIZE_RS232（契约注释）
- [x] 任务栈 256 words、优先级 `osPriorityNormal`、栈/TCB 走 `pl_task_static.h`（CCMRAM）
- [x] **未绑** `CH_ID_RS232_1`（USART6 语音 TX 专用）、未绑 RS485/网口
- [x] **干接点真实驱动**（PE12/PE11/PE10 **高有效**推挽、**上电默认显示红叉 = 红灯 S1/PE12 点亮（2026-09-29 起，取代「上电全灭」）**、按线摘 EXTI；见 §4/§14）
- [x] EIDE 临时配方编入缅甸协议、缅甸厂测和 DryNode，默认配置已恢复。实板验证按 §11、§13.4 另行进行。

### 7.3 波特率（默认 9600 的落地方式）

协议要求 **9600 8N1**。工程用 **DIP1 拨码**全局选波特率（`Application/Src/app_uart_baud.c`：
`OFF = 9600 / ON = 115200`，同时作用于 RS485 + RS232）。因此：

- **本模块不改任何波特率逻辑**（最低侵入，避免与既有 DIP1 语义冲突）；
- **现场必须把 DIP1 置 OFF（9600）**，否则 RS232 全部协议（含本模块）在 115200 下收不到数据；
- 若后续要求「无论 DIP1 如何本模块都 9600」，需要新增端口级波特率覆写（当前 `pl_uart_set_baud`
  是整端口级，会把 RS485 一起改）——列入 §8 Q5。

---

## 8. 待确认问题清单（★ 需用户拍板）

| # | 问题 | 影响 / 现状 |
|---|---|---|
| **Q1** | ~~S1/S2/S3 对应哪个 MCU 引脚？驱动方式？有效电平？上电初始态？关灯是「断开」还是「脉冲」？~~ | ✅ **2026-09-24 用户裁决并落地，2026-09-28 现场实测修正极性、2026-09-29 用户需求改上电默认态**：**S1=PE12 / S2=PE11 / S3=PE10**，复用原 SW1/SW2/SW3 端子改为**输出**；**高电平有效（点亮 = 输出高 / 熄灭 = 输出低；实测 3.3V = 点亮，取代 2026-09-24 的「低有效」初判）、推挽、上电/复位默认显示红叉 = 红灯 S1/PE12 点亮（2026-09-29 取代「三路全灭」）、关灯=断开**。实现与安全论证见 §4；副作用（RLS 干接点误判）见 §4.3；上电默认红叉与开机默认画面见 §14 |
| **Q2** | 现场上位机是否发送**完整 20 字节帧**（`FF E0 90 01 3A×11 00×5`）？还是只发 2 字节裸命令（`90 01`）？ | 文档与例 1/例 2 均为 20 字节定长帧，本实现按此。若上位机只发 2 字节，probe 判据需整体改写（并会与 `0x0A` 的四川 ETC 首字节冲突重新出现） |
| **Q3** | `0x0B`（右下箭头）在协议文档中**不存在**（文档只到 `0x0A`）；`0x0A` 文档标题写「红色车道灯」、注文写「绿色车道灯」。**请提供 0x0B 的出处** | 本实现按用户口径实现 `0x0B`（`doc_extract.txt` 已确认原文无 `0x0B`）。若 `0x0B` 是笔误，删一条命令即可 |
| **Q4** | 结束码 5 字节现场实际取值？（文档 `00 00 00 00 00`，同源 8051 末字节为 XOR 但从不比对） | 本实现**不校验**结束码取值（只把 `[15..18]` 当正签名用于 SKIP 分支）。若现场确认恒为 `00×5`，可收紧为全 5 字节校验 |
| **Q5** | 「默认 9600」是否需要**脱离 DIP1** 强约束（即 DIP1 置 ON 时本模块仍 9600）？ | 当前 = 不改波特率逻辑，靠 **DIP1 置 OFF** 落地（§7.3）。若需强约束，需新增端口级波特率覆写机制（影响 RS485 或需拆分端口配置） |
| **Q6** | 缅甸配方保留哪些协议？ | 保留 IAP，业务协议只选缅甸。旧目标曾继承其他协议，当前 GUI 配方见 §9。 |
| **Q7** | 是否需要**报警灯控制**（`0x80` bit2 黄闪）与**亮度**（`0x40`）？ | 本次按用户需求**只做三个车道灯**；文档的 `0x80`/`0x40`/`0x10` 目前整帧 SKIP（不动作）。2026-WS002 变更通知明确要求「增加报警灯的外围控制命令」→ 很可能是后续需求 |
| **Q8** | **EIDE 显示模组口径**：`targets.Myanmar` 是否要编显示驱动？ | ✅ **2026-09-24 用户裁决（第三阶段）：不带显示驱动** —— 〔当时〕`targets.Myanmar.excludeList` 排除 `Device/Display/` 下**全部** `dev_display_*.c`（含当时编入的 `dev_display_1_969.c` 与全部备用模组 p20/1_263/1_260/22_1703/22_1665/1_577）；基类 `dev_display.c` **保留**（注册表 / 守卫 / 通用像素 API 宿主）。**代价与防护**：无显示时全部渲染路径必须能安全跳过 —— 本阶段补齐运行时 NULL 守卫，见 **§10**。实测（等价口径 `CONFIG=EIDEMyanmarNoDisp`）：`.ccmram **16084B**`（余 49452B）、链接通过、`Device/Display/` 下只编 `dev_display.c`（`nm` 无任何模组驱动符号）。**〔2026-10-13：该 target 已删除，同义口径 = 点选时不取消排除任何显示驱动，见 `doc/构建开关总表.md` §7.2 第 5 条〕** |
| **Q9** | **EIDE `defineList` 仍沿用 Debug 的 `PROTO_CHONGQING`**（⇒ 该目标默认网络配置走 CQ 口径 IP 192.168.1.5 / TCP 9528 / udp_port 20103），但**目标内不编 CQ 协议**（CQ 目录在排除表内）。缅甸是否需要自己的网络默认口径？ | ✅ **2026-09-24 用户裁决（第三阶段）：去掉 `PROTO_CHONGQING`** —— 〔当时〕`targets.Myanmar.cppPreprocessAttrs.defineList` 为 `USE_HAL_DRIVER` / `STM32F407xx`（= Debug 去掉该宏），网络默认回落 **dev 口径**（192.168.114.200 / 网关 .1 / TCP 9528 / CQ 业务口固定 20103）；缅甸不用网络，此改动只影响默认 IP 文本与端口绑定对象。**〔2026-10-13：该 target 已删除；Base/Debug 基线本身就不定义 `PROTO_CHONGQING`，点选缅甸固件时保持基线 defineList 即同义〕** |

---

## 9. EIDE 选编与内存

按本文开头的清单在 `Debug` 下选编，执行 Reload Project 和 Rebuild。核对实际源文件列表，特别是 `DryNode.c`。公共接口可在无后端配置中链接，链接成功本身无法证明三个灯位均有驱动。

2026-12-30，Project_STD 的缅甸无显示配方编译 199 个 C 文件。链接占用 SRAM 112,104 B、CCMRAM 10,544 B、Flash 235,232 B。该结果只反映当次选编，实板测试另见 §11。

下列 §9.1 至 §9.3 保留旧目标的历史记录。旧路径、命令和尺寸不适用于当前构建。

### 9.1 目标结构（`.eide/eide.yml`）（历史）

| 项 | 内容 |
|---|---|
| `files` | 虚拟文件夹 `Application > protocol > ProtocolParser_Myanmar`，收录 `app_mm_proto.c` / `app_mm_proto_cmd.c`（**EIDE 的文件树只收 `.c`**；`.h` 走 incList）。**本阶段一字未动**。另：`Application` 虚拟文件夹收录 `app_factory_test.c` **与** `app_factory_test_mm.c`（2026-09-28 新增，二选一由排除表决定，见下一行） |
| **出厂测试二选一（2026-09-28 新增）** | 〔当时〕`targets.Debug` 与 `targets.Myanmar` 的 `excludeList` 均含 `<virtual_root>/Application/app_factory_test.c` ⇒ 两目标**恰好编入缅甸版** `app_factory_test_mm.c`（标准版被排除）。**现状（2026-10-13）**：Base/Debug 基线反过来 = 编标准版、排缅甸版；要缅甸版在 GUI 把两处勾选互换（`doc/构建开关总表.md` §7.2 第 5 条）；互斥机制不变（见 §13.3） |
| `targets.Debug` | 〔**历史口径（2026-09-28 用户裁决当时）；已于 2026-10-13 作废**〕**编入缅甸模块**（不在其 `excludeList` 内）、**排除 `ldi` + 四川 ETC/MTC/治超**；显示模组为 `dev_display_1_969.c`。**编入 = IAP(2) + 缅甸(2) + `dev_display_1_969.c`（193 源文件**，实测 = EIDE 自己写的 `build/Debug/builder.params` `sourceList` 193 条，见 §9.2）。**更早历史口径（阶段三基线，2026-09-24 修复轮一度恢复）= 排缅甸、编 IAP + LDI + 四川三（206 源文件）**。**现状 = Base/Debug 基线（190 个 .c，排缅甸/排 LDI/排四川三、编标准厂测）**，见顶部「现状」条 |
| `targets.Myanmar` | 〔**该 target 已于 2026-10-13 整块删除**；下表为删除前的阶段三口径，仅作历史〕以 Debug 为模板：① 不排除缅甸模块；② `incList` 增 `Application/Inc/ProtocolParser_Myanmar`；③ **不带显示驱动**——`excludeList` 排除 `Device/Display/` 下全部 `dev_display_*.c`（新增一行 `dev_display_1_969.c`，其余 6 个阶段二已在表内）；④ **`defineList` 去掉 `PROTO_CHONGQING`**（同义口径现由点选表达：`doc/构建开关总表.md` §7.2 第 5 条） |
| 排除表 | 〔历史〕`targets.Myanmar.excludeList` = **阶段三基线 Debug 排除集**（历史口径）− {缅甸} + {`dev_display_1_969.c`}（**`targets.Myanmar` 自身未随 2026-09-28 的 Debug 口径变化**）；**协议排除项一条未加**（Q6 裁决：保留 LDI / 四川 ETC/MTC/治超） |
| defineList | `USE_HAL_DRIVER` / `STM32F407xx`（**无 `STD_ALL_PROTO`、无 `PROTO_CHONGQING`**）：编入的 `{` 帧族只剩四川 MTC 一个 ⇒ `g_brace_proto_guard` 不冲突 |
| toolchain / uploader | GCC / **JLink**（`tool/flash_all.sh`）。注：Debug 的 uploader 是 `Custom`，缅甸目标是 JLink —— 属阶段二既有差异，本阶段按「不回退既有内容」保持现状（`check_eide_targets.py` 已把它钉成基线快照） |

⚠ **改完 `.eide/eide.yml` 必须在 EIDE 里执行 `EIDE: Reload Project`**（EIDE 会用内存模型回写 yml，
外部编辑会被冲掉；见 doc/PROJECT_MANUAL.md「EIDE 持有 eide.yml 纪律」），重载前不要做任何会触发保存的 GUI 操作。
**2026-09-24 修复轮即为该纪律的又一次实例**（§9.1.1）。

> **2026-09-28 复现观测（极性轮，未修改 yml）**：缅甸极性现场翻转轮的收尾复跑发现
> `check_eide_targets.py` 报 **30/35**（当时脚本 35 条断言；5 条失败全指向 `targets.Debug.excludeList`；
> **2026-09-28 出厂测试轮把脚本扩到 45 条断言后，同口径为 40/45**）：
> 其内容 = **EIDE 回写后的口径**（与 2026-09-24 修复轮记录的改动前状态相同）——
> **缺「缅甸」排除**、且**含** `ldi` + 四川 ETC/MTC/治超的排除（即 Debug 编入缅甸、
> 不编 LDI/四川三协议，与阶段三基线「Debug 编 LDI+四川三、排缅甸」相反）。同期证据：`build/Debug/builder.params`（EIDE 自己写）
> 的 `sourceList` **含缅甸两文件、`/LDI/` 计数 0、无四川三协议**、`defines` 含 `PROTO_CHONGQING`
> —— 与「Debug 编缅甸」一致；且 **EIDE 在本轮会话期间（10:02~10:03）仍在活动并回写**
> `build/Debug/Project_STD.objlist` / `builder.params` / **`.eide/eide.yml`（mtime 10:03:05）**，
> 说明该回写是**持续行为**、非一次性事故。现场快照与脚本输出归档
> `.analysis/myanmar/polarity_flip_20260928/eide_yml_state_20260928.txt`。**本轮按用户指令
> 未动 `.eide/eide.yml`**。
>
> **2026-09-28 用户裁决：暂保持现行口径（Debug 编入缅甸、排除 LDI + 四川 ETC/MTC/治超），
> 不恢复阶段三排除表**——Debug 正好编入缅甸，便于当前现场调试（LDI/四川以后再说）。
> **该口径下 `check_eide_targets.py` 预期 40/45（5 条失败 = 口径差异，非回归；2026-09-28 出厂测试轮扩断言前为 30/35）**；
> （本节上表 `targets.Debug` 行已按本裁决改写为**当时**实态；「阶段三基线」一律作历史口径标注。）
> **如需恢复阶段三基线**（非现行口径，可选路径）：在 **EIDE GUI 的目标设置里**把「缅甸」加回 Debug 排除表、
> 并去掉 `ldi` 与四川三协议的排除（纯文件编辑会被再次回写），随后 `EIDE: Reload Project`，
> 再以 `check_eide_targets.py`（期望 **35/35**）复核。
>
> **〔2026-10-13 更新：以上「暂保持现行口径」整段作废（历史）〕** —— 用户已按新用法对 EIDE 目标重组：
> 新增 `Base` 基线、`Debug` 清成同一基线、**`Myanmar` target 删除**；协议/显示驱动不再靠「维持某个
> 排除表口径」，而是随时按需点选。上文的「恢复阶段三基线 / 35/35 复核」等操作（含已移除的
> `check_eide_targets.py`）不再执行。

### 9.1.1 2026-09-24 修复轮：EIDE 回写改坏 `targets.Debug` 排除表（当轮已修复；后于 2026-09-28 再次被回写，用户裁决**暂保持**，见 §9.1）

**症状**：EIDE 构建 Debug 目标失败 —— `Application/Src/ProtocolParser_Myanmar/app_mm_proto_cmd.c:40:10:
fatal error: app_mm_proto.h: No such file or directory`（两个缅甸文件都失败），且 EIDE 的编译命令
**不带 `-IApplication/Inc/ProtocolParser_Myanmar`**、却带 `-DPROTO_CHONGQING`（= Debug 口径在编缅甸）。

**根因（取证链，全部落盘可复核）**：

1. EIDE 实际编译清单 `build/Debug/builder.params`（17:37 版，现备份为
   `.analysis/myanmar/eide_writeback_20260924/builder.params.debug_before_fix`）：
   `sourceList` **193 条（含缅甸）**、`incDirs` **33 条（无缅甸）**、`defines` 含 `PROTO_CHONGQING`。
2. 阶段三基线 `build/Debug/Project_STD.objlist`（17:31，206 条）**含 LDI + 四川三协议对象、不含缅甸**
   ⇒ 17:31 时 Debug 的排除表是阶段三口径（编 LDI/四川三、排缅甸）。
3. `check_eide_targets.py` 当轮复跑 5 条断言失败，恰好覆盖：Debug 丢「缅甸」排除、Debug 误加
   `ProtocolParser_ldi` + 四川 ETC/MTC/治超 排除（阶段三基线里这 4 条**不在** Debug 排除表内）。
4. `.eide/eide.yml` 的 mtime（17:35/17:40）落在上述两次证据之间，且 EIDE 日志
   （`~/.config/Cursor/logs/<session>/…/8-eide-log.log`）显示同期多次 `Updating Compiler Database`
   与 `--only-dump-compilerdb` 调用以 `code=134`（SIGABRT；.NET 10 跑 .NET 6 工具的兼容问题）失败。
   ⇒ **EIDE 用内存模型回写 yml**，覆盖了外部编辑（丢失范围：① Debug 的「缅甸」排除条目；
   ② Debug 对 `ldi` / 四川 ETC/MTC/治超 的「不排除」状态）。
5. 修复过程中另观测到 EIDE 在 17:40:27/17:40:48 两次回写（编辑被部分覆盖）——最终改用
   「一次性原子写入 + 回读校验 + 4s 稳定性复验」落盘，此后 EIDE 17:42 重新生成清单即为修复版。

**修复（`.eide/eide.yml` 共 3 处，纯增量/恢复）**：

- `targets.Debug.excludeList`：**+** `<virtual_root>/Application/protocol/ProtocolParser_Myanmar`；
  **−** `<virtual_root>/Application/protocol/ldi` 与三条 `ProtocolParser_SiChuang_{ETC,MTC,Overload}`
  （后 4 条为恢复阶段三基线，即「Debug 编入 LDI + 四川三」）。
- `targets.Debug.incList` + `targets.Release.incList`：**+** `Application/Inc/ProtocolParser_Myanmar`
  （**兜底**：即使将来有人误把缅甸编进某目标，也不会因缺 `-I` 而炸；仅头文件搜索路径、零副作用；**`targets.Release` 已于 2026-10-13 按用户裁决删除，本行保留为历史记录**）。
- 未动 `files` 树、未动 `targets.Myanmar`、未动其它 target。

**验证（2026-09-24）**：

- 修复后 EIDE 重新生成 `builder.params`：`sourceList` **206 条（无缅甸、含 LDI+四川三）**、
  `incDirs` **34 条（含缅甸）**；`check_eide_targets.py`（已按新口径更新两条 incList 断言）
  **35/35 全绿**（含与 params 逐条对拍）；`check_eide_command.sh` 20/20。
- 当时 EIDE 重建 206 个文件，链接成功。复核确认旧报错由缺少缅甸模块的头文件搜索路径导致。

### 9.2 编译集（实证，非推测；**以下均为 `targets.Myanmar` / 旧 Debug 存在期间的口径，2026-10-13 起为历史**）

宿主推演（**该脚本已随 `.analysis/` 于 2026-10-13 移除**；历史结果：**阶段三基线口径 35/35**；阶段二 19/19、阶段三 34/34、
2026-09-24 修复轮改两条 incList 断言后 35/35；**2026-09-28 出厂测试轮新增 11 条断言（两文件入 `files` /
每目标恰好编入一个 / 是缅甸版 / 排除标准版 / 地面真相差异只允许「空 / 整对」）后共 45 条——当时 Debug
口径下预期 40/45（5 条失败 = 口径差异，非回归）**；用例只增不减）按 EIDE 的
排除语义推导编入/排除清单，并与 EIDE 上次构建留下的 `build/Debug/builder.params`（**IDE 自己写的
源文件清单**，**当时 193 条**）**逐条对拍一致**：

- **Debug 编入（〔当时〕口径，推导 = 实测，193 源文件）**〔**2026-09-28~2026-10-13 期间口径，现已作废**：
  现行 Base/Debug = 基线（190 个 .c，编 IAP(2) + 标准厂测 + `dev_display.c`，排缅甸/LDI/四川三及各协议）〕：
  平台 + Kernel + Core + HAL + LwIP/FreeRTOS/RTT +
  cJSON + **IAP(2) + 缅甸(2)** + `dev_display_1_969.c`；
  **排除**：山东 / 青海 / 贵州常规 / 贵州治超 / 云南常规 / 云南治超 / 重庆 / 安徽 / AH / RLS
  **+ LDI(5) + 四川 ETC(3)/MTC(4)/治超(3)** + 全部非 1_969 显示驱动。
  （**历史口径 = 阶段三基线**：编入 IAP + LDI + 四川三、排除缅甸 = 206 源文件。）
- **Myanmar 编入（目标自身口径未变）**〔**该 target 已于 2026-10-13 删除**；下集即点选缅甸固件时的编入集〕 = 阶段三基线编入集 + 缅甸两文件 **− 显示驱动
  `dev_display_1_969.c`**（**207** 源文件）⇒ 四川治超 / 四川 ETC / 四川 MTC / LDI / IAP **全部保留**
  （Q6 裁决；**现状点选配方可另行裁剪**，见 `doc/构建开关总表.md` §7.2 第 5 条）；**`Device/Display/` 下只编基类 `dev_display.c`**（守卫与注册表宿主，必须保留）。
- **编译期口径**：无 `PROTO_CHONGQING`（网络默认回落 dev 口径）、无 `STD_ALL_PROTO`。

### 9.3 CCMRAM 预算与等价口径实测（**链接通过**）

EIDE 子集的固定 CCM 消费者 = **13644B**（静态任务栈 + TCB + 内核 idle/timer 缓冲 + `dev_display.c`
自身的 scan 静态存储 + 对齐；由两次实测互证）+ 缅甸模块自身 **2440B**：

| 口径 | CCM 用量 | 结论 |
|---|---|---|
| 〔当时〕**缅甸目标 = 无显示驱动，Q8 裁决** | 13644 + 2440 = **16084B** | 链接通过，**余 49452B**（实测 `.ccmram 16084`） |
| 历史（阶段二继承 1_969，192×96） | 13644 + 2440 + 38208 = 54292B | 链接通过，余 11244B |
| 参考（22_1665 8×4，128×64） | 13644 + 2440 + 46080 = 62164B | 链接通过，余 3372B |

- 下列为旧构建的分段数据。当前构建方法和占用见本节开头。
  （**阶段三首次实测**：`.text 138720 / .rodata 197056 / .data 1584 / .ccmram 16084 / .bss 116060 /
  ._user_heap_stack 2564` ⇒ **SRAM 合计 120208B（余 10864B）**、**CCM 余 49452B**；207 个源文件、
  零新增告警（仍 3 条既有 HAL）。`Device/Display/` 下只有 `dev_display.o`，`nm` 无任何模组驱动符号）。
  **2026-09-28 厂测轮复测（出厂测试改缅甸版）**：
  `.text **137328** / .rodata **196968** / .data 1584 / .ccmram **16084** / .bss **115796** /
  ._user_heap_stack 2564` ⇒ **SRAM 合计 119944B（余 11128B）**、**CCM 余 49452B**；207 个源文件、
  链接通过、零新增告警（相对标准版出厂测试口径 text −1392 / rodata −88 / bss −264，`ccmram`/`data` 不变）。
  **2026-09-29 复测（上电默认红叉 + 开机默认画面红叉轮）**：
  `.text **137632** / .rodata **197000** / .data 1584 / .ccmram **16084** / .bss **115796** /
  ._user_heap_stack 2564` ⇒ **SRAM 合计 119944B（余 11128B）**、**CCM 余 49452B**；相对厂测轮
  text **+304** / rodata **+32**（红叉回调编译进对象；无显示 ⇒ 运行时不注册、`[disp]` 告警无新增）。
  **2026-09-29 第二轮（RTT 底层恢复，历史数据）**
  `.text **131928** / .rodata **191968** / .data 1584 / .ccmram **16084** / .bss **115704** /
  ._user_heap_stack 2560` ⇒ **SRAM 合计 119848B（余 11224B）**、**CCM 余 49452B**；相对上条
  text **−5704** / rodata **−5032**（= 同日瘦身轮删除全部自研诊断打印 + 注释精简的净效果，其中
  **RTT 底层恢复已回加 text +448 / rodata +40**）；同口径「RTT 移除态」（瘦身轮第一轮）为
  `.text 131480 / .rodata 191928`。
- ⚠ **注意区分**：Makefile 的 `PROTO=ALL` / `PROTO=CQ` 口径编 22_1665(8×4) 仍是**预存**的链接期
  CCMRAM 溢出（**17700B / 15444B**，2026-10-08 实测；`doc/06_SRAM内部分数据迁移/04_current_memory_occupancy.md` §8.4.2）——那是「全协议 + 全部任务栈」口径；
  **无显示口径（原 `targets.Myanmar`；现按不编任何显示驱动点选）不存在该问题**（余量 49KB）。

---

## 10. 无显示驱动构建的边界防护（阶段三核心）

无显示口径（〔历史〕原 `targets.Myanmar`；**该 target 已于 2026-10-13 删除，现 = 点选时不编任何显示驱动**）
不编任何显示模组驱动 ⇒ **`dev_display_get()` 恒返回 `nullptr`**。此时「解引用显示
实例」的每一处运行路径都必须能**安全跳过 / 降级**，否则上电即 HardFault（`dev_display_start` 是
`sw_initcall`，启动链上必然执行）或定时任务空指针（光敏 1s 周期）。

### 10.1 设计原则

- **不新增编译期开关**：一律运行时判空（避免又一套 `#ifdef` 口径与 `-D` 地狱，也避免错误开关组合）。
- **守卫助手**：`Device/Inc/dev_display.h` 的 `bool dev_display_guard(const char *what)`（实现见
  `Device/Display/dev_display.c`）——有显示时**只多一次判空**（返回 true，调用方路径逐条不变）；
  无显示时返回 false（调用方安全跳过/降级）。〔2026-09-29 瘦身轮：原「无显示时限速打印
  `[disp] no display driver linked -> skip <what>`」的告警已删除；`what` 形参保留供调试器观察。〕
- 分层：**Application 不碰 HAL**（原「告警直用 SEGGER RTT」的通道已随瘦身轮移除）。

### 10.2 覆盖路径清单（`dev_display_get()` / 显示 API 使用点）

| # | 路径（改动后文件:行） | 无显示时的行为 | 守卫形态 |
|---|---|---|---|
| 1 | `Device/Display/dev_display.c` `dev_display_start` | **不创建 `scan_task`、不启动 TIM3/TIM4** | `dev_display_guard("scan_task")` |
| 2 | `Device/Display/dev_display.c` `_on_tim4_period`（PWM ISR） | 判空直接返回（TIM4 未启动，本不会触发） | `if (dev == nullptr) return;` |
| 3 | `Device/Display/dev_display.c` `set_pixel` / `set_brightness` / `fill` / `draw_bitmap` | 写操作安全丢弃（纵深防御，覆盖未逐点审计的调用方） | `if (!dev) return;` |
| 4 | `Application/Src/app_boot.c` `app_splash_display` | 跳过开机画面（含 5s 延时） | `dev_display_guard("splash")` |
| 5 | `Application/Src/app_default_display.c` `_render_welcome` | 跳过默认欢迎画面 | `dev_display_guard("default-display")` |
| 6 | `Device/IO/dev_light_sensor.c` `dev_light_sensor_auto_adjust` | 跳过调光（采样继续但不写 `light_level`） | `if (dev == nullptr \|\| dev->display == nullptr) return;` |
| 7 | `Application/Src/app_factory_test.c` `factory_monitor_task` | **整体降级为待机**（出厂检测全部步骤均为屏上判读，无对象可测；TEST 键 EXTI 保留但不产生动作） | `if (dsp == nullptr) { warn; for(;;) osDelay(1000); }` |
| 8 | `Application/Src/app_factory_test.c` `_aging_fill_screen` | 直接返回（纵深防御，task 已整体降级） | `if (!dsp) return;` |
| 9 | `Application/Src/app_test.c` `app_test_pixel_scan` / `app_test_render_text` | 直接返回（`app_test_run()` 本就注释未启用） | `if (!dsp) return;` |
| 10 | `Application/Src/LDI/app_ldi_device.c` `display_show`（E6 显示） | **按协议回 `LDI_DEV_FAIL`** ⇒ 应答 `status=0x01`（不静默假装成功） | `dev_display_guard("ldi.e6")` |
| 11 | `Application/Src/LDI/app_vms_ctrl.c` `vms_display_ctrl`（E9 VMS） | 安全跳过（`vms_ctrl` 返回 void，无应答字段） | `dev_display_guard("ldi.vms")` |
| 12 | `Application/Src/RLS/app_rls_cmd.c` `cmd_display` / `cmd_display_save` | 安全跳过（旧代码在复合字面量里直接 `dev_display_get()->screen_rows`，**是真实空指针缺陷**） | `if (!d) return;` |
| 13 | `Application/Src/AH_MQTT/ah_mqtt.c` `ReportTask` | `run_sta` 报 `'0'`（与「屏未开」同义） | 三元判空 |
| 14 | `Application/Src/AH_MQTT/ah_mqtt_cmd.c` `cmd_display` | 只跳过渲染，NotifyID 更新与应答照常 | `if (dsp != nullptr) { … }` |
| 15 | `Application/Src/ProtocolParser_Myanmar/app_mm_proto.c` `mm_proto_init` / `_mm_default_display_init` / `_mm_default_red_cross` | **不注册**开机默认画面（红叉）⇒ 回落到系统默认欢迎画面路径（该路径本身已有守卫，见 #5）；红叉回调内再判空一次 | `if (dev_display_get() != nullptr) app_default_display_register(…)` + 回调内 `if (d == nullptr) return;` |

**已具备防护、本阶段无需改动**（审计确认）：`app_render()` 入口 / `app_render_save` / `app_render_restore` /
`app_render_draw_glyph_clipped` 全部判空 `s_render_display`；`app_scroll.c` 四处（`app_scroll_start`
返回 false ⇒ 滚动引擎（含 `scroll_task`）根本不会被创建；`_render_slot` / `_scroll_tick` /
`_scroll_stop_clear_nolock` 判空）；`dev_display_commit_frame` / `commit_frame_rect` 判空；
`app_boot.c` 横幅 `if (d != nullptr) … else`（无显示打 NULL 行）；四川 ETC/MTC/治超的 12 处 `if (!d) return;`；
`app_ldi_device.c` 的 `display_clear` 路径（经 `app_render`，已判空）。

### 10.3 判据与复跑

> **下表的「工具」列脚本（`check_display_guards.py` / `check_guard_disasm.py` 等）已随 `.analysis/` 移除**，
> 结果列 = 当时的判据记录（历史）；现行等价复核 = §10.1 的判空清单逐条对照源码 + `objdump` / `nm` 抽查。

| 判据 | 工具 | 结果 |
|---|---|---|
| 守卫硬断言 **16 条**（2026-09-29 起，+2 = 缅甸红叉注册/回调判空）+ 全仓 `dev_display_get()` 调用点分类（**2026-09-29 瘦身后 = 95 处**） | `.analysis/myanmar/check_display_guards.py` | **16/16 通过；95/95 调用点已判空/三元（0 处待确认）** |
| 「有显示时零行为变化」机器级对照（寄存器名归一化的操作序列，原操作零丢失） | `.analysis/myanmar/check_guard_disasm.py` | **当前函数 92 个（改动 27 个）原操作丢失 0**；若干「仅新增守卫指令」+ 已复核的代码生成差异（三元折叠 / `cbz`→`cmp+beq` / 寄存器重排 / 编址方式），逐条列在脚本输出里（函数总数随 A/B 基线集合与瘦身后代码变化；判据恒为**原操作零丢失**） |
| 无显示目标的可执行证据 | `objdump` / `nm` / `strings`（见 §9.3 等价口径 ELF） | ① `dev_display_start` 首条即 `bl <dev_display_guard>` + `cbnz`，为假时 `add sp/pop` 直接返回（**未走到 `osThreadNew`**）；② `pl_tim_start_it` 的调用者**只有 `scan_task`**（×2）且 `MX_TIM3/4_Init` 只 `HAL_TIM_Base_Init`（不 Start）⇒ 无显示时 TIM3/TIM4 永不启动；③ `app_splash_display` / `_render_welcome` 首条即守卫 + `cbnz`；④ `factory_monitor_task` 为 `cmp r0,#0` + `beq.w` 跳降级分支；⑤ ELF 内含 `[disp] no display driver linked -> skip %s` 与 `[diag] display dev_display_get()=NULL` 两条字符串 |

### 10.4 无法安全降级的路径（明确列出，不静默）

| 路径 | 状态 | 说明 / 方案 |
|---|---|---|
| 出厂检测的**全部步骤** | **降级为待机**（非崩溃） | 固件信息 / 七色满屏 / 通信灯文案 / 老化循环 / 斜扫都必须在屏上判读；无显示时 TEST 键**不产生任何动作**。若将来要求「无显示构建下 TEST 键也有用」，需为这些步骤单独定义**无屏判据**（如仅跑 IO 灯 + RTT 打点）——当前不做，避免在量产件里塞无用代码 |
| LDI E6 显示命令 | **回失败**（`status=0x01`） | 上位机会看到「执行失败」——这是**诚实**的语义（设备确实无屏），优于静默返回成功 |
| LDI E9 VMS | **静默跳过** | `vms_ctrl` 返回 void、协议无该路应答字段；只能跳过。已在 §10.2 #11 记录 |
| 光敏自动调光 | 任务保留、动作跳过 | 保留任务可让 `g_light_sensor_task_handle` 始终有效（出厂检测里的 suspend/resume 无需再判空）；无显示时它每秒采样一次 ADC、不产生副作用（可接受） |

### 10.5 有显示时的零行为变化（论证 + 证据）

- **论证**：所有守卫形态都只在「无显示」时生效——`dev_display_guard()` 在 `s_active_display != nullptr`
  时**立即返回 true**，`if (!dev) return;` / `if (dsp == nullptr)` 在有显示时不成立；守卫之后的所有语句
  与改动前**逐字相同**（源码 diff 为纯增量）。
- **证据**：① 标准口径 `PROTO=ALL` `DISP=1_263` 与 `PROTO=CQ` 全量重编**链接通过、零新增告警**，
  段尺寸增量仅来自守卫代码本身（text +224 / rodata +96 / bss +8，见
  `doc/06_SRAM内部分数据迁移/04_current_memory_occupancy.md` 变更记录）；
  ② `check_guard_disasm.py` 逐函数机器码对照（100 个函数、19 个改动、原操作零丢失）；
  ③ 守卫分支只在 `dev_display_get()==nullptr` 时进入（有显示时仅一次判空；原 `[disp]` 输出已随
  2026-09-29 瘦身轮删除）。

---

## 11. 现场联调建议帧与预期现象

DIP1 置 OFF，RS232 设为 9600 8N1，复位后使用默认箭头映射。以下为完整的 20 字节帧，按顺序发送。协议无应答，以灯板和引脚波形为准。

| 操作 | 帧（hex） | 预期稳定状态 |
|---|---|---|
| 开红灯 | `FF E0 90 01 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 00 00 00 00 00` | 保持红灯亮 |
| 关红灯 | `FF E0 90 00 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 00 00 00 00 00` | 全灭 |
| 开左箭 | `FF E0 0A 01 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 00 00 00 00 00` | 仅 PE11 对应灯亮 |
| 开右箭 | `FF E0 0B 01 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 00 00 00 00 00` | 左箭先灭，随后仅 PE10 对应灯亮 |
| 关左箭 | `FF E0 0A 00 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 3A 00 00 00 00 00` | 右箭继续亮 |
| 非灯控命令 | `FF E0 10 3A 3A 3A 3A 31 30 3A 3A 3A 3A 32 35 00 00 00 00 00` | 整帧跳过，右箭继续亮 |

切换灯位时同时观测三路输出，核对全灭间隔至少 10 ms。软件状态表示输出命令，继电器实际动作时间需测量触点。


## 13. TEST 键切换 0x0A / 0x0B 箭头落点（出厂测试，2026-09-28 新增）

### 13.1 需求与默认态

> **用户需求要点（2026-09-28）**：在使用缅甸协议解析的构建里，**TEST 按键（PD8）每按一次**，
> 切换 `0x0A` / `0x0B` 两条命令的**目标灯（干接点落点）**，切换可来回：
> · **默认态**：`0x0A` → 左下绿箭 = **PE11**（`MM_LAMP_LEFT`）；`0x0B` → 右下绿箭 = **PE10**（`MM_LAMP_RIGHT`）；
> · **按下一次**：`0x0A` → 右下 = PE10；`0x0B` → 左下 = PE11；再按一次切回默认；
> · **红灯 `0x90` / PE12 不受影响**（只交换 0x0A 与 0x0B 的落点）；
> · **切换状态不做掉电保存**（每次开机回默认态）。

| 状态 | `0x0A`（DATA0=1 开） | `0x0B`（DATA0=1 开） | `0x90` |
|---|---|---|---|
| **默认态**（上电初值） | 左下箭头 **S2/PE11** | 右下箭头 **S3/PE10** | 红灯 S1/PE12（不受影响） |
| **交换态**（TEST 按下一次） | 右下箭头 **S3/PE10** | 左下箭头 **S2/PE11** | 红灯 S1/PE12（不受影响） |

### 13.2 实现：单一生效点 + 不变量

**公开 API**（`Application/Inc/ProtocolParser_Myanmar/app_mm_proto.h`，实现在 `app_mm_proto_cmd.c`）：

| API | 语义 |
|---|---|
| `bool mm_arrow_map_toggle(void)` | 翻转开关并返回新状态，true 表示交换态 |
| `bool mm_arrow_map_is_swapped(void)` | 查询当前是否交换态 |

**生效单点** = `mm_execute_cmd()` 里的 `_mm_effective_lamp()`（命令 → 灯位的**最后一步**，
只有 `MM_LAMP_LEFT ⇄ MM_LAMP_RIGHT` 两支参与，红灯原样返回）。各层受影响情况：

| 层 | 位置 | 是否受开关影响 |
|---|---|---|
| probe 判据 / 抗误吞正签名 | `app_mm_proto.c` `mm_probe_frame()` | **否**（只判字节，与灯位无关） |
| 帧解析（纯函数） | `mm_parse_frame()` | **否**（只依赖 raw 字节；宿主脚本断言源码内无开关引用） |
| 队列 / 帧处理任务 | `mm_proto_handle_task()` | **否** |
| **命令 → 灯位** | `mm_execute_cmd()` → `_mm_effective_lamp()` | **唯一生效点** |
| 灯位到引脚、电平 | `DryNode.c` 和 `tl_dry_priv.h` | 否，交换只发生在协议层 |

**开机复位（不持久化）**：`mm_apply_init()` 第一句 `s_mm_arrow_swapped = false;`
（该函数在 `mm_proto_init()` 内、建任务前调用）——**无任何 W25Qxx / Sector1 读写**。

### 13.3 消费者 = 缅甸版出厂测试文件（与标准版**二选一编译**）

新增 `Application/Src/app_factory_test_mm.c`，与标准版 `Application/Src/app_factory_test.c`
**提供同一套对外符号** ⇒ 两文件同时编入必然链接报 `multiple definition`（**天然互斥守卫**，
无需额外宏）：

| 对外符号 | 标准版 | 缅甸版（本文件） |
|---|---|---|
| `app_factory_mode_interrupt()` | 置中止标志，monitor 回 IDLE | **空实现**（无检测序列可中止；业务数据与切换开关互不干扰） |
| `app_factory_test_active()` | 进入检测序列后 true（CQ 心跳暂停计数） | **恒 false**（不占用显示资源，心跳照常） |
| `g_factory_test` | 监控任务句柄 | 同（同一套符号） |
| `sw_app_initcall` 的自注册函数 | `_factory_test_init`（256 words，静态 CCMRAM） | 同名静态函数（`mm_factory_monitor`，256 words，静态 CCMRAM） |
| **TEST 键行为** | 11 步序列（固件信息 / 七色满屏 / 通信灯 / 老化循环 / 斜扫 / 重启） | **每按一次 → `mm_arrow_map_toggle()`**，不进入任何序列、不渲染 |

- 监视任务名 `mm_factory_test`（≤ `configMAX_TASK_NAME_LEN`=16），优先级 `osPriorityHigh`（同标准版）；
- 本文件**不引用任何显示 API** ⇒ 在「无显示驱动」构建（〔历史〕`targets.Myanmar` 口径；现 = 不编任何显示驱动）下同样安全；
- TEST 键消费方式不变：`dev_key_wait_press(DEV_KEY_TST, …)`（EXTI 下降沿释放二值信号量，
  获取即**一次性消费**）。

标准版和缅甸版对外符号相同，在 EIDE 中只选一个。缅甸厂测调用 `mm_arrow_map_toggle()`，必须同时编入缅甸命令模块。选编步骤见 §9。

### 13.4 现场测试矩阵（TEST 键）

按 §11 发送完整帧，表内仅列命令和 DATA0。

| 顺序 | 操作 | 预期 |
|---|---|---|
| 1 | 上电，依次发 `0A 01`、`0B 01` | 默认红灯，随后左箭、右箭依次单独点亮 |
| 2 | 按一次 TEST | 当前灯不变，下一帧开始使用交换映射 |
| 3 | 发 `0A 00` | 关闭右箭，三灯全灭 |
| 4 | 依次发 `0A 01`、`0B 01` | 右箭、左箭依次单独点亮 |
| 5 | 发 `90 01` | 仅红灯亮 |
| 6 | 再按 TEST 或重启，再发 `0A 01` | 恢复默认映射，仅左箭亮 |

## 14. 上电默认「红叉」与开机默认画面（2026-09-29 用户需求）

### 14.1 需求原话与两种解释

> **用户需求（2026-09-29 复述，与 2026-09-28 同）**：「……按下时切换 0x0A、0x0B 的解析逻辑……**顺便修改成
> 开机默认显示红叉**。有问题随时提出来。」

「红叉」在本项目有两种可能解释，**本条需求按下面两条同时落地**（互不冲突、互不干扰）：

| # | 解释 | 依据 | 落点 |
|---|---|---|---|
| **A（主）** | 车道灯板红叉上电点亮 | S1/PE12，默认车道关闭 | DryNode 注册时点亮（§14.2） |
| **B（备）** | **屏上画一个红色叉（×）**（若该构建带显示驱动） | 「显示红叉」字面 + 本工程「开机默认画面」= `app_default_display_register()` 注册制默认界面 | `app_mm_proto.c` 注册 `_mm_default_red_cross()`（§14.3） |

默认缅甸配方无显示模组，只观察灯板。保留带显示模组时的可选画面逻辑。

### 14.2 车道灯板上电默认红叉

DryNode 在硬件初始化时先关断三路，再注册设备并点亮红灯。协议初始化不再重写引脚。复位后按 §11 验证 `90 00` 可以关掉红灯，随后开任一箭头时保持单灯互锁。

### 14.3 屏侧：开机默认画面 = 红色叉（×）（改 `app_mm_proto.c`）

- **注册**：`mm_proto_init()` 内调 `_mm_default_display_init()` ——
  `if (dev_display_get() != nullptr) app_default_display_register(_mm_default_red_cross);`
  **仅当本构建带显示驱动时注册**；无显示驱动构建（〔历史〕`targets.Myanmar`；现 = 不编任何显示驱动）不注册、不打印、零行为
  （调用侧仍走 `dev_display_guard("default-display")` 的既有安全跳过路径，见 §10）。
- **画法**（不依赖字库，避免字库无 '×' 字形时画空）：整屏清黑 → 两条对角线（整数线性插值逐行落笔，
  线宽 `max(2, h/24)`：192×96 → 4px、32×32 → 2px）→ `dev_display_commit_frame()`；
  颜色固定 `COLOR_RED`；几何全部取自 `dev_display_get()` 的 `screen_rows`（宽）/`screen_cols`（高）
  —— **无硬编码分辨率**（宿主脚本断言函数体内不出现 16/32/64/96/128/160/192/224 等数值）。
- **作用域（单槽首个注册生效）**：本模块在 Makefile 收录序上位于山东（`app_sd_proto_default.c`）与
  贵州治超（`app_gz_ol_proto_default.c`）之后 ⇒ **`PROTO=ALL` 开发构建仍由山东先占槽、画面不变**；
  只有「无其它默认画面注册者」的构建（**〔2026-10-13 现态〕点选补上任一显示驱动的构建**
  〔历史：2026-09-29 当时 = `EIDE Debug`（山东/贵州治超均在排除表内）、`EIDE targets.Myanmar`
  （同上，且无显示驱动 ⇒ 不注册）〕）由本回调生效。
- **无显示纪律**：回调内 `if (d == nullptr) return;` 纵深防御；不新增任何编译期开关；
  新调用点已进 `.analysis/myanmar/check_display_guards.py` 的硬断言表（16/16）与调用点扫描（当时 99/99；**2026-09-29 瘦身轮后 = 95/95**，差值 = 随 RTT 诊断删除的 `dev_display_get()` 调用点）。
- **开机时序提醒**：`app_splash_display()`（FW/MD 版本，5s）仍在**默认画面之前**；
  「开机默认画面」= splash 之后的常驻画面（`app_default_display()`），与工程既有语义一致。

### 14.4 历史构建与脚本实测（2026-09-29，早于 DryNode 接入）

| 口径 | `.text` | `.rodata` | `.data` | `.ccmram` | `.bss` | `_user_heap_stack` | SRAM 合计（余量） |
|---|---|---|---|---|---|---|---|
| `PROTO=ALL DISP=1_263 FACTORY=STD`（默认） | **176576** | **203672** | 1656 | 39652 | 124860 | 2564 | 129080B（余 **1992B**） |
| `PROTO=ALL DISP=1_263 FACTORY=MM` | **175184** | **203640** | 1656 | 39652 | 124596 | 2564 | 128816B（余 **2256B**） |
| `PROTO=CQ DISP=1_263` | **163332** | **203008** | 856 | 37396 | 121384 | 2560 | 124800B（余 **6272B**） |
| 无显示等价口径（`CONFIG=EIDEMyanmarNoDisp`） | **137632** | **197000** | 1584 | **16084** | 115796 | 2564 | 119944B（余 **11128B**）、CCM 余 49452B |

- 增量（相对 2026-09-28 基线）：`FACTORY=STD` / `MM` 两口径一致 = **text +240 / rodata +24**，
  `data / ccmram / bss / heap_stack ±0`（**SRAM 余量不变**）；无显示口径 = text +304 / rodata +32。
- **三口径链接通过、零新增告警**（仍 3 条既有 HAL `stm32f4xx_hal_flash_ex.c` `-Wunused-parameter`）。
- 旧版协议推演通过 158 项。该结果早于 DryNode 接入，不能用于判定当前灯控时序。

### 14.5 现场验证

无显示配方按 §11 和 §13.4 验证。若另外选编显示模组，单独检查屏上红叉，不能用屏幕画面推断干接点输出。

