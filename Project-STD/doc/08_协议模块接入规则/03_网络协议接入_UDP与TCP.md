# 03 网络协议接入（UDP 与 TCP）

> 通用规则见 `01`。网络槽、注册和回包按本篇及 `doc/05-01` 执行。

---

## 1. 按逻辑通道提供静态环缓

`app_dispatch.c` 的 `s_slots[]` 以 `CH_ID_*` 为下标。TCP Server、Client 各有 1024 B，三个 UDP 实例和 MQTT 各有 1536 B。环缓留空一字节。同一通道上的协议共享该通道的 RB 和互斥量。

| CH_ID | 值 | 传输 | 通道实现（端口来源） |
|---|---|---|---|
| `CH_ID_TCP_SERVER` | 2 | LwIP TCP 服务器 | `app_tcp_server.c`（默认端口 9528，`app_net_boot` 按 Sector1 `net_cfg.port` 应用） |
| `CH_ID_TCP_CLIENT` | 3 | LwIP TCP 客户端 | `app_tcp_client.c`（默认 0.0.0.0:0 **未配置不连**；`app_tcp_client_set_remote` 配好后才 connect） |
| `CH_ID_UDP` | 4 | LwIP UDP | `app_udp.c`（端口 **10011 固定** `LDI_DISCOVERY_PORT`，创迪发现口 + IAP 共用；**贵州治超 2026-09-14 起也绑此口**作兼容通道） |
| `CH_ID_MQTT` | 5 | LwIP MQTT | `app_mqtt.c`（AH 平台，当前未激活） |
| `CH_ID_UDP_CQ` | 7 | LwIP UDP | `app_udp.c`（CQ 业务口：`PROTO_CHONGQING` 读 Sector1 `net_cfg.udp_port` 默认 20103；dev 共存构建固定 20103） |
| `CH_ID_UDP_GZOL` | 8 | LwIP UDP | `app_udp.c`（GZ_OL 专用业务口：读 Sector1 **`net_cfg.port`**，与 TCP 业务口同号不同协议栈；空/0 回退 9528；与 10011/CQ 同号跳过绑定——2026-09-14 用户裁决，doc/14 §13） |

历史上贵州治超曾只申请共享网口槽。现由每个协议模块为自己使用的通道声明 `RB_PROVIDE_WEAK`。同名提供者由链接器合并，单独选编时也有槽体。TCP 两端用 `rb_provide_tcp_server`、`rb_provide_tcp_client` 和 `RB_SIZE_TCP`。UDP 三口依次用 `rb_provide_udp`、`rb_provide_udp_cq`、`rb_provide_udp_gzol`，MQTT 用 `rb_provide_mqtt`，后四者均用 `RB_SIZE_RJ45`。

以已创建静态帧队列 `queue` 的双 UDP 协议为例，在模块初始化期间逐通道注册。每次调用完成取槽、注册 probe 和绑定。分别检查返回值并设置队列，禁止复用一个 mask 绑定多条通道。

```c
RB_PROVIDE_WEAK(rb_provide_udp, RB_SIZE_RJ45);
RB_PROVIDE_WEAK(rb_provide_udp_cq, RB_SIZE_RJ45);

static void register_ports(osMessageQueueId_t queue)
{
    proto_mask_t discovery = app_proto_register_channel(cq_probe_frame, CH_ID_UDP);
    proto_mask_t business = app_proto_register_channel(cq_probe_frame, CH_ID_UDP_CQ);
    if (discovery)
        app_proto_set_frame_queue(discovery, queue);
    if (business)
        app_proto_set_frame_queue(business, queue);
}
```

检查必需端口的 mask 均非零。槽体缺失、尺寸错误或非法绑定可查 `g_dispatch_bind_fail_count`。LDI 对 TCP 两端和 UDP 10011 分别注册，三个 mask 共用 `g_ldi_msg_queue`。

### 接收与排队

