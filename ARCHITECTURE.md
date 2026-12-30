# 3833024 固件架构

一块 STM32F407 板上运行三个独立链接的固件。每次复位先运行 Bootloader，它选择主应用或 Recovery。主应用负责费显业务，Recovery 在主应用停止运行时更新它。三个工程靠约定的 Flash 地址、配置记录和 RTC 备份寄存器交接状态。

三个工程现位于同一仓库的 `STM32F407-Bootloader/`、`Project-STD/`、`STM32F407-Recovery/` 目录中。

## 三个工程分别做什么

| 工程 | 职责 | 代码入口 |
| --- | --- | --- |
| [STM32F407-Bootloader](STM32F407-Bootloader/) | 记录复位原因，判断强制升级、崩溃计数和镜像状态，选择跳转地址 | [启动判定](STM32F407-Bootloader/Core/Src/main.c) · [栈指针检查和跳转](STM32F407-Bootloader/Drivers/BSP/Jump/jump2app.c) |
| [Project-STD](Project-STD/) | 运行 FreeRTOS 和 LwIP，处理费显协议、屏幕显示、外设和网络。Application 组织业务，Device 抽象设备，Platform 封装底层接口，Kernel 提供通用组件 | [应用启动](Project-STD/Application/Src/app_boot.c) · [软件分层](Project-STD/doc/PROJECT_MANUAL.md) |
| [STM32F407-Recovery](STM32F407-Recovery/) | 在裸机主循环处理 LwIP 和升级协议，接收镜像、处理缺帧、擦写应用区并记录结果 | [主循环](STM32F407-Recovery/Core/Src/main.c) · [升级命令](STM32F407-Recovery/Drivers/BSP/Cmd/cmd.c) |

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
2. **崩溃超限**。DR1 大于 3 时清零计数、标记失败并选择 Recovery。Bootloader 在独立看门狗复位后增加计数。主应用遇到 [HardFault](Project-STD/Core/Src/stm32f4xx_it.c)，或在启动健康确认前检测到关键任务停摆，也会在软复位前增加计数。
3. **系统记录缺失或损坏**。魔数不匹配或配置 CRC 错误时，重建出厂记录并设置 DR13。此时检查主应用的初始栈指针。有效则启动应用，否则进入 Recovery。
4. **系统记录有效**。升级状态须为 `updated`，镜像长度不超过 640 KiB，按记录长度计算的 CRC 与记录一致，且初始栈指针落在 SRAM 范围内。否则选择 Recovery。

出厂记录的应用长度为 0，CRC 为 `0xFFFFFFFF`。它没有保存整份应用的校验值。配置 CRC 错误触发重建，已有记录中的应用 CRC 失配则触发恢复。Bootloader 把所选地址写入 DR12，跳转前再次检查目标栈指针。目标不可用时等待看门狗复位。

依据见 [出厂记录](STM32F407-Bootloader/Drivers/BSP/Config/config_info.c)、[触发阈值](STM32F407-Bootloader/Drivers/BSP/Jump/jump2app.h) 和 [应用健康检查](Project-STD/Application/Src/app_boot.c)。

## 一次远程升级如何完成

| 阶段 | 当前运行的固件 | 动作 |
| --- | --- | --- |
| 请求 | 主应用 | `0x06` 设置 DR0 并应答。该命令本身不会复位。上位机再发 `0x07` 触发软复位。主应用对 `0x04` 和 `0x05` 仅应答。 |
| 进入恢复 | Bootloader | 消费 DR0，跳转到 Recovery。 |
| 准备 | Recovery | `0x04` 按 32 位字数接收镜像长度，检查上限，从 Sector 6 开始按需擦除，记录字节数和 `updating` 状态。 |
| 写入 | Recovery | `0x05` 分帧写入应用区，按位图跟踪缺帧。收齐后从 Flash 计算应用 CRC，更新 Sector 1 中的记录并写入 `updated`。 |
| 重新启动 | Recovery → Bootloader | 收到 `0x07` 后复位，Bootloader 重新检查记录和应用，通过后才跳转到主应用。 |

升级只更新主应用镜像和相应配置，不会替换 Bootloader 或 Recovery。若在已记录 `updating` 后中断，下次启动会回到 Recovery。命令处理过程见 [主应用命令处理](Project-STD/Application/Src/IAP/app_iap_cmd.c) 和 [Recovery 擦写与收齐处理](STM32F407-Recovery/Drivers/BSP/Cmd/cmd.c)。

## 片内 Flash 分区

| 扇区 | 地址范围（含首尾） | 容量 | 用途 |
| --- | --- | ---: | --- |
| 0 | `0x08000000–0x08003FFF` | 16 KiB | [Bootloader](STM32F407-Bootloader/Compiler/STM32F407XX_FLASH.ld) |
| 1 | `0x08004000–0x08007FFF` | 16 KiB | 72 字节共用记录，其余空间含主应用专用的扩展数据 |
| 2–5 | `0x08008000–0x0803FFFF` | 224 KiB | [Recovery](STM32F407-Recovery/Compiler/STM32F407XX_FLASH.ld) |
| 6–10 | `0x08040000–0x080DFFFF` | 640 KiB | [主应用](Project-STD/Compiler/STM32F407XX_FLASH.ld) |
| 11 | `0x080E0000–0x080FFFFF` | 128 KiB | LDI 配置追加日志 |

五区合计 1 MiB。主应用上限为 **640 KiB**。三份链接脚本、[Bootloader 长度上限](STM32F407-Bootloader/Drivers/BSP/Config/config_info.h) 和 [Recovery 收包上限](STM32F407-Recovery/Drivers/BSP/Cmd/cmd.h) 均按上表划分。

## 跨工程改动要一起检查什么

- **配置布局**。Sector 1 起始的系统记录为 72 字节。魔数、升级状态、应用信息、网络配置和配置 CRC 的字节偏移依次为 0、4、8、48、68。配置 CRC 覆盖前 68 字节。修改时一起核对 [应用](Project-STD/Application/Inc/Config/app_board_net_cfg.h)、[Bootloader](STM32F407-Bootloader/Drivers/BSP/Config/config_info.h) 和 [Recovery](STM32F407-Recovery/Drivers/BSP/Config/config_info.h) 的定义，避免混用旧版 68 字节布局。Bootloader 和 Recovery 更新记录时会擦除整个 Sector 1，应用放在记录之后的扩展副本也会被清除。详见 [扩展记录的恢复约定](Project-STD/Application/Inc/Config/app_board_net_cfg.h)。
- **网络行为**。主应用启动时的网络配置策略见 [app_net_boot.c](Project-STD/Application/Src/app_net_boot.c)（仅在启用 `PROTO_CHONGQING` 时采用重庆固定网络参数，常规口径按 Sector 1 通用网络配置启动）；Recovery 会[优先使用有效的 Sector 1 网络配置](STM32F407-Recovery/LWIP/App/lwip.c)。进入恢复模式后，若主应用使用了协议专属固定 IP，设备地址可能改变。
- **构建与集成**。用 [Project_STD.code-workspace](Project-STD/Project_STD.code-workspace) 打开三个并列工程。使用 EIDE 分别构建，输出分别位于仓库根目录下的 `build/Project_STD`、`build/Bootloader`、`build/Recovery`，每个目标有独立子目录。[集成脚本](Project-STD/tool/flash_all.sh) 默认读取三个 Debug 镜像。直接烧录与远程升级的配置处理不同，操作前查阅 [项目烧录规则](Project-STD/AGENTS.md)。
