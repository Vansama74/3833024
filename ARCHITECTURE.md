# 3833024 固件架构

一块 STM32F407 板上运行三个独立链接的固件。每次复位先运行 Bootloader，它选择主应用或 Recovery。主应用负责费显业务，Recovery 在主应用停止运行时更新它。三个工程靠约定的 Flash 地址、配置记录和 RTC 备份寄存器交接状态。

本文基于 Project-STD `833a064`、STM32F407-Bootloader `d05fe94`、STM32F407-Recovery `3e2b3c9` 的源码与工程配置。下方链接固定到这些提交，说明不代表设备当前烧录的版本。

## 三个工程分别做什么

| 工程 | 职责 | 代码入口 |
| --- | --- | --- |
| [STM32F407-Bootloader](https://github.com/Vansama74/STM32F407-Bootloader/tree/d05fe942bcf43267f731989185ff12560e8671fd) | 记录复位原因，判断强制升级、崩溃计数和镜像状态，选择跳转地址 | [启动判定](https://github.com/Vansama74/STM32F407-Bootloader/blob/d05fe942bcf43267f731989185ff12560e8671fd/Core/Src/main.c#L104-L232) · [栈指针检查和跳转](https://github.com/Vansama74/STM32F407-Bootloader/blob/d05fe942bcf43267f731989185ff12560e8671fd/Drivers/BSP/Jump/jump2app.c#L6-L35) |
| [Project-STD](https://github.com/Vansama74/Project-STD/tree/833a0645a1c5339d509f78914b6655428d6a868b) | 运行 FreeRTOS 和 LwIP，处理费显协议、屏幕显示、外设和网络。Application 组织业务，Device 抽象设备，Platform 封装底层接口，Kernel 提供通用组件 | [应用启动](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Application/Src/app_boot.c#L124-L210) · [软件分层](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/doc/PROJECT_MANUAL.md#L214-L249) |
| [STM32F407-Recovery](https://github.com/Vansama74/STM32F407-Recovery/tree/3e2b3c9147586d1c227dd4f6373356c470e20d75) | 在裸机主循环处理 LwIP 和升级协议，接收镜像、处理缺帧、擦写应用区并记录结果 | [主循环](https://github.com/Vansama74/STM32F407-Recovery/blob/3e2b3c9147586d1c227dd4f6373356c470e20d75/Core/Src/main.c#L110-L135) · [升级命令](https://github.com/Vansama74/STM32F407-Recovery/blob/3e2b3c9147586d1c227dd4f6373356c470e20d75/Drivers/BSP/Cmd/cmd.c#L324-L476) |

## 复位后去哪

```mermaid
flowchart LR
    Reset["上电或复位"] --> Boot["Bootloader"]
    Boot -->|"强制升级、崩溃超限或应用不可用"| Rec["Recovery"]
    Boot -->|"应用可启动"| App["Project-STD"]
    App -->|"请求升级，随后复位"| Reset
    Rec -->|"更新应用，收到复位命令"| Reset
```

Bootloader 依次检查以下条件。排在前面的条件优先。

1. **强制升级**。RTC 的 DR0 为 `0xDEAD` 时清除该标志，标记升级失败，选择 Recovery。
2. **崩溃超限**。DR1 大于 3 时清零计数、标记失败并选择 Recovery。Bootloader 在独立看门狗复位后增加计数。主应用遇到 [HardFault](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Core/Src/stm32f4xx_it.c#L25-L36)，或在启动健康确认前检测到关键任务停摆，也会在软复位前增加计数。
3. **系统记录缺失或损坏**。魔数不匹配或配置 CRC 错误时，重建出厂记录并设置 DR13。此时检查主应用的初始栈指针。有效则启动应用，否则进入 Recovery。
4. **系统记录有效**。升级状态须为 `updated`，镜像长度不超过 640 KiB，按记录长度计算的 CRC 与记录一致，且初始栈指针落在 SRAM 范围内。否则选择 Recovery。

出厂记录的应用长度为 0，CRC 为 `0xFFFFFFFF`。它没有保存整份应用的校验值。配置 CRC 错误触发重建，已有记录中的应用 CRC 失配则触发恢复。Bootloader 把所选地址写入 DR12，跳转前再次检查目标栈指针。目标不可用时等待看门狗复位。

依据见 [出厂记录](https://github.com/Vansama74/STM32F407-Bootloader/blob/d05fe942bcf43267f731989185ff12560e8671fd/Drivers/BSP/Config/config_info.c#L20-L54)、[触发阈值](https://github.com/Vansama74/STM32F407-Bootloader/blob/d05fe942bcf43267f731989185ff12560e8671fd/Drivers/BSP/Jump/jump2app.h#L8-L10) 和 [应用健康检查](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Application/Src/app_boot.c#L88-L109)。

## 一次远程升级如何完成

| 阶段 | 当前运行的固件 | 动作 |
| --- | --- | --- |
| 请求 | 主应用 | `0x06` 设置 DR0 并应答。该命令本身不会复位。上位机再发 `0x07` 触发软复位。主应用对 `0x04` 和 `0x05` 仅应答。 |
| 进入恢复 | Bootloader | 消费 DR0，跳转到 Recovery。 |
| 准备 | Recovery | `0x04` 按 32 位字数接收镜像长度，检查上限，从 Sector 6 开始按需擦除，记录字节数和 `updating` 状态。 |
| 写入 | Recovery | `0x05` 分帧写入应用区，按位图跟踪缺帧。收齐后从 Flash 计算应用 CRC，更新 Sector 1 中的记录并写入 `updated`。 |
| 重新启动 | Recovery → Bootloader | 收到 `0x07` 后复位，Bootloader 重新检查记录和应用，通过后才跳转到主应用。 |

升级只更新主应用镜像和相应配置，不会替换 Bootloader 或 Recovery。若在已记录 `updating` 后中断，下次启动会回到 Recovery。命令处理过程见 [主应用命令处理](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Application/Src/IAP/app_iap_cmd.c#L192-L216)、[Recovery 擦写](https://github.com/Vansama74/STM32F407-Recovery/blob/3e2b3c9147586d1c227dd4f6373356c470e20d75/Drivers/BSP/Cmd/cmd.c#L324-L436) 和 [收齐后的处理](https://github.com/Vansama74/STM32F407-Recovery/blob/3e2b3c9147586d1c227dd4f6373356c470e20d75/Drivers/BSP/Cmd/cmd.c#L144-L162)。

## 片内 Flash 分区

| 扇区 | 地址范围（含首尾） | 容量 | 用途 |
| --- | --- | ---: | --- |
| 0 | `0x08000000–0x08003FFF` | 16 KiB | [Bootloader](https://github.com/Vansama74/STM32F407-Bootloader/blob/d05fe942bcf43267f731989185ff12560e8671fd/Compiler/STM32F407XX_FLASH.ld#L66) |
| 1 | `0x08004000–0x08007FFF` | 16 KiB | 72 字节共用记录，其余空间含主应用专用的扩展数据 |
| 2–5 | `0x08008000–0x0803FFFF` | 224 KiB | [Recovery](https://github.com/Vansama74/STM32F407-Recovery/blob/3e2b3c9147586d1c227dd4f6373356c470e20d75/Compiler/STM32F407XX_FLASH.ld#L66) |
| 6–10 | `0x08040000–0x080DFFFF` | 640 KiB | [主应用](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Compiler/STM32F407XX_FLASH.ld#L69-L72) |
| 11 | `0x080E0000–0x080FFFFF` | 128 KiB | LDI 配置追加日志 |

五区合计 1 MiB。主应用上限为 **640 KiB**。手册中仍有 [768 KiB 的旧描述](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/doc/PROJECT_MANUAL.md#L190)，那会把 Sector 11 算进应用区。三份链接脚本、[Bootloader 长度上限](https://github.com/Vansama74/STM32F407-Bootloader/blob/d05fe942bcf43267f731989185ff12560e8671fd/Drivers/BSP/Config/config_info.h#L11-L19) 和 [Recovery 收包上限](https://github.com/Vansama74/STM32F407-Recovery/blob/3e2b3c9147586d1c227dd4f6373356c470e20d75/Drivers/BSP/Cmd/cmd.h#L11-L15) 均按上表划分。

## 跨工程改动要一起检查什么

- **配置布局**。Sector 1 起始的系统记录为 72 字节。魔数、升级状态、应用信息、网络配置和配置 CRC 的字节偏移依次为 0、4、8、48、68。配置 CRC 覆盖前 68 字节。修改时一起核对 [应用](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Application/Inc/Config/app_board_net_cfg.h#L60-L76)、[Bootloader](https://github.com/Vansama74/STM32F407-Bootloader/blob/d05fe942bcf43267f731989185ff12560e8671fd/Drivers/BSP/Config/config_info.h#L43-L63) 和 [Recovery](https://github.com/Vansama74/STM32F407-Recovery/blob/3e2b3c9147586d1c227dd4f6373356c470e20d75/Drivers/BSP/Config/config_info.h#L35-L55) 的定义，避免混用旧版 68 字节布局。Bootloader 和 Recovery 更新记录时会擦除整个 Sector 1，应用放在记录之后的扩展副本也会被清除。详见[扩展记录的恢复约定](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Application/Inc/Config/app_board_net_cfg.h#L96-L105)。
- **网络行为**。当前 [应用 Debug 配置](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/.eide/eide.yml#L427-L433) 启用了 `PROTO_CHONGQING`，启动时[采用固定网络参数](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Application/Src/app_net_boot.c#L35-L46)。Recovery 会[优先使用有效的 Sector 1 网络配置](https://github.com/Vansama74/STM32F407-Recovery/blob/3e2b3c9147586d1c227dd4f6373356c470e20d75/LWIP/App/lwip.c#L77-L114)。进入恢复模式后，设备地址可能改变。
- **构建与集成**。用 [Project_STD.code-workspace](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/Project_STD.code-workspace#L1-L13) 打开三个并列工程。使用 EIDE 分别构建，输出分别位于总目录下的 `build/Project_STD`、`build/Bootloader`、`build/Recovery`，每个目标有独立子目录。[集成脚本](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/tool/flash_all.sh#L144-L150) 默认读取三个 Debug 镜像。直接烧录与远程升级的配置处理不同，操作前查阅[项目烧录规则](https://github.com/Vansama74/Project-STD/blob/833a0645a1c5339d509f78914b6655428d6a868b/AGENTS.md#L61-L69)。