- UDP 从 pbuf 链按 `tot_len` 整报复制，跨环尾两段均成功才发布写指针。UDP 等待整报空间最多 10 ms，短复制立即拒绝。MQTT 在 tcpip 线程零等待取锁，整块提交或立即拒绝。入环失败查 `g_dispatch_rx_drop_count[id]`。串口的 20 ms 等待预算与缺口处理见[串口协议接入 §3](02_串口协议接入.md)。
- `ch_queue` 深度 1，只投递 `uint32_t` 唤醒令牌，已满即合并。收到令牌或空闲等待 100 ms 后扫描所有已绑定槽。每槽每轮最多处理四次，第四次有进展且仍有数据则再次唤醒。
- 仅探测当前 `ch_proto_map[id]` 中的协议。WAIT、FAKE 继续尝试，首个有效 READY 取帧、SKIP 跳帧。网络通道无消费且有 WAIT 时按本槽头部指纹计时，超过默认 1000 ms 跳一字节。
- MCU 上 `frame_msg_t` 的 12 B 头由 `ch`、`link_gen`、`data_len` 组成。按最大整帧长度分配队列项，读出时记录代次。释放 RB 锁后投递，最多等 10 ms。队列缺失、项尺寸不匹配或投递失败时帧已出环，累计 `g_dispatch_drop_count`。
- 网络协议出队先用 `app_frame_current(msg)` 核对通道与代次。注册和注销均在本槽锁内清空环缓、将接收状态复位为 `RX_IDLE` 并递增代次，已排队的旧帧靠出队检查丢弃。

## 2. UDP 范例

### 2.1 IAP 升级协议（0x5A5A5A5A）

- 帧格式：`0x5A5A5A5A | seq(4B) | cmd(4B) | len(4B) | data | CRC32(4B)`（`app_iap.c:5-7` 注释；`FRAME_HEAD (0x5A5A5A5AU)` 定义于 `app_iap.h:12`；`FRAME_MIN_LEN (5U)`、`FRAME_MAX_LEN (5U+256U)` :9-10）。
- 只 bind `CH_ID_UDP`（`app_iap.c:39-53`）；与 LDI 同槽链式共存：首字节 0x5A vs 0xFF 快拒互斥。
- `iap_probe_frame` 先检查首字节和完整帧头，再校验 len（最多 256 个 word）和 CRC32。数据不足时若扫描到另一个完整帧头，返回 FAKE 重同步。CRC 合格的 `0x0000B4xx` 应答返回 SKIP，整帧消费，避免把其他设备的应答按低字节当成请求。
- **发现和配置应答**。主固件收到二层广播，且源 IP 按本机掩码判断属于其他子网时，`B401` 和 `B402` 发到 `255.255.255.255:请求源端口`，无需网关。其余情况单播回源。Recovery 的这两种应答始终广播到请求源端口。其他 IAP 命令仍单播回源。
- **上位机联调**。跨子网发现限于同一广播域。上位机用同一个 UDP 套接字绑定 `0.0.0.0`，发往 `255.255.255.255:10011` 并接收应答。发现后单播通信仍需双方路由可达。通道只保存最近一次收包的来源和广播标记，排队期间可能被后续报文覆盖，联调时按一问一答发送。

### 2.2 LDI UDP 搜索（21H/12H）

- LDI 协议 bind UDP 通道用于「创迪发现口」搜索/应答（`app_udp.c` 注释：同端口 10011 承载 LDI 21H/12H 搜索与 IAP 升级，按帧头分流）。**注意区分两个端口语义**：此处 10011 指 LDI 搜索/上报使用的 UDP 传输端口；12H 应答与 IAP 0x01 上报内容中的 `port` 字段是设备「配置功能端口」（TCP 业务口 9528，见 doc/07 §12 ④）。LDI probe 首字节 `0xFF` 快拒 + STX `0xFF 0xFF` + CRC16-XMODEM（`ldi_probe_frame`）。
- **12H 应答发送顺序（2026-08-21）**：广播为主（`app_udp_broadcast` 先发，复用常驻 conn 不占 netconn 池）、回源为辅（`channel_send_gen` 携带 `g_ldi.rsp_gen` 后发、失败静默）——回源依赖通道级 src 快照，多协议交错下可能发错目标，广播是可靠路径。

### 2.3 UDP 通道实现要点（新协议发包侧）

