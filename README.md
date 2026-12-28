# 3833024 · STM32F407 费显固件

这个仓库用三个 Git 子模块记录一套配套的固件版本。上电后，Bootloader 选择启动主应用或进入 Recovery。远程更新时，Recovery 负责写入主应用。

| 工程 | 职责 | 片内 Flash |
| --- | --- | --- |
| [STM32F407-Bootloader](https://github.com/Vansama74/STM32F407-Bootloader) | 识别复位原因、检查镜像并选择启动目标 | Sector 0 · 16 KiB |
| [STM32F407-Recovery](https://github.com/Vansama74/STM32F407-Recovery) | 接收升级包、处理缺帧、写入应用区 | Sector 2–5 · 224 KiB |
| [Project-STD](https://github.com/Vansama74/Project-STD) | 运行费显协议、显示、通信和外设业务 | Sector 6–10 · 640 KiB |

Sector 1 存放系统配置，Sector 11 保留给 LDI 配置日志。启动流程、升级命令、完整分区表和跨工程兼容要求见[固件架构](ARCHITECTURE.md)。

## 获取整套工程

使用 SSH 一次拉取父仓和三个工程。

```sh
git clone --recurse-submodules git@github.com:Vansama74/3833024.git
```

如果已经克隆了父仓但子目录为空，在父仓根目录运行 `git submodule update --init --recursive`。

用 VS Code 打开 `Project-STD/Project_STD.code-workspace`，即可在同一工作区看到三个工程。分别用 EIDE 构建，输出位于父目录下的 `build/Bootloader`、`build/Recovery` 和 `build/Project_STD`。

## 同步与提交

先确认父仓和子模块的本地改动都已保存并提交。需要同步父仓记录的版本时，在父仓根目录执行以下命令。

```sh
git pull --ff-only
git submodule update --init --recursive
git submodule status
```

子模块通常检出到指定提交，处于分离 HEAD 状态。开发前在相应子模块切换到工作分支。先在子仓提交并推送，确认目标提交可从远端获取，再回父仓暂存对应的子模块目录，提交并推送新的版本组合。
