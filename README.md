# 3833024 · STM32F407 费显固件

这个仓库统一管理 3833024 控制板的三套配套固件（单一仓库，已由原三个独立子模块保留完整 Git 历史合入）。上电后，Bootloader 选择启动主应用或进入 Recovery；远程更新时，Recovery 负责写入主应用。

| 工程目录 | 职责 | 片内 Flash |
| --- | --- | --- |
| [STM32F407-Bootloader](STM32F407-Bootloader/) | 识别复位原因、检查镜像并选择启动目标 | Sector 0 · 16 KiB |
| [STM32F407-Recovery](STM32F407-Recovery/) | 接收升级包、处理缺帧、写入应用区 | Sector 2–5 · 224 KiB |
| [Project-STD](Project-STD/) | 运行费显协议、显示、通信和外设业务 | Sector 6–10 · 640 KiB |

Sector 1 存放系统配置，Sector 11 保留给 LDI 配置日志。启动流程、升级命令、完整分区表和跨工程兼容要求见[固件架构](ARCHITECTURE.md)；主应用详细开发规则与构建约束见 [Project-STD/AGENTS.md](Project-STD/AGENTS.md) 与 [Project-STD/doc/PROJECT_MANUAL.md](Project-STD/doc/PROJECT_MANUAL.md)。

## 获取整套工程

使用 SSH 直接克隆仓库即可拿到全部三个工程，无需再初始化子模块：

```sh
git clone git@github.com:Vansama74/3833024.git
```

用 VS Code 打开 [Project-STD/Project_STD.code-workspace](Project-STD/Project_STD.code-workspace)，即可在同一工作区看到三个工程。分别用 EIDE 构建，输出位于仓库根目录的 `build/Bootloader`、`build/Recovery` 和 `build/Project_STD`（已由 `.gitignore` 忽略）。

## 分支与归档约定

- **`main`**：稳定主干分支。禁止直接在 `main` 上开发或强推，只有完成测试验证的 `Debug` 版本才允许合入 `main`。
- **`Debug`**：日常开发分支。修改、提交和日常推送都在 `Debug` 上进行：
  ```sh
  git checkout Debug
  git pull --ff-only
  ```
- **归档标签**：原三子仓的历史分支与快照标签已按前缀保留在本仓标签中：`archive/Project-STD/*`、`archive/Bootloader/*`、`archive/Recovery/*`。
