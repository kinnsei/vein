# Vein

极简高稳原生桌面代理客户端：CLI 内核 + 原生菜单栏 UI，实现语言为 [Blood](https://blood-lang.org/)。

产品需求见 `docs/vein-prd.md`（PRD v1.0），Phase 0 技术验证结论见 `docs/phase0-findings.md`。

## 目录

```text
vein/
├── cmd/vein/            # CLI 入口（vein run / vein check）
├── config/              # 配置 Schema、Refinement Types、原子热重载
├── control/             # CLI 内核与桌面 UI 的运行时快照/命令协议
├── inbound/
│   ├── mixed/           # 单端口 HTTP / HTTPS CONNECT / SOCKS5 (TCP+UDP)
│   ├── sysproxy/        # macOS / Linux 系统代理托管与退出还原
│   └── tun/             # [P1] 轻量 TUN 与 Fake-IP
├── outbound/
│   ├── transport/       # TlsTransport / QuicTransport 效应抽象层
│   ├── anytls/          # AnyTLS 协议、Padding、会话池、UoT
│   ├── hysteria2/       # Hysteria2、Brutal、Datagram、端口跳跃
│   └── builtin/         # DIRECT / REJECT
├── router/              # 规则匹配、CN GeoIP、防污染 DNS 与缓存
├── resilience/          # 策略组、SysEvent、自愈流水线、看门狗
├── verify/              # verify.spec 模型检查与 std.Tape 属性测试
├── ui/                  # 基于 pkg/ui + Harmo Blood Edition 的极简菜单栏客户端
├── spikes/              # Phase 0 技术验证探针
├── scripts/             # CI、互操作测试（sing-box）
└── docs/                # PRD、Phase 0 结论
```

## 开发环境

- Blood 0.0.26（`workspace.blood` 已固定 `toolchain: "0.0.26"`）
- Linux x86-64：glibc 2.27+、Clang 16+
- Linux 原生 GUI：Clang 19+、Vulkan 驱动（无 GPU 可用 Mesa lavapipe）、wgpu-native v29、`Noto Sans CJK SC`（`fonts-noto-cjk`）以及 Wayland/XCB/xkbcommon/FreeType/HarfBuzz/Fontconfig 开发包
- `pkg/quic` 需要 libngtcp2 ≥ 1.16 与 OpenSSL ≥ 3.5（`SSL_set_quic_tls_cbs`）
- Hysteria2 的 Brutal 拥塞控制需要打过补丁的 ngtcp2（见 `docs/ngtcp2-brutal.md`，补丁在 `scripts/patches/ngtcp2-brutal.patch`）
- 互操作测试需要 Docker（sing-box 参考服务端）

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood check
blood test
blood lint
blood build vein.ui.main -o ./vein-ui
```

## 当前状态

Phase 0 已完成（Go）：Blood 0.0.23 工具链、TLS 通道、Hysteria2 认证与 TCP 代理、SysEvent 原型、验证护栏均已验证。结论与复现步骤见 `docs/phase0-findings.md`。

M1 已完成：`config`（Refinement Types、语义校验、原子热重载）、`outbound/transport`（`TlsTransport` 效应接口 + Native provider）、`outbound/anytls`（帧编解码、Padding、会话池、UoT v2）、`inbound/mixed`（HTTP CONNECT / 普通代理、SOCKS5 CONNECT + UDP ASSOCIATE）、`router`（规则匹配、CN GeoIP、UDP/DoH/DoQ DNS + 远端解析分流 + LRU/乐观缓存）、`outbound/builtin`（DIRECT / REJECT）、`verify`（会话池模型检查、解析器/帧解码属性测试、配置边界测试）与 CLI（`vein run -c`、`vein check -c`、日志、信号处理、热重载）。

M2 已完成：`outbound/hysteria2`（QUIC + HTTP/3 认证握手、Brutal 拥塞控制、Datagram UDP 转发与分片/MTU、Salamander 混淆、端口跳跃）、`outbound/transport` 的 `QuicTransport` 效应接口与 Native provider、`resilience`（`select` / `url-test`（`race_ok` 竞速 + `tolerance_ms` 容差）/ `fallback` 策略组、`SysEvent` 效应、Linux netlink 原生 provider 与轮询兜底、自愈流水线、死连接看门狗）、`verify`（故障转移状态机模型检查、虚拟时钟 + `std.sim` 弱网确定性回归）以及互操作验收（Hy2 阻断后 3 秒内切 AnyTLS、唤醒自愈后 2 秒内恢复）。

M3 已完成：`inbound/sysproxy`（macOS `networksetup`、Linux GNOME `gsettings` / KDE `kwriteconfig` / 环境变量文件后端、状态文件 + 启动崩溃恢复、`SIGINT`/`SIGTERM` 立即还原）、`ui`（基于 `pkg/ui` 的 4 状态图标 + 4 区块菜单 popover，PRD 工具区含重载配置/打开配置文件/复制终端代理环境变量命令/退出；`ui.app.Runner` 定时轮询 `~/.config/vein/snapshot.json`，通过 `command.json` 驱动内核切换代理/系统代理、模式、节点、测速、重载与退出；macOS `NSStatusItem` 托盘 shim `ui/tray_macos.m` 支持图标/标题更新和点击激活窗口，Linux `StatusNotifierItem` shim `ui/tray_linux.c` 通过系统 `libdbus-1` 动态加载提供图标/标题/点击事件，`TrayIcon.Native/Null/Fake` provider）、P1 TUN/Fake-IP 评估（`docs/tun-fakeip-evaluation.md`）与纯 Fake-IP 分配器（`inbound/tun`，含单测）、NFR 验收脚本（`scripts/nfr.sh`）与结果（`docs/nfr-results.md`）。CI 已增加 `macos-check`（`macos-14`）job 编译验证原生 shim 并运行可移植测试；macOS 真机 `networksetup`/`NSStatusItem` 验收、Linux 真实桌面会话的窗口/托盘宿主验收与 72 小时长稳仍需用户环境执行。

本地运行：

```sh
blood build vein.cli.main -o ./vein
./vein check -c config.json
./vein run -c config.json
# 系统代理托管（macOS networksetup / Linux GNOME/KDE / 环境变量文件）
./vein sysproxy on -c config.json
./vein sysproxy status
./vein sysproxy off
./vein run -c config.json --sysproxy   # 退出时自动还原
# Linux 透明代理（需 root/CAP_NET_ADMIN；Fake-IP DNS + 透明 TCP/UDP）
sudo ./vein run -c config.json --transparent
# 菜单栏 UI（macOS NSStatusItem / Linux StatusNotifierItem 托盘）
blood build vein.ui.main -o ./vein-ui
./vein-ui
# NFR 测量（默认静置 5 分钟；--soak-seconds 259200 为 72 小时长稳）
scripts/nfr.sh --out docs/nfr-results.md
# Linux netlink SysEvent 验证（unshare 用户+网络命名空间，无需宿主机 root）
scripts/sysevent-netlink-test.sh
```

互操作验收（需 Docker，启动 sing-box Hysteria2 / AnyTLS / Salamander 参考服务端、端口跳跃转发器与本地 HTTPS DoH 服务端）：

```sh
scripts/interop/run-fixtures.sh &
blood test --tag interop
```

M3 之后的 P1 迭代：已完成 Linux/macOS TUN 设备 FFI shim、Fake-IP DNS 应答与策略路由 spike（`inbound/tun`、`spikes/tun_probe`），Linux 透明代理 TCP 数据面（`inbound/transparent`、`spikes/transparent_probe`）以及 CLI 集成 `vein run --transparent`（Fake-IP DNS + 透明 TCP + 代理域名 bypass + `SIGINT`/`SIGTERM` 规则还原，见 `docs/tun-fakeip-evaluation.md`）；透明 UDP 数据面已接入（`/proc/net/nf_conntrack` 还原原始目的地址并缓存 30 秒，CLI 使用 256 条 flow 表 + 每 flow 独立 worker，`Outbound.serve_udp` 为 DIRECT / AnyTLS UoT v2 / Hysteria2 datagram 提供会话式 UDP，Hysteria2 连接池支持顺序 TCP/UDP 复用，AnyTLS 帧解码/编码复用、UoT 前缀直写、AnyTLS / Hysteria2 UDP 会话多路复用（同一代理的多个 UDP flow 分别共享一条 TLS / QUIC 会话，8 关联 callgrind 每包约 -41% / -40%）、SOCKS5 UDP reply worker 原生线程、每关联 raw poller 线程与 AnyTLS TLS 读取 raw poller 线程（`Libc.poll` 小批量等待）进一步降低每包指令数，见 `docs/tun-fakeip-evaluation.md`）；缺口收敛 Phase 1 已完成 Hysteria2 多段端口跳跃、QUIC datagram 上限修复（3000 字节 UDP 分片）、Hy2/AnyTLS UDP mux 空闲超时/关闭重连/flow 结束重入/watchdog 空闲会话清理、mixed SOCKS5 UDP 多 flow job 配对竞态修复，以及 `scripts/udp-mux-stress.py` 的 Hy2/AnyTLS 各 1000 flow 压测（5 批 × 200 并发，全部成功；Hy2 关闭后 FD 11，空闲后回到 8；AnyTLS 关闭后 FD 10）。受 Blood 4 vCPU 阻塞 carrier 上限 254 限制，真 1000 并发 flow 需后续共享事件循环/异步化，本轮按 5 批 × 200 并发验证；最终 64 关联 30s CPU 212 ticks（基线 227–233）、18560/18560 成功、线程 142、FD 13、RSS 20.1 MB，测试 149/149 + 31/31、lint 0。缺口收敛 Phase 2 已完成 AnyTLS/Hysteria2 TCP 会话多路复用：新增 `outbound/anytls/tcp_mux.blood`（共享 TLS `Session`、stream_id 分发、128 KiB 背压高水位、半关闭/超时/空闲清理、TLS 读取合并）与 `outbound/hysteria2/tcp_mux.blood`（共享 `QuicConn`、多 bidi stream、会话失效重连、空闲清理），`SessionPool`/`Hy2Pool` 持有并在 `close_pool` 关闭 `tcp_mux`，dispatch watchdog 同步清理空闲 TCP mux；新增并发/顺序复用/重连/背压/超时互操作测试与 `scripts/tcp-mux-bench.py`（8/64 并发 echo flow）。64 flow × 10s 对比 `04a0705`：AnyTLS CPU 292→256 ticks（-12.3%）、峰值 FD 201→74、线程 142→78、建连 231→105 ms，吞吐 3,015→2,774 msg/s（-8.0%）；Hy2 CPU 623→530 ticks（-14.9%）、吞吐 2,719→2,944 msg/s（+8.2%）、峰值 FD 265→75、RSS 22.42→15.85 MB（-29.3%）、建连 220→112 ms；callgrind 2 flow × 200 echo：AnyTLS 28.94M→14.45M Ir（-50.1%），Hy2 56.25M→39.45M Ir（-29.9%）；测试 149/149 + 35/35、lint 0。AnyTLS TCP mux 后续优化将 TLS 与 client 读写收敛为每 mux 单 reader 线程事件循环（flow 仅等待终态 channel，reader 负责非阻塞读写、可写兴趣/背压恢复与尾帧续读），64 flow × 10s 吞吐 2,787→3,113 msg/s（+11.7%）、CPU 270→135 ticks（-50.0%），8 flow CPU 45→23 ticks（-48.9%），峰值线程/FD 各 +1（reader 线程与 epoll fd，`close_pool` 回收）；测试 149/149 + 35/35、lint 0。`router` 的 DNS 解析已通过 `DnsTransport` 效应接口支持 UDP / DoH / DoQ，`outbound/dns` 提供 `DnsTransport.Native`（DoH HTTP/1.1 POST 与 DoQ RFC 9250，支持自定义 CA）；Phase 3 TUN spike 已复跑验证 TUN 创建、Fake-IP 路由、DNS/UDP 收发与 `SIGTERM` 退出清理（`scripts/tun-spike.sh`）；完整 TUN TCP 仍需用户态 TCP/IP 栈，Linux P1 继续使用 `--transparent`，不落地半成品 `--tun`，完整 TUN TCP 栈与 macOS TUN 单独评估/暂缓；真实 Mac 上的 `networksetup`/`NSStatusItem` 验收与 72 小时长稳测试仍暂缓。

共享 UDP flow 事件循环（2026-12-29）：`outbound/api` 新增 `udp_flow_open/send/closed/close`，`Outbound.Dispatch` 为每个 `DispatchState` 启动一个 raw hub 线程与持久 poller，统一驱动 direct UDP fd、AnyTLS/Hy2 mux 组轮询、FIFO 发送队列、超时与关闭清理；`inbound/mixed` 的 SOCKS5 UDP ASSOCIATE 不再为每条 flow 启动 `fork` 任务，而是注册到共享 hub 并通过 `udp_flow_closed` 回收，AnyTLS/Hy2 同一代理的 flow 共享 mux 会话。`scripts/udp-mux-stress.py` 真并发压测：AnyTLS 20 关联 × 50 flow = 1000/1000 成功（0 错误，open 67.1 ms / traffic 170.4 ms，最大 RSS 8.08 MB、线程 76、FD 73，关闭后线程 36 / FD 13）；Hy2 20 × 50 = 1000/1000（0 错误，open 81.3 ms / traffic 607.9 ms，最大 RSS 12.30 MB、线程 75、FD 73，关闭后线程 35 / FD 13）；AnyTLS 20 × 64 = 1280/1280（open 10.1 ms / traffic 108.0 ms，RSS 8.65 MB）；Hy2 20 × 50 × 3 批 = 3000/3000（0 错误，最大 RSS 16.33 MB，关闭后 FD 13）。Hy2 在 >128 flow 时对共享 hub 每轮限 2 个 datagram 并在发送队列背压时回退队列，避免突发打满 QUIC datagram 队列；`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 150/150、`blood test --tag interop` 36/36。旧 `Outbound.serve_udp` 保留供旧测试与兼容路径使用；CLI `--transparent` 透明 UDP 已迁移到共享 hub（见下段）。

透明 UDP 共享 hub 迁移（2026-12-29）：CLI `--transparent` 不再为每条 UDP flow 启动 `fork` worker，改为固定 8 个 opener worker（`UdpOpenJob`/`UdpOpenResult`，负责 DNS 路由与 `Outbound.udp_flow_open`）加共享 hub；主循环按 `UdpFlowKey` 维护最多 1024 条 flow（direct 内联 + hub flow），待打开 flow 用有界 `VecDeque` 缓存首包并在 handle 就绪后按序 `udp_flow_send`，每秒通过 `udp_flow_closed` 与 30s 超时回收 flow，并修复 direct/hub flow 过期清理后的索引重建顺序。DIRECT 且 IP/缓存命中的快速路径保留内联 UDP fd；代理与域名目标走共享 hub（AnyTLS/Hy2 复用 mux 会话）。netns 验证：`scripts/transparent-soak.sh --flows 200 --idle-seconds 35` 200/200，FD 214 → 空闲 35s 后 14（基线 14）、RSS 6.78 MB；透明 AnyTLS 200 flow 对比旧路径线程 218 → 24、RSS 15.0 MB → 约 7.3–7.9 MB；AnyTLS/Hy2 各 1000 并发 flow 均 1000/1000 成功、线程 24/23、FD 17，200 Hy2 空闲 35s 后无 per-flow FD 泄漏（保留 3 个空闲 QUIC 连接 fd）；2.2s sweep 后同一 flow 继续收发与域名目标（localhost）经代理均验证通过。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 150/150、`blood test --tag interop` 36/36。

透明 UDP 突发批量 conntrack 与接收缓冲优化（2026-12-29）：CLI 主循环对缓存未命中的新 flow 按最多 128 个包批量收集，调用新增的 `udp_original_dst_batch`（C shim 一次读取 `/proc/net/nf_conntrack`，用手写 IPv4/端口解析与开放寻址哈希表匹配全部查询，未命中返回哨兵值），再按原顺序回放；缓存命中的已建立 flow 仍走零拷贝快速路径。`open_transparent_sockets` 为透明 UDP socket 设置 4 MiB `SO_RCVBUFFORCE`（无权限时回退 `SO_RCVBUF`），DNS UDP 设置 256 KiB，消除单 socket 接收缓冲对 1000 flow 突发的限制。Hy2 hub 在 >128 flow 时每轮预算从 4 调整为 2 个 datagram，稳定 1000 并发突发。netns 最终验证（`/tmp/vein-batch3`）：透明 AnyTLS 1000 flow 无 pacing 突发 1000/1000（205–247 ms，线程 24、FD 18、RSS 8.7 MB）；透明 Hy2 1000 flow 无 pacing 突发 1000/1000（726–738 ms，线程 23、FD 17、RSS 12.9–13.7 MB）；`scripts/transparent-soak.sh --flows 1000 --idle-seconds 35` 1000/1000，FD 1014 → 空闲 35s 后 14（基线 14）、RSS 7.28 MB；2.2s sweep 后同 flow 继续收发与域名目标均通过；`scripts/udp-mux-stress.py` Hy2 3 批 × 1000 = 3000/3000。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 150/150、`blood test --tag interop` 36/36。

GUI 内核联动（2026-12-30）：新增 `vein.control`（`snapshot.json` / `command.json` / `ack.json` 原子文件协议），CLI `vein run` 每 250ms 发布运行态快照（配置路径、端口、模式、策略组/节点健康与延迟、活跃连接数、系统代理状态、不安全代理告警与错误信息）并轮询控制命令；支持 `toggle_proxy`（联动系统代理并在关闭时暂停新入站）、`set_mode`、`select_node`、`speed_test`、`reload_config`、`quit`。UI 使用 `ui.app.Runner` + 250ms 定时刷新真实快照，补齐工具区四个动作（打开配置通过 `open`/`xdg-open`，复制环境变量命令通过 `pbcopy`/`wl-copy`/`xclip`/`xsel` 尽力而为），并修复 macOS 托盘点击激活窗口。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 158/158、`blood test --tag interop` 36/36；本地 CLI 控制通道端到端验证通过（快照、模式、节点、测速、系统代理 env 开关、重载、退出与快照清理）；当时环境缺少 XCB/Wayland 开发头导致 `vein-ui` 无法打开窗口；本轮已补齐依赖并完成原生窗口运行验证（见下段），真实 GNOME/KDE 桌面会话中的窗口宿主与托盘验收仍需用户环境。

剩余缺口收敛（2026-12-30）：1）上下行流量统计：AnyTLS/Hysteria2 TCP mux 与 UDP mux、`builtin` 直连 TCP、dispatch UDP hub 与 mixed SOCKS5 UDP 内联直连路径（经 `Outbound.record_traffic`）统一累计字节数；`DispatchState.traffic_totals` 合并原子累计与当前池计数，`reload` 将旧池统计累加进原子计数保持单调；CLI 按实际快照间隔计算 `up_bps`/`down_bps` 写入快照，移除 UDP 上行重复计数。2）`fallback`/`url-test` 手动选节点：`GroupRuntime.manual` 在健康时保持选择并优先路由，watchdog 仅探测手动节点且不覆盖，节点失健康或流量失败时自动清除并回退到策略组选择。3）Linux 托盘后端：`ui/tray_linux.c` 实现 StatusNotifierItem（`RegisterStatusNotifierItem`、`Properties.Get/GetAll`、`Activate` 点击、`NewIcon/NewTitle` 信号、`IconName` 四状态），通过 `dlopen("libdbus-1.so.3")` 动态加载，无 D-Bus 会话时优雅返回 false；`TrayIcon.Native` 在 macOS/Linux 启用。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 161/161、`blood test --tag interop` 36/36；CLI 端到端验证 TCP 流量速率非零、SOCKS5 UDP echo 上下行速率比 0.99（无双计）、`reload_config` 后 generation 递增且流量继续统计、退出清理快照；Linux 托盘 shim 在私有 D-Bus 会话验证注册、属性读取、图标/标题与 `Activate` 点击，且无会话总线时降级。原生窗口已在 Xvfb 中完成视觉与联动验证（见下段）；真实 GNOME/KDE 桌面会话中的托盘宿主验收仍需桌面环境。

Linux 原生窗口验证（2026-12-30）：在工作区补齐 Clang 19、XCB/Wayland/xkbcommon/FreeType/HarfBuzz/Fontconfig 开发包、Vulkan lavapipe、wgpu-native v29 与 `Noto Sans CJK SC` 后，通过 `scripts/linux-gui-cc.sh` 构建并运行 `vein.ui.main`。修复 Linux 中文 tofu：为 `ui.FACE_USER` / `ui.FACE_USER + 1` 注册 `Noto Sans CJK SC` 常规与粗体 face，并将文本/按钮样式切到对应 slot（其他平台保持系统 face）；窗口主体改为 `v.scroll`，避免连接态节点/工具项超出 600px 时截断“退出”。Xvfb + 真实 CLI 端到端验证：窗口显示策略组 `Auto (select)`、节点 `DIRECT`/`REJECT`、延迟与实时流量（连续下载时显示上行 123 KB/s、下行 126 MB/s）；点击模式 Global、节点 REJECT/DIRECT、重载配置均写入 `command.json` 并由内核确认（ack 与快照 mode/current/generation 更新）；滚轮滚动后点击退出，UI 关闭、CLI 记录 `vein stopped` 并清理 snapshot。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 162/162、`blood test --tag interop` 36/36。真实 GNOME/KDE 桌面会话中的窗口装饰/焦点与 StatusNotifierItem 宿主托盘验收仍需用户环境。

Linux 托盘联动验证（2026-12-30）：`ui/vein_ui.blood` 处理 `TrayIcon.poll_click()` 并切换窗口 `visible` 状态（经 `WindowSpec.Standard.visible`，保留窗口实例与定时刷新）；`ui/tray_linux.c` 对 `set_icon`/`set_title` 去重，避免 250ms 刷新重复发送 `NewIcon`/`NewTitle`。在私有 D-Bus 会话中启动最小 `org.kde.StatusNotifierWatcher`、真实 CLI 与原生 UI 验证：StatusNotifierItem 成功注册，属性 `Title=Vein · Rule`、`IconName=network-vpn`；空闲 1 秒无重复信号；调用 `Activate` 两次分别将 X11 窗口映射状态切到 `IsUnMapped` 与 `IsViewable`；UI 点击切换 Global 后快照 mode 更新，托盘属性变为 `Vein · Global` / `network-workgroup`；滚轮滚动点击退出后 UI 关闭、CLI 记录 `vein stopped` 并清理 snapshot。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 163/163、`blood test --tag interop` 36/36。真实 GNOME/KDE 面板宿主中的托盘渲染与布局仍需用户环境。

离线 CN GeoIP 文件（2026-12-30）：`config` 新增可选 `geoip_file`（CIDR 行文件，支持 `#` 注释），未配置时使用内置 `CN_SEED`；`router` 新增 `GeoipTable.from_file`、`RouteTable.new_with_geo` / `update_with_geo`，`ConfigStore` 在打开/热重载时与配置一起原子校验并加载 GeoIP 文件，非法或缺失文件使 `vein check`/启动报 `InvalidGeoip`，热重载失败保留旧配置与旧 GeoIP 表。新增 `scripts/gen-geoip-cn.sh`，从 APNIC delegated stats 生成 CN IPv4 CIDR 列表（实测 5497 条 CIDR）。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 168/168、`blood test --tag interop` 36/36；CLI 端到端验证 `geoip_file` 命中 127.0.0.0/8 走 DIRECT，替换文件排除 127/8 后重载改走 REJECT，写入非法文件重载失败并保持旧路由，恢复文件重载后再次 DIRECT；`vein check` 对空 GeoIP 文件返回 `ConfigError.InvalidGeoip`。

系统代理状态机模型检查（2026-12-30）：新增 `verify/sysproxy_model.blood`，建模系统代理生命周期（Enable、EnableFailRestoreError、Crash、RecoverStale、ExitClean、ExitRestoreFail、Restart），用 `verify.spec` 证明不变量“系统代理已应用时必须存在可恢复状态文件”；植入“先应用后保存状态”“陈旧恢复不还原”“正常退出不还原”三个 bug 均被判定为 `Proof.Violated`。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 172/172、`blood test --tag interop` 36/36。

死连接看门狗（2026-12-30）：`config` 新增 `tcp_idle_timeout_sec`（1–86400，默认 300）与 `max_active_streams`（1–65536，默认 256），以 refinement types `IdleTimeoutSec`/`MaxActiveStreams` 校验；`resilience.WatchdogPolicy` 新增 `with_limits` 与 `can_admit`，CLI 启动/热重载同步更新看门狗配置。Mixed 与透明 TCP 入站在 accept 时按共享活跃计数做上限准入（超限连接立即关闭，快照 `active_connections` 同时统计两类入站），并将 30s 握手超时与转发空闲超时分离；`outbound/api.setup_timeout_ms` 将长空闲超时下的建连/握手预算限制在 30s，AnyTLS/Hysteria2 TCP mux 建流使用独立 setup 超时，Hy2 QUIC 空闲超时对齐 300s 并每 15s keepalive。DIRECT TCP 转发改为非阻塞读写事件循环（读/写兴趣动态切换、双向 128 KiB 有界缓冲、半关闭保留，仅在真实收发进展时刷新空闲计时，读写任一方向挂起都会按空闲超时回收）；Hysteria2 TCP 转发对客户端写入改为非阻塞有界缓冲并延迟半关闭，避免慢客户端阻塞 relay；AnyTLS TCP mux 清理 FIN 使用 30s 控制帧超时。新增 `outbound/api` setup 超时、`resilience` 准入、`inbound/mixed` 准入与 DIRECT 空闲/半关闭/写阻塞超时单测。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 177/177、`blood test --tag interop` 36/36；CLI 端到端验证（`tcp_idle_timeout_sec=1`、`max_active_streams=2`）启动日志、两条活跃连接时第三条立即关闭、快照活跃数 2→0、热重载将上限改为 1 后第二条被拒、空闲 1s 连接自动关闭（约 1s）、每 0.5s 一次活动持续 1.5s 不被误回收，以及默认配置日志输出 `idle=300s max_active=256`。

自愈流水线 QUIC/TLS 会话清理（2026-12-30）：`Hy2Pool.close_mux_sessions` 通过 `tcp_mux_close_sessions` / `udp_mux_close_sessions` 主动摘除并关闭共享 QUIC 会话、标记所有活跃 flow 为 closed 并清零空闲计时，保留 mux 结构使后续连接重新握手；`SessionPool.drain_idle` 在原有空闲会话池之外同时排空无活跃 flow 的 AnyTLS TCP/UDP mux 会话（`tcp_mux_drain_idle` / `mux_drain_idle`，重置 `raw_fd` 与 `tls_epoch`），避免唤醒后复用陈旧 TLS/QUIC 连接导致长时间卡顿。`dispatch.heal` 在排空空闲会话后调用 `close_mux_sessions`，再清空 DNS 缓存并重置策略组健康状态触发下一轮快速探测。新增 `hysteria2 interop: pool reset closes shared mux sessions and reconnects` 验证活跃 TCP/UDP flow 被标记关闭、会话数归零、重新注册后完成新握手并恢复收发，并在 AnyTLS TCP/UDP mux 互操作测试中验证 `drain_idle` 立即回收空闲共享会话。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 177/177、`blood test --tag interop` 37/37。

DNS 乐观缓存后台刷新（2026-12-30）：`RouteTable` 将 DNS 缓存与刷新状态拆分到共享句柄，`resolve_host`、`route` 与 `route_cached` 命中 Stale 条目时立即返回旧 IP，同时为每个 host 最多启动一个 256 KiB 栈的后台刷新线程（失败后 5s 退避，缓存清理/配置更新递增 generation 丢弃在途旧结果），成功后在锁内写回新 TTL；`route` 的 DIRECT/域名解析路径改为优先使用 Fresh/Stale 缓存而非每次重复 DNS，IP 规则命中的 Stale 刷新走 `remote_servers`，直连解析走 `dns_servers`。同步修复 dispatch 直连 UDP hub 下行流量计数顺序（先累计、发送失败回滚），消除测试中回复先于统计可见的竞态。新增 `optimistic cache returns stale immediately and refreshes in background`、`route and route_cached use cached answers and refresh stale entries`、`optimistic cache keeps stale answer when refresh fails`、`optimistic cache refreshes stale UDP DNS answer in background` 四个测试。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 181/181、`blood test --tag interop` 37/37；CLI 与 UI 构建通过。

GNOME/KDE 系统代理完整快照与恢复（2026-12-30）：`inbound/sysproxy` 在启用 GNOME 代理前通过 `gsettings get` 保存 `mode` 及 `http`/`https`/`socks` 的 `host`/`port` 原值，在启用 KDE 代理前通过 `kreadconfig5/6` 保存 `ProxyType`、`httpProxy`、`httpsProxy`、`socksProxy`、`NoProxyFor` 原值；`restore_commands` 按保存项逐键恢复（KDE 原值为空时用 `kwriteconfig --delete` 清除 Vein 写入的键），并兼容旧状态文件仅含 `mode`/`proxy_type` 的条目；启用命令失败回滚同样恢复完整快照。新增 GNOME 完整恢复、GNOME 失败回滚与 KDE 完整恢复测试。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 183/183、`blood test --tag interop` 37/37；CLI 与 UI 构建通过。真实 GNOME/KDE 桌面会话中的 `gsettings`/`kwriteconfig` 实际写入与还原仍需桌面环境验收。

系统代理启用保护与配置间隔校验（2026-12-30）：`inbound/sysproxy` 新增 `enable_checked`，启用前若发现旧状态文件且 owner 已退出则先还原旧快照再重新启用，若 owner 仍存活则返回 `SysProxyError.AlreadyEnabled` 拒绝覆盖；`vein sysproxy on`、`vein run --sysproxy` 与 UI 代理总开关均改用该路径，重复执行 `vein sysproxy on` 不再把 Vein 写入值误存为原始快照。`config` 校验拒绝 `proxy_groups[].interval_sec == 0` 以及代理的 `idle_session_check_sec`/`idle_session_timeout_sec`/`hop_interval_sec == 0`，避免看门狗每轮重复探测或空闲会话立即过期。UI 工具动作在 Xvfb 原生窗口中用 fake `xdg-open`/`xclip` 完成端到端验证：点击“打开配置文件”传入配置路径，点击“复制终端代理环境变量命令”以 `-selection clipboard` 写入包含当前 mixed 端口的 `export http_proxy=... https_proxy=... all_proxy=...` 文本；新增 `spawn_detached` stdin 投递测试。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 188/188、`blood test --tag interop` 37/37；CLI/UI 构建通过；CLI 端到端验证重复 `sysproxy on` 成功以及 live owner 场景返回 `AlreadyEnabled` 且状态文件不变。

macOS 系统代理绕过列表与禁用端点恢复（2026-12-30）：`inbound/sysproxy` 的 macOS 启用命令在每个网络服务上追加 `networksetup -setproxybypassdomains`，自动绕过 `localhost`、`127.0.0.1`、`::1`、`*.local`、`10.0.0.0/8`、`172.16.0.0/12`、`192.168.0.0/16`、`169.254/16`；启用前通过 `-getproxybypassdomains` 保存每个服务的原始绕过列表（空列表恢复为 `Empty`），并在恢复时先还原禁用代理服务原先保存的 host/port 再关闭代理状态，避免残留 Vein 写入的端点。新增解析、启用/恢复、失败回滚与禁用端点/空绕过列表测试。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 189/189、`blood test --tag interop` 37/37；CLI 与 UI 构建通过。真实 macOS 上的 `networksetup` 绕过列表写入/还原仍需 Mac 环境验收。

配置热重载监听端口/绑定地址联动（2026-12-30）：`vein run` 检测到 `mixed_port` 或 `bind_address` 变化时通过 `open_listener` 创建新的非阻塞监听 socket；成功则从 poller 注销并关闭旧监听、注册新监听并更新日志与快照端口；若系统代理已开启，先还原旧系统代理状态再用新端口重新启用（还原失败时保留旧状态并记录错误）；新监听绑定失败（如端口被占用）时保持旧监听、旧系统代理与旧快照端口不变，并在 `last_error` 记录失败原因，后续修正配置重载可恢复。`build_snapshot` 改为显式接收实际监听端口，避免重载失败时快照误报配置端口。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 190/190、`blood test --tag interop` 37/37；CLI 与 UI 构建通过；CLI 端到端验证 17901→17902 重载后旧端口关闭、新端口监听、快照与 `proxy.env` 同步更新，17903 被占用时保持 17902 监听与旧代理配置并写入错误，释放后重载 17904 恢复成功。

Harmo UI 引入（2026-12-31）：升级 Blood 工具链 0.0.23 → 0.0.26（Harmo v0.2.0 最低要求），同步 `.github/workflows/ci.yml`、`AGENTS.md`、`README.md`、`docs/phase0-findings.md` 与 `package.lock`，修复 0.0.26 兼容项（`ui.app.Size` → `ui.Size`、严格 `undeclared_dep` 依赖声明），并移除 0.0.26 已不需要的 `scripts/linux-gui-cc.sh` 编译器包装。`ui/package.blood` 以 git 依赖引入 `github:windrunner21/harmo-blood@v0.2.0` 的纯视图 `pkg/harmo`（MIT，lockfile 锁定，不引入 `harmo.app`），保留现有 `ui.app.Runner`、360×600 popover、托盘显隐与 250ms 刷新；UI 采用 Harmo Blood Edition tokens（slate + crimson）、SDF 图标、`switch`、`segmented`、`divider` 与 Harmo 按钮/几何样式。实测 Harmo 文本组件硬编码系统 face 槽在 Linux 上中文为 tofu，新增 `ui/vein_harmo.blood` CJK-safe 适配层：复用 Harmo tokens/图标/无文本组件，中文文本改用 `ui.FACE_USER` / `FACE_USER + 1` 注册的 `Noto Sans CJK SC`，不 fork Harmo。界面重排为固定状态/错误/不安全代理 banner + 可滚动主体：主控（代理开关 + Rule/Global/Direct 分段）、节点（策略组头/策略 badge、选中 check、名称与延迟健康 badge、一键测速、空态）、监控（紧凑 stat tiles）、工具（重载配置、打开配置+路径省略、复制 env、退出 destructive），并新增展示辅助与 360×600 headless 严格布局 lint 测试。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 192/192、`blood test --tag interop` 37/37、CLI/UI 构建通过；Xvfb + 真实 CLI E2E 验证模式切换、节点选择、代理开关、测速、重载、打开配置、复制 env、退出与截图中文无 tofu/截断；私有 D-Bus 会话托盘 E2E 验证 StatusNotifierItem 注册、`Activate` 切换窗口显隐与模式切换后标题/图标更新通过；真实 GNOME/KDE 面板宿主托盘与 macOS 真机交互仍需用户环境。详见 `docs/ui-harmo.md`。

健康探测 HTTPS 支持（2026-12-31）：`outbound/dispatch` 的 `parse_test_url` 现解析 scheme、host、port、path 与 query；`probe_member` 对 `https://` 测试地址通过 `TlsTransport` 在探测连接上完成 TLS 1.3 握手并发送 `GET <path>`（此前对默认 `https://www.gstatic.com/generate_204` 也发送明文 HTTP 到 443，导致健康探测必然失败），同时按 URL 生成 Host 头（含非默认端口）、处理 IPv6 authority 与剩余超时预算。新增 `parse_test_url` 单测与 interop `https probe completes a TLS request`（本地 TLS 服务器 + `std.sys.TlsRoots.Test`）。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 193/193、`blood test --tag interop` 38/38。

多地址连接回退（2027-01-01）：`outbound/builtin` 新增 `resolve_targets` 与 `connect_target`，`direct_serve_tcp_counted` 与 `outbound/anytls` 的 `open_session` 现在解析全部 A/AAAA 地址并依次尝试连接（非末位地址最多 1.5s，整体保持 5s 建连预算），修复域名首地址为不可达 IPv6 或服务仅监听 IPv4 时直接连接失败的问题（例如 `localhost` 先解析到 `::1` 而服务监听 `127.0.0.1`）；新增本地 IPv4 监听 + `localhost` 目标回退单测。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 195/195、`blood test --tag interop` 38/38。

UI 策略组切换（2027-01-01）：`ui/vein_ui.blood` 在存在多个策略组时于节点区显示 `当前/总数` 与 Harmo 图标按钮的上一个/下一个策略组切换条（中间显示当前组名截断与策略 badge），新增 `MenuAction.SelectGroup` 本地切换 `selected_group`（不写控制命令，250ms 快照刷新保持当前选择，节点选择命令携带所选组名）；单组时保留原策略组头。新增组切换/边界/回绕/快照保持/命令组名单测与多组长名称 360×600 严格布局 lint。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 198/198、`blood test --tag interop` 38/38、CLI/UI 构建通过；Xvfb + 真实 CLI 双策略组 E2E 验证 `1/2 Auto` 切换到 `2/2 Manual` 后节点列表更新，点击 DIRECT 写入 `Manual` 组命令并使快照 `Manual.current=DIRECT`。

QUIC 多地址回退（2027-01-01）：`outbound/transport/quic_transport.blood` 将 `resolve_server_ip` 改为 `resolve_server_ips` 解析全部 A/AAAA 地址，并将单次 QUIC 建连/握手抽为 `connect_attempt`；`QuicTransport.Native.connect` 依次尝试各地址（非末位最多 1.5s，整体不超过 `handshake_timeout_ms`，证书/配置不支持错误立即失败），握手循环同时检测已关闭 socket 以快速失败，修复 Hysteria2/DoQ 在双栈域名首地址不可达时连接失败；新增 `resolve_server_ips` 单测与 `hysteria2 interop: falls back to the next resolved server address`（`localhost` 首解析为 `::1`、sing-box 仅监听 IPv4 时回退到 `127.0.0.1`）。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 199/199、`blood test --tag interop` 39/39、CLI/UI 构建通过。

透明代理 fake-DNS 多地址 bypass（2027-01-01）：`inbound/tun` 新增 `build_dns_response_ips` 支持多 A 记录（`build_dns_response` 保留单地址包装）；`cmd/vein` 的 `resolve_proxy_bypass` 通过 `append_proxy_bypass` 收集代理域名全部 IPv4 并去重，`build_fake_dns_response` 对 bypass 域名返回全部 A 记录（60s TTL）而非仅首个；配置热重载通过 `merge_proxy_bypass` 按域名整体替换映射，并保留未出现在新解析结果中的旧条目（例如临时 DNS 失败），避免多地址更新遗漏。新增多 A 响应、bypass 收集/合并与 fake DNS 多地址单测。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 203/203、`blood test --tag interop` 39/39、CLI/UI 构建通过。

路由解析多地址匹配与直连回退（2027-01-02）：`router` 的 `RouteDecision` 新增 `resolved_ips`，`RouteTable` 新增 `resolve_hosts`；`plan_route`/`route`/`route_cached` 对缓存与 DNS 返回的全部 A/AAAA 地址逐一匹配规则并选取最小 `rule_index`，`IP-CIDR`/`GEOIP` 不再只看首个地址，DIRECT 决策携带全部已解析地址（`resolved_ip` 保留首个）。`outbound/api` 的 `TargetAddr` 新增 `Resolved { host, ips, port }` 与 `first_ip`，`outbound/builtin` 的 `resolve_targets`/`connect_target` 直接使用路由提供的全部地址并保留多地址建连回退（空列表回退系统 DNS），`inbound/mixed`、`inbound/transparent` 与 CLI 透明 UDP 直连路径改用 `Resolved`/`first_ip`；Hysteria2 `target_string` 同步支持 `Resolved`。新增多 A DNS fixture 下的 IP-CIDR/GEOIP 多地址匹配、`route_cached`/`resolve_hosts`、`Resolved` 解析与回退、API `first_ip`/SOCKS 编码及 mixed/transparent `build_connect` 单测。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 209/209、`blood test --tag interop` 39/39、CLI/UI 构建通过。

双栈 DNS 解析（2027-01-02）：`router` 的 DNS 解析改为依次查询 A 与 AAAA：`resolve_udp`/`resolve_secure`/`resolve_server` 接受 qtype，`resolve_once_servers` 在 A 成功或无记录时继续查询 AAAA，按最小 TTL 合并并去重全部 IPv4/IPv6 地址；A 遇到超时/传输/服务端错误时直接切换下一 DNS 服务器，仅对 `NoRecords` 继续尝试 AAAA；若 A 成功但 AAAA 瞬态失败，则保留 A 结果并继续尝试后续 DNS 服务器，全部失败时以 TTL 0 返回（下次查询立即刷新），避免不完整结果长期缓存。`IP-CIDR`/`IP-CIDR6`/`GEOIP` 规则与 DIRECT 目标现在可同时匹配并携带双栈地址，IPv6-only 域名无需回退系统 DNS 即可直连。新增 A/AAAA 双栈与 IPv6-only 解析测试、AAAA 失败回退/不完整缓存测试、AAAA 报文编解码测试，并更新 UDP/文件/DoH/DoQ fake 与乐观刷新测试以按 qtype 返回 NODATA 或记录。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 213/213、`blood test --tag interop` 39/39、CLI/UI 构建通过。

DNS 配置严格校验（2027-01-02）：`config` 的 `valid_dns_url` 改为复用 `router.parse_dns_url`，拒绝不支持的 `tcp://`、非 IP 的 `udp://` 主机、空主机、越界端口及其他畸形 DNS URL，避免 `vein check` 通过后运行时被静默丢弃并回退默认 DNS；`https://[::1]/dns-query` 等 IPv6 DoH URL 继续接受。新增无效 DNS URL 拒绝与 IPv6 DoH 校验测试。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 214/214、`blood test --tag interop` 39/39、CLI/UI 构建通过。

配置运行时资源校验（2027-01-02）：`router.parse_host_port` 公开并收紧（拒绝未加括号 IPv6、userinfo、首尾空白与括号残留），供 `config` 与 `dispatch.parse_test_url` 共用；`proxy_groups[].test_url` 在配置校验阶段要求 `http://`/`https://` 且 authority/端口合法（含 IPv6 bracket），拒绝 `ftp://`、空主机、非法端口、userinfo、未加括号 IPv6 与空白等；`ca_pem_path` 在 `load_config`、`ConfigStore.open/reload/maybe_reload` 中校验文件可读且非空，缺失/空文件返回 `InvalidProxy` 并在热重载失败时保留旧配置，避免运行时静默回退系统根证书。新增 test_url、CA PEM 加载/重载与 authority 解析测试。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 217/217、`blood test --tag interop` 39/39、CLI/UI 构建通过。

AnyTLS TLS 握手多地址回退（2027-01-02）：`outbound/anytls/session.blood` 将 `connect_server` 改为 `connect_tls_server`，对 `resolve_servers` 返回的每个地址在统一预算内依次执行 TCP 连接与 TLS 握手（非末位地址最多 1.5s，整体不超过 `setup_timeout_ms(5000 + timeout_ms)`，单次握手超时仍受 `timeout_ms` 限制）；任一地址 TLS 握手失败（Io/Timeout/Protocol/Certificate/Closed）会继续尝试下一地址并保留最终错误映射，配置级 `Unsupported`（如 `skip_cert_verify`）立即失败；修复首个可达地址 TLS 握手失败时不再尝试其余解析地址的问题。新增本地双栈监听单测验证两个地址均被尝试、Unsupported 快速失败，以及 interop 测试（`localhost` 首地址 `::1` 接受后立即关闭触发 TLS 失败，回退到 IPv4 sing-box AnyTLS 成功建连）。验证：`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 219/219、`blood test --tag interop` 40/40、CLI/UI 构建通过。
