# NFR 验收结果

测量环境：Linux x86_64 云工作区（Ubuntu 24.04，Blood 0.0.23），2026-12-27（本轮优化复测 2026-12-28）。  
复现命令：

```sh
scripts/nfr.sh --idle-seconds 300 --cold-runs 20 --conns 1000
```

## 实测结果（Linux 云工作区）

| 指标 | 目标 | 实测 | 结论 |
| :--- | :--- | :--- | :--- |
| 冷启动 P99（20 次） | < 200 ms | 5.9 ms（P50 5.6 ms） | 通过 |
| 空载 RSS（静置 300s） | < 20 MB | 5.66 MB（FD 7） | 通过 |
| 1000 活跃连接 RSS | < 80 MB | 6.98 MB（FD 1491，基线 FD 7） | 通过 |
| 连接关闭后 FD 收敛 | 回到基线 | 7（基线 7） | 通过 |
| 优雅退出 + 系统代理还原（空闲 / 活跃连接） | < 1000 ms 且 100% 还原 | 3.2 ms / 3.3 ms，还原 是 / 是 | 通过 |
| 透明 UDP flow 长稳采样（200 flow） | 空闲后 FD 收敛、无崩溃 | 200 flow 后 FD 211 → 35s 空闲后 FD 11（基线 11），RSS 6.20 MB → 6.64 MB，无崩溃；空闲后新 flow 正常回复 | 通过 |
| 透明 UDP 转发延迟 / 空闲 CPU（netns 基准） | P99 < 50 ms、空闲 CPU < 1% | 顺序 200 包 RTT avg 0.06–0.15 ms / P50 0.06–0.15 ms / P99 0.11–0.24 ms（最新一轮 avg 0.06 / P50 0.06 / P99 0.16）；空闲 CPU 0.2%（1 tick/5s）；1000 包突发收到 278–355（3.03s 超时，受 Python echo server 接收缓冲限制，直连 echo server 仅 471/1000） | 通过 |
| 透明 UDP 域名目标多 flow（netns 基准） | 缓存命中后走快速路径 | 首个 flow（DNS 缓存未命中，worker + waker）avg 0.23–0.25 ms / P50 0.20–0.22 ms / P99 1.47 ms；后续 4 个 flow avg 0.12–0.19 ms / P50 0.11–0.18 ms / P99 0.58–1.11 ms | 通过 |
| SOCKS5 UDP ASSOCIATE 并发 / 延迟 | 低 CPU、低延迟、FD 收敛 | 64 关联 × 10 pkt/s × 10s：CPU 4.5–5.4%（45–54 ticks/10s），6400/6400 成功；顺序 200 包 RTT avg 0.05–0.08 ms / P50 0.05–0.08 ms / P99 0.07–0.14 ms；关闭后 FD 回到基线 7 | 通过 |
| 代理 UDP（AnyTLS UoT v2）延迟 / 并发 CPU | 低延迟、低 CPU、FD 有界 | 顺序 200 包 RTT avg 0.19–0.24 ms / P50 0.17–0.21 ms / P99 0.24–0.38 ms（优化前 10.43 ms）；64 关联 × 10 pkt/s × 20s：CPU 8.35–9.95%（167–199 ticks/20s；同环境基线 9.55–10.25%，191–205 ticks/20s；最近 3 次中位数 193 vs 203 ticks，约 -5%），最近一次 12631 成功 / 0 错误（优化前 37.3%，上一轮 13.7–14.6%）；1 关联 5s：CPU 0.4%（2 ticks/5s）；64 关联关闭后 FD 32（基线 8 + 8 条空闲会话 × 3 fd） | 通过 |
| 代理 UDP（Hysteria2 datagram）延迟 / 并发 CPU | 低延迟、低 CPU、FD 有界 | 顺序 200 包 RTT avg 0.31–0.37 ms / P50 0.28–0.32 ms / P99 0.45–0.49 ms（优化前 avg 4.21 ms / P50 5.43 ms）；64 关联 × 10 pkt/s × 20s：CPU 12.9–14.05%（258–281 ticks/20s；同环境基线 13.75–15.4%，275–308 ticks/20s；最近 3 次中位数 266 vs 282 ticks，约 -5.7%），最近一次 12634 成功 / 0 错误（优化前 31.5%）；1 关联 5s：CPU 1.0%（5 ticks/5s）；64 关联关闭后 FD 8（基线 8） | 通过 |
| 互操作验收（自愈/切换 + 会话 UDP + DoH/DoQ） | 全绿 | 22/22 通过（`blood test --tag interop`） | 通过 |