- 常规 UDP 单播由 `udp_ch_send` 按本实例最近的 `src_ip/src_port` 发送。`channel_send_gen` 可核对通道代次，无法定位同一代次内的不同发包者。
- **⚠️ 应答负载必须是 SRAM 持久缓冲，绝不能是函数栈数组**（2026-11-17 青海实测踩坑，网口直接打死）：
  1. `udp_ch_send` 走 `netbuf_ref()`，**只登记指针、不拷贝数据**；
  2. `pl_eth.c` 的 `low_level_output()` 是**零拷贝**，直接把 `pbuf->payload` 填进 ETH DMA 发送描述符；
  3. 协议任务栈由 `PL_TASK_STATIC_STORAGE()` 放在 **CCMRAM（0x10000000）**，而 **CCM 不可被 ETH DMA 访问**。

  三者叠加 → DMA 去读 CCM 地址 → 总线错误、ETH DMA 停摆 → **ping 立刻不通，直到看门狗约 33s 复位**。
  现象极具迷惑性：不是"发不出去/回包丢"，而是**整条网口死掉**。

  正确写法：静态数组 / `g_xxx.tx_buf` 之类的持久缓冲（LDI/IAP/CQ 现状即如此）。
  串口不受影响——`pl_uart` 是同步拷贝进 DMA 缓冲，不经零拷贝路径。
  **2026-11-17 全仓核查并已全部修正**（原为栈数组、现已改静态）：
  `GuiZhou_Overload::_gz_ol_send_frame`、`ChongQing::_cq_exec_bin_search`、
  `SiChuang_Overload::_sc_ol_send_reply`、`YunNan_Overload::_yn_ol_send_frame`。

  **运行期兜底**：`app_udp.c` 的 `udp_payload_dma_reachable()` 在 4 个 `netbuf_ref` 出口
  （10011 / CQ / GZOL / 广播）拒绝落在 `[_sccmram, _eccmram)` 的缓冲，并累加
  `g_udp_ccm_reject_cnt`（调试器 Watch 读，恒为 0 才正常）。它只兜底，不替代正确写法。
- **10011 端口语义**：该口是 STD 统一「发现口」+ IAP 升级口 + 地区协议（GZ_OL）兼容业务口。
  同口新增协议要逐一核查探测链。IAP 以 `5A`、贵州治超以 `54` 开头。LDI 与重庆二进制同为 `FF FF`，LDI 对 `data_len == 2` 返回 FAKE，重庆精确匹配两种 12 B 请求。
  青海与重庆 JSON 同以 `{` 开头。重庆按括号深度判定，可能先认领青海帧，不能假定首字节互斥。应核对实际注册顺序并做同口回归。联调目标取固件实际监听口（GZ_OL 先例见 doc/14 §11）。
- **第二条/第 N 条 UDP 实例范式（2026-09-14 起两个先例：`CH_ID_UDP_CQ`、`CH_ID_UDP_GZOL`）**：
  当协议需要**自己的服务口**（可配置或与既有口不同）时，在 `app_udp.c` **镜像实例**
  （`udp_xxx_task` + `udp_xxx_connect_task` + 私有 `_xxx_ch_send` + 模板 + 通道级单例），
  而不是让多条协议挤同一口：
  1. 在 `app_dispatch.h` 扩展 `CH_ID_*` 和 `CH_ID_MAX`，在 `app_dispatch.c` 增加 weak 声明与 `s_slots` 条目。
  2. 明确端口来源、无效值回退及冲突策略。GZ_OL 与 10011 或 CQ 端口同号时跳过专用口绑定。
  3. 在 `app_boot.c` 中，网络配置生效后按 `app_dispatch_channel_has_proto` 启动。
  4. 协议模块提供对应 weak 槽，逐通道调用 `app_proto_register_channel` 并关联帧队列。
  5. 核算独立 RB、互斥量、通道对象、监听和接收任务、netconn 与 UDP PCB 的预算。
  6. 台账同步：doc/14（协议文档）、doc/PROJECT_MANUAL.md 通道映射、doc/05-01 通道矩阵、doc/06-04 占用账。
- **源地址快照是通道级单例（每实例一份）**：`udp_channel_t.src_ip`/`src_port` 每次收包覆盖，
  帧经队列排队期间若有其它客户端发包会覆盖快照 → 协议应答可能发往最后发包者。
  **多实例并存不串台**（收包帧的 `frame_msg_t.ch` 决定回源走哪个实例），但同一实例内多客户端
  并发仍不保证逐帧回源（一问一答/停等式协议不受影响；IAP/LDI 既有已知限制，2026-08-21 记录）。
- 通道生命周期：`udp_task` 建 netconn/bind/派生 `udp_connect_task`；断链时 `udp_channel_deinit` 置 `ops=nullptr`、`state=DOWN`、`conn=NULL`（2026-08-21 补）、`app_channel_register(CH_ID_UDP, nullptr)`。协议层不要持有裸 `channel_t *` 跨断链使用——`channel_send` 对 `ops==nullptr` 有守卫（`app_dispatch.c`），但状态判断应像 LDI 那样经 `app_channel_get(CH_ID_*)` 每次现查。

## 3. TCP 范例（LDI 双通道）

