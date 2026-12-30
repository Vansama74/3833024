# 06 — RAM 规划与迁移

> 本目录记录 SRAM 与 CCMRAM 的分区、实测占用和历次迁移。通道绑定、环形缓冲区容量及协议队列深度见[多协议架构](../05_协议模块多协议兼容优化/01_architecture.md)。

---

## §0 当前配置（2026-12-30）

- EIDE 只保留 `Debug`。默认编入云南信息和 1-577。缅甸无显示配方改用 DryNode。
- FreeRTOS 堆、协议环形缓冲区和 DMA 数据在 SRAM。显存、扫描查表、静态任务栈及部分 CPU 独占队列在 CCMRAM。重庆协议的数据缓冲在 SRAM。
- 构建组合与余量见[占用账 §8.4.10](./04_current_memory_occupancy.md)。各组合单独核算，历史大屏数据不能代替当前选编的实测值。

---

## 文档结构

| 文件 | 角色 |
|------|------|
| [01_background_and_problem.md](./01_background_and_problem.md) | 背景与需求（历史 CCM 溢出） |
| [02_memory_policy.md](./02_memory_policy.md) | **分区宪法**（冻结） |
| [03_as_built_baseline.md](./03_as_built_baseline.md) | 链接/构建架构事实 |
| [04_current_memory_occupancy.md](./04_current_memory_occupancy.md) | **占用实测账本** |
| [05_migration_plan.md](./05_migration_plan.md) | Phase A 执行记录 + 后续瘦身附录 |

---

## §1 全局原则（最高约束）

1. **分区**按 [02 §1 和 §6](./02_memory_policy.md) 核对。
2. **CCM 判据**：DMA/ETH 可达 → 永留 SRAM。  
3. **Phase A**：`ucHeap` 不得留 CCM（已满足）。  
4. **RB 位置**：默认 SRAM；尺寸/行为归 05，本目录约束段属性与占用。  
5. **数字隔离**：引用必须标注 `构建/模组/日期`。  
6. **改码后**：更新 04 实测。

---

## §2 早期迁移记录（2026-08-14，尺寸仅适用于当时配置）

| 事项 | 状态 |
|------|------|
| RB @ SRAM（三槽 provide） | ✅；尺寸 1536/768/768 |
| 显存 @ CCM | ✅ |
| 堆回 SRAM 36KB | ✅ |
| RTT Up 4→2KB | ✅ |
| UART DMA 瘦身 / 删 RS232_1 DMA | ✅（640 / 无 index1） |
| 协议帧 queue 深度修订 | ✅（见 05；占 SRAM 静态） |
| EIDE 大屏链接 | ✅ CCM ~58% |
| 堆水位 / IAP 实机 | ☐ 待测 |

---

## §3 阅读顺序

| 目的 | 文档 |
|------|------|
| 占多少 | **04** |
| 该放哪 | **02** |
| 怎么迁（执行记录） | **05** |
| 协议 RB / queue | → **doc/05** |

通读：01 → 02 → 03 → 04 → 05。