说明：

- 空载 RSS 为进程启动并监听后静置 300 秒的 VmRSS；高并发为 1000 条空闲 TCP 连接到 Mixed 端口后的 VmRSS。
- 冷启动从进程 spawn 计时到 Mixed 端口可建立 TCP 连接；20 次取 P99。
- 优雅退出测量从发送 SIGTERM 到进程退出并确认 `~/.config/vein/proxy.env` 与 `sysproxy-state.json` 已清理；活跃连接场景保持一条半开 CONNECT 连接。
- 透明 UDP flow 长稳采样在 netns 中运行 `vein run --transparent`，200 个独立客户端端口各发送 1 个 UDP datagram 到 Fake-IP 目标；35 秒空闲后每 flow worker 的 UDP socket 与 poller 全部释放，FD 回到基线；随后新 flow 仍可正常转发。复现命令：`scripts/transparent-soak.sh --flows 200 --idle-seconds 35`（72 小时长稳可加 `--soak-seconds 259200`）。主循环使用持久 poller 同时监听 mixed 监听 socket 与 3 个透明 socket（TCP、DNS UDP、DNS TCP），透明 UDP 回复由独立 reply worker 持有 UDP socket 并阻塞消费回复队列；DIRECT 且目标为 IP 的 UDP flow 走主循环内联快速路径（非阻塞 connected UDP socket 注册到持久 poller，token `1000+flow_id`，复用 64KB 接收缓冲），域名目标先查 `RouteTable.route_cached`（仅用 DNS 缓存、不阻塞主循环），缓存命中且 DIRECT 时同样走内联快速路径，其余目标/代理走 256 条 flow 表 + 每 flow 256 深度入站队列 + 1024 深度回复队列 + 独立 worker；主循环 poll 超时 100ms（透明 socket 未注册时 5ms），事件到达立即唤醒。
- 透明 UDP 延迟/CPU 基准在 netns 中运行 `vein run --transparent`，经 Fake-IP 目标 `198.18.0.3:18082` 的 UDP echo 顺序发送 200 包并统计 RTT，随后静置 5 秒读取 `/proc/<pid>/stat` 的 utime+stime 计算空闲 CPU，再突发 1000 包；优化前同环境为 RTT avg 48.10 ms / P99 48.55 ms、空闲 CPU 1.0%、200 包突发仅 128/200；上一轮为 RTT avg 10.19 ms / P99 10.77 ms、RSS 11.51 MB、FD 611；本轮 DIRECT UDP 快速路径 + reply worker + 接收缓冲复用后为 RTT avg 0.08–0.15 ms / P99 0.11–0.24 ms（结构化 key 与零拷贝直发后最新一轮 avg 0.06 ms / P50 0.06 ms / P99 0.16 ms）、RSS 6.20 MB → 6.64 MB、FD 211（空闲后 11）。SOCKS5 UDP ASSOCIATE 改为每关联独立 reply worker 持有 UDP socket 阻塞消费回复队列，DIRECT 目标在关联 handler 内联创建非阻塞 UDP flow 并注册到关联 poller，其余目标复用 `Outbound.serve_udp`；顺序 200 包 RTT avg 0.05–0.08 ms / P50 0.05–0.08 ms / P99 0.07–0.14 ms，64 关联并发 10 pkt/s 各 10s 的 CPU 4.5–5.4%（45–54 ticks/10s），关闭后 FD 回到基线 7。
- 代理 UDP 低延迟低 CPU 方案：`TlsTransport.Native.connect` 的 TLS 握手改为在 poller 上等待 fd 可读/可写（不再每步 sleep 1ms）；`TlsStream.Native` 持有持久 `Shared<Mutex<Poller>>`，在 connect 时注册 fd，`wait_readable`/`wait_writable` 通过 `Poll.modify_fd` 切换兴趣并等待，避免每次等待重复 register/deregister；`TlsTransport.waker` 从该 poller 创建 `std.sys.Waker`（token 2），`QuicTransport.waker` 返回 `NativeQuic` 在 connect 时创建、destroy 时释放的 waker；`Outbound.serve_udp` 新增 `wake_slot: view Shared<Mutex<Option<Waker>>>` 参数，`direct_serve_udp` / `anytls.serve_udp` / `hy2.serve_udp` 将 waker 发布到槽中并把 poll/drive 超时从 1ms/5ms/10ms 提升到 1000ms，调用方（SOCKS5 UDP handler、CLI 透明 UDP 主循环）在入队后调用 `wake_slot_wake` 立即唤醒 worker。`direct_serve_udp` 将远端 UDP socket 设为非阻塞并仅在 fd token 1 可读时 `recv`，避免 waker 唤醒时阻塞在 `recv`；AnyTLS `read_frame` 在 waker 可用时等待 1000ms，Hy2 `drive` 等待 1000ms，无 waker 的测试/Fake provider 仍回退到 1ms/5ms。AnyTLS `SessionPool` 在 acquire/put 时执行 `cleanup` 并在 put 时 `trim(MAX_IDLE_SESSIONS=8)`，关闭被淘汰会话，避免持久 poller 使空闲会话 FD 无界增长。
- 代理 UDP 基准：AnyTLS UoT v2 顺序 200 包 RTT avg 0.19–0.24 ms / P50 0.17–0.21 ms / P99 0.24–0.38 ms（10ms timeout 基线 10.43 ms；1ms timeout 折中 1.27 ms 但 64 关联 CPU 67.7%）；64 关联 × 10 pkt/s × 20s CPU 8.35–9.95%（167–199 ticks/20s；同环境基线 9.55–10.25%，191–205 ticks/20s；最近 3 次中位数 193 vs 203 ticks，约 -5%），最近一次 12631 成功 / 0 错误（基线 37.3%，上一轮 13.7–14.6%），1 关联 5s CPU 0.4%；64 关联关闭后 FD 32（基线 8 + 8 条空闲会话 × 3 fd）。Hysteria2 datagram 顺序 200 包 RTT avg 0.31–0.37 ms / P50 0.28–0.32 ms / P99 0.45–0.49 ms（5ms drive 基线 avg 4.21 ms / P50 5.43 ms）；64 关联 × 10 pkt/s × 20s CPU 12.9–14.05%（258–281 ticks/20s；同环境基线 13.75–15.4%，275–308 ticks/20s；最近 3 次中位数 266 vs 282 ticks，约 -5.7%），最近一次 12634 成功 / 0 错误（基线 31.5%），1 关联 5s CPU 1.0%；64 关联关闭后 FD 8（基线 8）。透明域名目标多 flow：首个 flow（worker + waker）avg 0.23–0.25 ms / P50 0.20–0.22 ms / P99 1.47 ms（优化前 1.16 ms），后续 4 个 flow avg 0.12–0.19 ms / P50 0.11–0.18 ms / P99 0.58–1.11 ms。
- 缓存 LRU 优化（2026-12-28）：`FakeIpPool.by_domain` 改为 `std.OrderedMap`，域名刷新/淘汰通过 remove+insert 与 `key_at(0)` 实现 O(1) LRU，不再在容量满时线性扫描 4096 条；`router.DnsCache.entries` 改为 `std.OrderedMap`，fresh 命中通过 remove+insert 移到队尾，容量淘汰直接取 `key_at(0)`，避免每次新域名扫描整个缓存；新增 DNS fresh 命中刷新 LRU 顺序单测。
- 透明 UDP flow 索引优化（2026-12-28）：`inbound/transparent.UdpFlowCache` 的 `entries` 改为 `std.OrderedMap`，`lookup`/`store` 的刷新、过期清理与容量淘汰均通过 `get_cloned`/`remove`/`insert`/`key_at(0)` 完成，移除每次 `store` 的全表扫描与索引重建；CLI 透明 UDP 的 `direct_flows` 与 `udp_flows` 均增加 `Map<UdpFlowKey, u64>` 索引与 `seen` 时间表（`UdpFlowKey` 为 `@derive(Copy, Eq, Hash)` 的结构化四元组，替代每包字符串拼接与克隆），主循环每包按 key O(1) 定位 flow，不再 drain/rebuild 整张表；DIRECT 快速路径直接发送接收缓冲 `ubuf.view_of()`，仅在需要入队/新建 flow 时才复制 payload；`udp_flows` 将 flows/index/seen 合并到单个 `Shared<Mutex<UdpFlowTable>>`，worker 取 handles 与主循环插入/关闭/过期清理在同一锁内完成，避免索引与表不一致；仅 flow 关闭时重建索引，过期清理在主循环中每秒最多执行一次（TTL 30 秒），避免每包触发全表扫描。单测覆盖 `UdpFlowCache` 刷新/淘汰/过期与索引一致性；netns 集成测试覆盖 DIRECT 快速路径、域名目标 worker 路径（DNS 缓存未命中经 `Outbound.serve_udp` 转发 3 包 echo）、DNS 53 绕过与 SIGTERM 清理；20 flow soak 复测 FD 12（基线）→ 32 → 空闲 35s 后 12，RSS 6288–6744 kB 稳定。
- 本轮深度优化（2026-12-28）：`third_party/quic` 新增 `Connection.write_packet_into` / `recv_datagram_into` 复用预分配缓冲，`NativeQuic` 增加 `tx_dirty` 跳过空闲 flush，`native_drive` 合并连续到期定时器并新增轻量 `blood_quic_conn_is_closed` FFI；Hy2 UDP 复用消息/接收缓冲并一次排空所有已排队 datagram；AnyTLS 帧解码改为 `Vec.consume` 原地移动、`session_write_frame` 增加无 padding 直写快路径、UDP 回复增加单帧零拷贝快路径，并用直接 `catch` 避免 `Result` 包装导致的 `Session`/`PaddingScheme` 深拷贝；`TlsStream.Native` 将 `tls.io.Stream` 放入 `Shared<Mutex<Vec<...>>>` holder，消除 Blood 服务调用边界对 TLS 缓冲的 retain 深拷贝；SOCKS5 UDP 关联改用结构化 `TargetAddr`/`SocketAddr` key、`view_linear` 查找与复用 scratch 缓冲，reply worker 改用 `recv_timeout` 消除空闲 channel spin；Huffman 解码新增 8-bit 快表。确定性 callgrind（8 关联 × 10s，`--tool=callgrind`）AnyTLS 190,917,526 → 79,103,332 Ir（-58.6%），Hy2 398,945,347 → 153,882,638 Ir（-61.4%）；pinned CPU 基准受系统噪声影响，报告最近 3 次中位数与范围。透明 UDP flow 集成测试与 20 flow soak 复测通过（FD 32 → 空闲 35s 后 12，RSS 6388 kB 稳定）。
- 互操作测试使用 `scripts/interop/run-fixtures.sh` 启动的 sing-box Hysteria2 / Salamander / AnyTLS 参考服务端、端口跳跃转发器与本地 HTTPS DoH 服务端（`scripts/interop/doh_server.py`，127.0.0.1:18446）；覆盖 Hy2 阻断后 ≤3 秒切 AnyTLS、解除后 ≤2 秒回切 Hy2 的自愈断言，AnyTLS UoT v2 / Hysteria2 datagram 会话式 UDP 多包测试，以及 DoH（Content-Length、chunked、IP 字面量证书校验）与 DoQ（本地 `vein.quic.Server`，RFC 9250 长度前缀流）解析测试。
- 全量非互操作测试：145 通过（`blood test --skip-tag interop`，含新增 Huffman 8-bit 快表 RFC 7541 C.4.1 向量测试与 UI 证书校验告警测试）；`blood check` ok；`blood lint` 0 findings。mixed 入站新增 SOCKS5 UDP ASSOCIATE 会话式 UDP 多 datagram / 多目标测试、DIRECT 内联快速路径测试，以及 CLI 端到端 SOCKS5 UDP 三包会话冒烟验证；router 新增 `route_cached` 缓存路由测试、`parse_dns_url` 与 DoH/DoQ 解析测试；builtin 新增 `direct session udp wakes for a later datagram` 回归测试覆盖 waker 唤醒后继续转发；`outbound/dns` 新增 DoH 头/分块解析单测与 DoH/DoQ 互操作测试；`resilience` 新增 `SysEventSource.Native` 安静主机测试与 `VEIN_NETLINK_TEST=1` 接口变更测试（`scripts/sysevent-netlink-test.sh` 在 `unshare -Urn` 中创建/删除 veth 验证）；`router` 新增远端 DNS 选择测试，验证 IP 规则判定走 `dns.remote`、直连解析走 `dns.domestic`。

## 待用户环境验收

以下两项无法在 Linux 云工作区完成，需在真实 Mac / 长期运行环境执行：

- **72 小时主力上网测试**：`scripts/nfr.sh --soak-seconds 259200 --with-interop`（需先启动 `scripts/interop/run-fixtures.sh` 并配置真实节点），记录 RSS 峰值、FD 收敛、零崩溃与自愈次数。
- **macOS 真机验收**：`networksetup` 系统代理开启/还原、`kill -TERM` 后宿主机网络 100% 正常、`NSStatusItem` 托盘图标与菜单交互（`ui/tray_macos.m` 需在 macOS 上编译验证）。CI 已增加 `macos-check`（`macos-14`）job，在 macOS runner 上执行 `blood check`/`blood lint`/`blood test --skip-tag interop` 并构建 CLI 与 UI 原生 shim；真机交互验收仍需 Mac。
