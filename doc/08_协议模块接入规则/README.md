# doc/08 协议模块接入规则、指导

> **状态**：现行　|　2026-08-17 新建
> **角色**：新协议接入本固件的**操作性权威指引**（规则、骨架、串口/网络专项、检查清单）
> **上游权威**：RB 行为/绑定矩阵/兼容矩阵 → `doc/05`；内存占用账 → `doc/06`

---

## 1. 目的

本栏目回答「**我要给这台费显接一个新协议，从哪开始、每一步改什么、怎么验证**」。
文档以仓库中的协议实现为例。按函数和宏定位代码入口，具体地址以当前配方的 ELF 为准。

## 2. 适用读者

- 为本固件编写地区费显协议（RS485/RS232）或网络协议（UDP/TCP）的开发者
- 评审新协议模块接入 PR 的维护者
- 需要核对「现有模块为什么这样写」的任何人

## 3. 文档结构

| 文件 | 内容 |
|---|---|
| `01_通用规则与模块骨架.md` | 目录/命名/文件拆分、注册五步、probe PURE 契约、帧队列、执行层、内存纪律、文档义务 |
| `02_串口协议接入.md` | RS485/RS232 通道与 RB、波特率（DIP1）、接收路径、同槽共存判别、三种变长定界模式、调试定位 |
| `03_网络协议接入_UDP与TCP.md` | 按逻辑通道提供独立 RB、UDP 范例（IAP/LDI 搜索）、TCP 范例（LDI 双通道）、LwIP 约束、串口/网络混合规则 |
| `04_接入检查清单.md` | 从建目录到实机联调的 step-by-step checklist，含测试帧样例 |

## 4. 快速规则摘要（先记住这 10 条）

1. **目录即模块**：`Application/Src|Inc/ProtocolParser_XXX/`，前缀 `app_xxx_`，静态函数 `_` 前缀。
2. **注册五步**：网络协议先按每个实际使用的 `CH_ID_*` 提供独立 `RB_PROVIDE_WEAK` 槽，再调用 `app_proto_register_channel` 完成取槽、注册和绑定，最后 `app_proto_set_frame_queue`，并用 `sw_app_initcall` 建任务。串口协议可按 `app_proto_acquire_buf` + `app_proto_register` + `app_proto_bind_channel` 分步注册。
3. **probe 是纯函数**：只 `rb_peek`，无副作用；`avail==0` 必须返回 `PROTO_PROBE_FAKE`；首字节不匹配立即 FAKE（快拒）。
4. **仅 READY/SKIP 写 `*total_len`**；长度必须有上下界、尾字节必须校验。
5. **链式聚合**。WAIT 和 FAKE 都会继续尝试下一协议。一轮无消费且出现 WAIT 时，若串口入环超时已造成缺口，丢弃本槽未读尾部。其余情况按头部指纹等待，默认超过 1000 ms 跳 1 字节。全部拒绝时寻找下一候选帧头，每次最多跳 64 字节。
6. **帧队列静态分配**（`StaticQueue_t`），深度惯例 2~4；最大整帧必须能放进对应 RB 的可用空间（容量减 1），并在 payload 宏处留一行契约注释（含越限后果；业务代码不用编译期断言，见 `doc/18_注释规范.md` §2）。
7. **一个逻辑通道一个 RB**：RS485、RS232 各有独立 768B 槽；TCP Server/Client、UDP 各实例和 MQTT 按通道提供独立槽，网络协议不得依赖共享 RJ45 槽。
8. **`CH_ID_RS232_1`（USART6）语音 TX 专用，禁止任何协议 bind**。
9. **内存纪律**：静态队列不占 ucHeap；任务栈按实际调用链和目标配置核算，新增静态内存必须同步 `doc/06-04` 占用账。
10. **文档义务**：新帧头登记 `doc/05-01 §3.3`、冲突组合登记 §6 兼容矩阵、queue 深度登记 §4.1；代码注释不得引用外部参考工程。

## 5. 与 doc/05、doc/06 的分工

| 主题 | 权威在哪里 | 本栏目的角色 |
|---|---|---|
| RB 容量、槽位、绑定矩阵、weak 合并语义 | `doc/05_协议模块多协议兼容优化/01_architecture.md`（RB 行为权威） | 引用，不复制全量；只写「接入时怎么用它」 |
| 帧头事实表（§3.3）、兼容矩阵（§6）、queue 深度表（§4.1） | doc/05-01 | 新协议接入后**必须回来更新**，本栏目只指路 |
| SRAM/CCMRAM 占用账 | `doc/06_SRAM内部分数据迁移/04_current_memory_occupancy.md`（唯一占用实测账本） | 接入新增内存后**必须回来更新** |
| 接入操作步骤、probe 编写约束、构建收录、调试定位 | **本栏目（doc/08）** | 唯一权威 |

原则：**doc/05、doc/06 记「是什么/现状」，doc/08 记「怎么做」**。三者都改时，先改 08 的步骤，再按步骤更新 05/06 的事实表。

## 6. 关键代码入口速查

| 事实 | 位置 |
|---|---|
| 调度框架类型与 API | `Application/Inc/app_dispatch.h` 中的 `channel_id_t`、`frame_msg_t`、`app_proto_register_channel` |
| 分发与探测 | `Application/Src/app_dispatch.c` 中的 `app_channel_dispatch_packet`、`frame_dispatch_task`、`dispatch_one` 及 `_wait_budget_poll` |
| RB 宏与结构 | `Kernel/Inc/ring_buffer.h` 中的 `RB_PROVIDE_WEAK` 和 `rb_init` |
| 模块模板 | [多协议架构 §5](../05_协议模块多协议兼容优化/01_architecture.md) |