- LDI、云南治超和云南信息提示屏模块（`ProtocolParser_YunNan_Infor`）均为 TCP 两端分别提供槽和注册 mask。重庆只在两个 UDP 通道探测。云南两个模块同用 `{` 帧头，量产由同名守卫互斥，开发构建豁免守卫时须核对命令和长度判定，跨通道隔离无法消除同通道歧义。
- `tcp_client_task` 一个任务负责远端快照、非阻塞连接、接收、拆连、重试。远端 IP 全零或端口为零时不建连接，每秒复查。`app_tcp_client_set_remote` 在任务启动前保存配置，运行中更新配置并标记断链，握手后发布连接前再次检查。Server 串行处理 accept 与接收。
- 两端分别遍历 netbuf 各段。TCP 按可用空间分段入环，写不完时唤醒分发并让出 CPU，等待空间预算 100 ms。`app_channel_dispatch` 返回 false 就退出接收并拆连，不能截断后继续拼接。
- Server 与 Client 分别使用 `tcp_srv_tx_lock` 和 `tcp_cli_tx_lock`。回复用 `channel_send_gen(msg->ch, data, len, msg->link_gen)`，异步发送须连同代次保存。两端均在各自锁内再核对实例、代次、连接和状态，非阻塞短写共用整帧 5 s 预算，写不完整标记断链。接收退出后持本端锁注销通道、置 DOWN、清指针并关闭和删除连接，再进入下一轮。
- LDI 会话锚点记录通道 ID、实例和 `sess_gen`。定时任务遇到实例失效、非 UP 或代次变化会清锚点并回到 `UNINIT`，同地址重连也需重新认证。

## 4. LwIP 约束

- **广播依赖**：`lwipopts.h` 中 `LWIP_BROADCAST` 未定义，但 `IP_SOF_BROADCAST=1` + `IP_SOF_BROADCAST_RECV=1` 已生效（IAP 升级依赖，见 doc/PROJECT_MANUAL.md「LwIP 配置要点」）；`MEMP_NUM_NETCONN=8`/`MEMP_NUM_UDP_PCB=8`（2026-08-21 覆盖，修复池满广播丢包；2026-09-14 重核：常驻 netconn **5** = UDP 10011 + UDP 20103 + UDP `net_cfg.port`(GZ_OL) + TCP listener + TCP client，叠加已连接客户端 6、广播回退临时 conn 峰值 **8 = 池容量**；UDP_PCB 常驻 3/8）。代码侧广播：`udp_task`/`udp_cq_task`/`udp_gzol_task` 建常驻 conn 时 `ip_set_option(conn->pcb.udp, SOF_BROADCAST)`（**该选项同时是收广播帧的前提**：`IP_SOF_BROADCAST_RECV=1` 下未置位的 pcb 收不到广播目的帧）；`app_udp_broadcast`/`app_udp_cq_broadcast` **复用常驻通道 conn**（`app_channel_get` 回验 + conn 非空）`netconn_sendto` 255.255.255.255，常驻未就绪回退临时 conn。新协议需要广播时调用 `app_udp_broadcast`（10011 口）或 `app_udp_cq_broadcast`（20103 口），勿自行 `netconn_new` 临时 conn（GZ_OL 专用口暂无 broadcast 封装，如需按其口径广播，参照 `app_udp_cq_broadcast` 增设）。
- **`pl_net_adapt.h` 禁止在任何 .h 中引用**（doc/PROJECT_MANUAL.md 架构约束）：LwIP 类型（`struct netconn`、`ip_addr_t` 等）不得泄漏进协议头文件。协议 .c 需要 LwIP API 时只 include `pl_net.h`/`pl_net_adapt.h` 于 .c 内。
- **IP 类型隔离先例**：`udp_channel_t.src_ip` 用 `uint8_t[4]` 字节数组而非 `ip_addr_t`（`app_udp.c:160-164`），避免 Application 层暴露 middleware 类型。新协议存储对端地址照此办理。

## 5. 网络协议与串口协议混合规则

- **按槽绑定**：协议只探测已绑定的逻辑通道。同一协议可同时绑网口和串口（如青海绑 RS485+RS232+`CH_ID_UDP`（10011），LDI 绑三网口逻辑通道）——每通道一个 mask，probe 对 `ch` 参数通常不区分（除应答回源）。
- **同槽链式 probe**：UDP 10011 上 IAP/LDI 靠首字节（0x5A vs 0xFF）共存；RS485 上多地区协议靠帧头/第二字节共存（见 `02 §4`）。跨槽协议永远不存在 probe 竞争。
- **禁绑**：`CH_ID_RS232_1` 对任何协议（含网络协议）禁绑。
- 混合部署时，最大整帧须同时满足各接收槽可用容量和 `FRAME_DATA_MAX_LEN`（1044 B）。队列单项按 `sizeof(frame_msg_t) + 最大整帧字节数` 计算，深度按突发量与消费速度选择。