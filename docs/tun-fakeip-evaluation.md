# P1 评估：轻量 TUN + Fake-IP

本文对应 PRD 4.1 的 `[P1] 轻量 TUN 模式` 与 M3 的“P1 评估”事项。结论先行：**M3 不交付完整 TUN 数据面**；本次落地纯 Fake-IP 分配器（`inbound/tun`，含单测），TUN 设备 FFI、路由与 DNS 劫持留作 M3 之后的 P1 迭代，并给出可执行的实现设计与验收标准。

## 1. 需求回顾

PRD 要求：

- 创建系统虚拟网卡（macOS `utun` / Linux `tun`），接管不遵循系统代理的终端与桌面应用。
- 内置 Fake-IP 保留网段（如 `198.18.0.0/15`），拦截 DNS 查询立即返回映射 IP，降低建连 RTT。
- 自动排除局域网网段、回环地址及所有代理节点自身 IP，严防路由环路。

## 2. 平台可行性

### 2.1 Linux

- 设备：打开 `/dev/net/tun`，用 `ioctl(TUNSETIFF)` 创建 `IFF_TUN | IFF_NO_PI` 接口；需要 `CAP_NET_ADMIN`（通常 root）。Blood 标准库没有 raw socket/ioctl 绑定，需要像 `third_party/quic/quic_shim.c` 一样提供窄 FFI shim（`tun_shim.c` + `extern service`），业务代码不直接触碰 `std.Unsafe`。
- 地址与路由：`ip addr add 198.18.0.1/15 dev tun0`、`ip link set tun0 up`；用 `0.0.0.0/1` + `128.0.0.0/1` 两条更具体路由接管默认流量，避免删除原默认路由；用 `ip rule add to <proxy_ip> lookup main pref 100` 与 LAN 网段直连规则排除代理节点和局域网，防止环路。
- DNS 劫持：在 TUN 网关或本地回环监听 DNS，配合 `nftables`/`iptables` 将 UDP/TCP 53 重定向到本地 DNS；需要按 UID/owner 或目标地址排除代理节点自身流量，避免 DNS 查询再次进入 TUN。
- 退出还原：与 `inbound/sysproxy` 相同的状态文件 + 信号/崩溃恢复模型，删除策略路由、规则与 DNS 重定向；异常退出后下次启动按 PID 存活检测恢复。

### 2.2 macOS

- 设备：`socket(PF_SYSTEM, SOCK_DGRAM, SYSPROTO_CONTROL)` + `ioctl(CTLIOCGINFO)` 获取 `com.apple.network.control` 的 ctl id，`connect()` 到 `sockaddr_ctl` 创建 `utunN`，`getsockopt(UTUN_OPT_IFNAME)` 取接口名；读写包带 4 字节协议族头（`AF_INET`/`AF_INET6`）。需要 root 权限；若走 App Store 沙盒则需 Network Extension（`NEPacketTunnelProvider`），复杂度显著更高。
- 路由：`route add -net 0.0.0.0/1 -interface utunN` 与 `128.0.0.0/1`；代理节点 IP 走原网关的更具体路由；LAN 网段直连。退出时删除路由并恢复 DNS。
- DNS：通过 `/etc/resolver/<domain>` 或 `scutil --dns` 将解析指向本地 DNS；同样需要排除代理节点域名/IP，避免解析环路。
- 分发：非沙盒 CLI/菜单栏应用可用 `utun` + root helper（如 `SMJobBless`/`LaunchDaemon`）；签名、公证与权限提示是主要工程成本。

### 2.3 Blood 约束

- `std.sys.Net` 提供 TCP/UDP 与 Poll，但没有 TUN/ioctl/路由 netlink 绑定；TUN 设备与路由操作必须经 FFI shim 或 `std.sys.Process` 调用系统工具。
- 调用系统工具（`ip`/`route`/`nft`）实现快但脆弱（输出解析、发行版差异、原子性差）；更稳的方案是 shim 内用 netlink（Linux）与 `PF_ROUTE`（macOS）直接操作，Blood 侧只保留纯状态机与命令构造，便于用 Fake provider 做单测。
- 需要新增包能力（`.Net`/`.Process`/`.Fs`）与 `allow_ffi` 依赖；根 `main` 显式 `provide { TunSys }`，与现有 `quic.Native` 的信任边界一致。

## 3. Fake-IP 设计

本次已在 `inbound/tun/vein_inbound_tun.blood` 落地纯分配器：

- 默认网段 `198.18.0.0/15`（`FAKE_IP_BASE = 0xC6120000`，`FAKE_IP_SIZE = 131072`），可用 `FakeIpPool.with_config` 调整；`198.18.0.1` 保留为 TUN 网关，`198.18.0.2` 保留为 Fake-IP DNS 地址，分配从 `198.18.0.3` 开始。
- `allocate(domain, now_ns)`：已有未过期映射直接复用并刷新 LRU；池满时淘汰最久未使用的条目并复用其地址；否则从游标顺序分配空闲地址。
- `lookup(ip, now_ns)`：按 Fake-IP 反查域名，过期返回 `None`；`expire(now_ns)` 清理过期条目。
- `is_reserved_ipv4` / `should_bypass`：回环、RFC1918、链路本地、CGNAT、组播、未指定地址、Fake-IP 网段本身，以及通过 `add_bypass` 加入的代理节点 IP 一律绕过 TUN/Fake-IP。
- 单测覆盖：稳定映射与 LRU 刷新、池满淘汰、TTL 过期与地址复用、保留网段/节点 IP 绕过、空域名与过小网段拒绝。

后续接入 TUN 时的数据流：

1. DNS 查询进入本地 DNS 拦截器；A 记录查 `FakeIpPool.allocate`，立即返回 Fake-IP（短 TTL，如 1s，促使客户端重新查询）；AAAA 返回空/NODATA（或后续引入独立 Fake-IPv6 网段）。
2. 应用连接 Fake-IP；TUN 读包后按 `lookup` 还原域名，交给现有 `router`/`outbound` 以域名目标建连（保留 SNI 与规则匹配），无需等待真实 DNS。
3. UDP 流量按五元组映射到 Fake-IP 域名；会话超时后回收映射。
4. 代理节点自身 IP、LAN、回环走直连路由，不进入 TUN，避免环路。

## 4. 性能与资源

- Fake-IP 表默认容量 4096：每条目约 4B IP + 8B 时间戳 + 域名（平均 <64B）+ Vec 开销，常驻约 0.3–0.5 MB；`FakeIpPool` 用 `by_domain`（`std.OrderedMap`，按 LRU 顺序）与 `by_ip`（`std.Map`）做 O(1) 分配、反查与淘汰，`Vec` 仅用于条目存储和过期清理。
- DNS 拦截在内存中完成，无上游 RTT；相比真实 DNS 解析可省去首包等待。
- TUN 数据面每包一次用户态拷贝；Blood 侧只做包头解析与转发决策，吞吐瓶颈在系统调用与加密协议本身，预计对现有 Hy2/AnyTLS 吞吐影响 <5%（需实测）。
- 内存与 FD：TUN 设备 1 个 FD，DNS 监听 1–2 个 FD；退出时必须关闭并删除路由/DNS 规则。

## 5. 风险与缓解

| 风险 | 缓解 |
| :--- | :--- |
| 路由环路（代理节点流量再次进入 TUN） | 代理节点 IP 与域名解析结果强制走原路由；`should_bypass` 双重校验；启动时检测节点 IP 是否落在 Fake-IP 网段 |
| 权限与分发（root / Network Extension） | 先做 Linux + macOS CLI 的 root helper；菜单栏应用通过授权 helper 调用；文档明确权限提示 |
| DNS 泄漏 | 拦截所有 53 端口查询；IPv6 AAAA 默认 NODATA；退出时恢复 DNS 配置并校验 |
| 异常退出残留路由/DNS | 复用 sysproxy 的状态文件 + PID 存活检测 + 启动恢复；信号处理中先还原再退出 |
| 系统工具差异（`ip`/`route`/`nft`） | 优先 netlink/PF_ROUTE FFI；命令构造保持纯函数并用 Fake runner 测试；启动时探测可用工具 |
| MTU/MSS 与分片 | TUN 默认 MTU 1500，必要时对 TCP MSS clamp；UDP 分片交给上层协议（Hy2 Datagram 已有分片/MTU 处理） |
| 与 VPN/其他 TUN 冲突 | 启动前检测已有默认路由/TUN 接口，冲突时拒绝启用并提示，不强行覆盖 |
| macOS 签名/公证 | 作为独立 P1 里程碑评估 Developer ID + helper；不阻塞 M3 交付 |

## 6. 关键发现：TUN 数据面需要 TCP/IP 栈

TUN 是 L3 设备，只收发原始 IP 包。DNS（UDP）可以像本次 spike 一样直接在 Blood 里解析并回包；但 TCP 连接需要完整的 TCP 状态机（握手、序号/确认、重传、窗口、拥塞控制、半关闭），Blood 标准库没有 TCP/IP 栈。可选路线：

1. **Linux TPROXY / REDIRECT（推荐先做）**：不实现用户态 TCP 栈。用 `iptables`/`nft` 把目标为 Fake-IP 网段的 TCP/UDP 重定向到本地透明代理端口，`SO_ORIGINAL_DST`/`IP_RECVORIGDSTADDR` 取回原始 Fake-IP，再用现有 `FakeIpPool.lookup` 还原域名并交给 `outbound/dispatch` 转发。DNS 仍由本地 Fake-IP DNS 响应器处理。该路线在 Linux 上可复用现有 Mixed/outbound 代码，工作量最小。
2. **lwIP / smoltcp / gVisor 用户态栈**：TUN 读写原始 IP 包，交给用户态 TCP/IP 栈，再把栈的 socket 桥接到 Blood 的 outbound。跨平台（Linux + macOS）一致，但需要引入 C/Rust 依赖与 FFI 回调，工作量和风险显著更高。
3. **macOS Network Extension**：`NEPacketTunnelProvider` 提供 TUN 与系统集成，但需要签名、entitlement 与独立扩展进程，分发成本最高。

因此，TUN 设备 FFI 与 Fake-IP DNS 已可工作，但“TUN 接管所有 TCP 流量”不能只靠 TUN 设备本身；下一步应优先实现 Linux 透明代理（REDIRECT/TPROXY）+ Fake-IP DNS，macOS 再评估 lwIP 或 Network Extension。

## 7. 工作量估算与建议

- Linux TUN shim + Fake-IP DNS + 路由/DNS 接管 + 退出还原：已完成 spike（见第 8 节）。
- Linux 透明代理（REDIRECT/TPROXY）+ 现有 outbound 转发：约 1–2 周（含 netns 集成测试）。
- macOS `utun` shim + 路由/DNS + 权限 helper：约 2–3 周（含真机验证与签名评估）；若需接管 TCP，再加 lwIP/Network Extension 约 3–4 周。
- 建议：M3 保持 P0 范围（sysproxy + UI + NFR），TUN/Fake-IP 作为 M3 后的 P1 迭代；下一步先做 Linux 透明代理数据面，再决定 macOS 分发形态。

## 8. Linux TUN spike 结果（2026-12-26）

已落地代码：

- `inbound/tun/tun_shim.c`：Linux `/dev/net/tun`（`IFF_TUN | IFF_NO_PI`）与 macOS `utun`（`PF_SYSTEM`/`SYSPROTO_CONTROL`，统一剥离/添加 4 字节地址族头）的窄 C shim；非阻塞读写，错误以负 errno 返回。
- `inbound/tun/vein_inbound_tun.blood`：`TunSys` extern service、`TunDevice` 服务与 `TunDevice.Native`/`TunDevice.Fake` provider、`TunPlan` 的 Linux/macOS 路由与 DNS 命令构造、DNS A/NODATA 编解码、IPv4/UDP 编解码与校验和、`handle_tun_packet`（Fake-IP DNS 应答 + TCP/UDP 反查域名）。
- `inbound/tun/vein_inbound_tun_tests.blood`：12 个单测覆盖 Fake-IP 分配/淘汰/过期/保留网段、Linux/macOS 命令构造、DNS 编解码、IPv4/UDP 往返、TUN 包处理与 Fake 设备。
- `spikes/tun_probe`：在 Linux 网络命名空间内真实创建 TUN、配置策略路由、运行 DNS 响应循环并在退出时还原。

真实环境验证（`sudo ip netns` + `CAP_NET_ADMIN`）：

```text
tun ready: tun0 (raw 4)
dns reply from ('198.18.0.2', 53) ancount 1 fake ip 198.18.0.3
tcp connect (expected timeout): TimeoutError
probe log:
  dns example.com -> 198.18.0.3
  forward example.com 198.18.0.3:443 proto 6
  tun probe done
```

验证结论：

- `/dev/net/tun` 创建、非阻塞读写、策略路由（table 2022 + pref 2000 + LAN/代理 IP 绕过规则）与退出清理均正常。
- 通过 TUN 发送 DNS 查询到 `198.18.0.2:53`，收到 Fake-IP `198.18.0.3` 的 A 记录响应；随后到 `198.18.0.3:443` 的 TCP SYN 被正确反查为 `example.com`。
- 当前仅完成 DNS 应答与 Fake-IP 反查；TCP 连接尚未转发（spike 中连接超时符合预期），需按第 6 节路线补数据面。

## 9. Linux 透明代理 spike 结果（2026-12-26）

按第 6 节路线 1，已落地 Linux 透明代理 TCP 数据面：

- `inbound/transparent/transparent_shim.c`：Linux `getsockopt(SO_ORIGINAL_DST)` + `/proc/net/nf_conntrack`；macOS `/dev/pf` 的 `DIOCNATLOOK`（TCP）与 `DIOCGETSTATES`（UDP）原始目的地址还原。
- `inbound/transparent/vein_inbound_transparent.blood`：`TransparentSys` extern service、`TransparentPlan`（`ip route replace 198.18.0.0/15 dev lo` + `iptables -t nat OUTPUT` 对 Fake-IP 网段 TCP/UDP REDIRECT + 可选 DNS 53 UDP/TCP REDIRECT，含对应还原命令）、`original_dst`、`udp_original_dst`（解析 `/proc/net/nf_conntrack` 还原 UDP 原始目的地址）、`UdpFlowCache`（30 秒 TTL，`std.OrderedMap` 按客户端地址 O(1) 索引与刷新/淘汰）、`host_for_fake_ip`、`handle_transparent_tcp`（`SO_ORIGINAL_DST` → Fake-IP 反查域名 → `RouteTable.route` → `Outbound.serve_tcp`）。
- `spikes/transparent_probe`：在 netns 内启动 TCP 透明端口、应用/还原 iptables 规则，并用 `Outbound.Direct` 复用 `outbound/builtin` 转发。
- 单测：`inbound/transparent/vein_inbound_transparent_tests.blood` 覆盖 Linux 规则构造/还原、UDP/DNS TCP 可选开关、Fake-IP 域名映射、macOS pf 规则顺序与 `pfctl -E` token 解析。

真实环境验证（`sudo ip netns` + `CAP_NET_ADMIN`，HTTP 服务监听 `127.0.0.1:18080`）：

```text
transparent fake 127.0.0.1 -> 198.18.0.3
transparent ready on 127.0.0.1:7891
accepted transparent connection dst 198.18.0.3:18080
transparent outcome: RelayOutcome.Done
http log: 127.0.0.1 - - "GET / HTTP/1.1" 200 -
client response: hello-transparent
```

验证结论：

- 客户端连接 Fake-IP `198.18.0.3:18080`，经 `iptables OUTPUT REDIRECT` 到 `127.0.0.1:7891`；`SO_ORIGINAL_DST` 正确还原 `198.18.0.3:18080`，反查域名 `127.0.0.1` 后经 `Outbound.serve_tcp` 直连本地 HTTP 服务并返回 `hello-transparent`。
- 退出后 iptables nat 规则与 `198.18.0.0/15` 路由均清理干净。
- 注意：测试客户端需绑定真实本地地址（如 `127.0.0.1`），不能以 Fake-IP 作为源地址；真实应用满足该条件。

### CLI 集成（`vein run --transparent`）

- `cmd/vein/vein_cli.blood` 增加 `--transparent`：启动时应用 `TransparentPlan.default(7891, 7892, 5353)`（`ip route replace 198.18.0.0/15 dev lo`、DNS 53 UDP/TCP 的 `SO_MARK` 绕过 + REDIRECT、Fake-IP 网段 TCP/UDP REDIRECT），绑定 `127.0.0.1:7891` TCP、`127.0.0.1:5353` UDP/TCP 与 `127.0.0.1:7892` UDP；主循环内联处理 Fake-IP DNS（UDP 与带 2 字节长度前缀的 TCP 查询），透明 TCP 通过有界 Channel（容量 256）交给固定 8 个 worker（`fork`）调用 `handle_transparent_tcp`，DNS TCP 使用容量 64 的队列与 2 个 worker；透明 UDP 使用按 `client_ip:client_port:dst_ip:dst_port` 索引的 flow 表（direct + worker 合计最多 256 条，30 秒过期清理）。DIRECT 且目标为 IP 的 UDP flow 走主循环内联快速路径：`dial_udp` 后设为非阻塞并注册到持久 poller（token `1000+flow_id`），首包直接发送，后续入站包命中 flow 后直接 `Net.send`，远端可读事件在 `Poll.wait` 返回后立即 `recv` 并经 reply worker 发回客户端；域名目标先查 `RouteTable.route_cached`（仅用 DNS 缓存、不阻塞主循环），缓存命中且 DIRECT 时同样走内联快速路径；其余目标/代理 flow 有容量 256 的入站队列、共享的 1024 深度回复队列和独立 worker，调用 `Outbound.serve_udp` 保持会话；worker 完成后通过完成队列通知主循环并 join 回收，避免长期运行累积任务句柄；flow 表满或队列满时丢弃新包，避免长连接阻塞 mixed 入站与 watchdog。透明 UDP 回复由独立 reply worker 持有 UDP socket 并阻塞消费回复队列，主循环不再轮询回复队列。主循环使用持久 `std.sys.Poller` 同时监听 mixed 监听 socket 与 3 个透明 socket（TCP、DNS UDP、DNS TCP），所有透明 socket 与监听 socket 均设为非阻塞并按 fd 排空到 `WouldBlock`；主循环 poll 超时 100ms（透明 socket 未注册时 5ms），事件到达立即唤醒。`direct_serve_udp` 同样复用持久 poller，只注册一次远端 UDP socket，并把远端 socket 设为非阻塞；它从 poller 创建 `std.sys.Waker` 发布到 flow 的 wake 槽，主循环在入队后调用 `wake_slot_wake` 立即唤醒 worker，poll 超时提升到 1s（仅在 fd token 1 可读时 `recv`，waker token 2 唤醒后直接回到入站队列排空）。mixed 入站 SOCKS5 UDP ASSOCIATE 改为每关联独立 reply worker 持有 UDP socket 并阻塞消费共享回复队列（`UdpReply` 携带目标地址），关联 handler 只轮询控制连接与 UDP 入站 fd（1s 超时）；DIRECT 目标在关联 handler 内联创建非阻塞 connected UDP socket 并注册到关联 poller（token `1000+flow_id`），其余目标/代理复用 `Outbound.serve_udp`，每关联最多 64 条 flow；SOCKS5 flow 同样持有 wake 槽，入队后唤醒 worker。
- 启动时用 `std.sys.Dns.resolve` 预解析配置中的代理服务器域名，把真实 IP 写入 bypass 表；Fake-IP DNS 对该域名直接返回真实 IP，避免代理节点域名被劫持进 Fake-IP。
- `SIGINT`/`SIGTERM` 时先 best-effort 还原全部透明代理规则（`iptables -D` 与 `ip route del`，单条失败不阻断后续清理），再还原 sysproxy，然后退出；setup 失败（如非 root）会 best-effort 清理已应用的部分规则并记录错误，继续以 mixed 模式运行。
- 实测（netns）：`vein run --transparent` 下 DNS 查询 `198.18.0.2:53`（UDP 与 TCP）均返回 Fake-IP `198.18.0.3`，TCP 连接 `198.18.0.3:18080` 返回 `hello-transparent`；UDP 连接 `198.18.0.3:18082` 在同一 flow 上连续发送 3 个 datagram 均收到 `echo:hello-0/1/2`，第二个客户端同时收到 `echo:client2`，来源地址均正确还原为 `198.18.0.3:18082`；`SIGTERM` 后 iptables nat 规则与 `198.18.0.0/15` 路由全部清空，日志输出 `received Signal.Term, shutting down` / `vein stopped`；非 root 启动返回 setup code 2 并继续 mixed 模式。互操作测试 25/25 通过，其中包含 AnyTLS UoT v2 与 Hysteria2 datagram 会话式 UDP 多包测试（经 sing-box）、Hysteria2 连接池顺序 UDP/TCP 复用测试、DoH（Content-Length / chunked / IP SAN）与 DoQ（本地 `vein.quic.Server`）测试，以及 Hysteria2 错误 SNI 拒绝测试。透明 UDP 顺序 200 包 RTT avg 0.06–0.15 ms / P50 0.06–0.15 ms / P99 0.11–0.24 ms（结构化 key 与零拷贝直发后最新一轮 avg 0.06 ms / P50 0.06 ms / P99 0.16 ms），空闲 CPU 0.2%；200 flow soak 后 FD 211 → 空闲 35s 后 11（基线 11），RSS 6.20 MB → 6.64 MB；透明域名目标首个 flow（DNS 缓存未命中，worker + waker）avg 0.23–0.25 ms / P50 0.20–0.22 ms / P99 1.47 ms，后续 4 个 flow avg 0.12–0.19 ms / P50 0.11–0.18 ms / P99 0.58–1.11 ms；SOCKS5 UDP ASSOCIATE CLI 顺序 200 包 RTT avg 0.05–0.08 ms / P50 0.05–0.08 ms / P99 0.07–0.14 ms，64 关联并发 10 pkt/s 各 10s 的 CPU 4.5–5.4%（6400/6400 成功），关闭后 FD 回到基线 7；AnyTLS UoT v2 顺序 200 包 RTT avg 0.20 ms / P50 0.18 ms / P99 0.35 ms，64 关联 × 10 pkt/s × 20s CPU 7.75–7.95%（155–159 ticks/20s；同环境交错基线 39027e1 183–192 ticks，中位数 187.5→157，约 -16.3%），关闭后 FD 32（基线 8 + 8 条空闲会话 × 3 fd）；Hysteria2 datagram 顺序 200 包 RTT avg 0.21 ms / P50 0.17 ms / P99 0.23 ms，64 关联 × 10 pkt/s × 20s CPU 9.75–9.95%（195–199 ticks/20s；同环境交错基线 47c1a00 204–222 ticks，中位数 206→199，约 -3.4%）；顺序 20 关联（每关联 1 包，间隔 20ms）avg 5.50 → 2.58 ms（约 -53%），顺序 5 关联 callgrind 46,510,590 → 21,449,310 Ir（-53.9%，hy2_connect 5→1）；64 关联关闭后 FD 33（基线 9 + 8 条空闲连接 × 3 fd）。代理 UDP 空闲轮询优化后 callgrind（8 关联 × 10s）AnyTLS 80,085,142 → 75,797,239 Ir（-5.4%），Hy2 152,799,043 → 121,228,776 Ir（-20.7%）；TLS 上下文复用后 Hy2 109,271,050 Ir（-9.9%）；本轮热路径与空闲唤醒优化后 AnyTLS 68,829,974 Ir（-10.0%），Hy2 106,315,615 Ir（-2.7%）；QUIC TLS 1.3 session resumption 后 Hy2 101,178,645 Ir（-4.8%，717 vs 698 包；每包约 -7.4%），64 关联交错 CPU 中位数 206→199 ticks（约 -3.4%）；AnyTLS `read_wait` 合并等待与读取并移除 `Result` 包装后 68,829,974 → 67,768,344 / 67,953,132 Ir（每包约 -1.4%）。 AnyTLS 帧解码快路径与 SOCKS5 UDP reply worker 原生线程后 65,934,010 / 756 包 = 87,214 Ir/包（较 5165e71 基线每包约 -4.4%）；64 关联关闭后线程数 206 → 142，FD 33 相同，RSS 12.6 MB → 19.2 MB。 SOCKS5 UDP 关联 raw poller 线程（`Libc.poll` 128 字节批 + token/ack channel，direct flow 回退 `Poll.wait`）后 63,640,217 / 758 包 = 83,958 Ir/包（较上一轮每包约 -3.7%，较 5165e71 基线每包约 -7.9%）；64 关联并发 CPU 102 ticks 持平，关闭后线程数 142、FD 33、RSS 20.2 MB。AnyTLS TLS 读取 raw poller 线程（每流惰性 256KB 栈 poller + `Libc.poll` + 容量 1 `Channel<()>` token/ack，`read_wait` 不再调用 `Poll.wait`）后 61,137,250 / 752 包 = 81,299 Ir/包（较上一轮每包约 -3.2%，总 Ir -3.9%）；`memset` 8.45M → 2.13M Ir，`linux_wait` 946 → 168 次；64 关联 30s CPU 329 → 335 ticks（+1.8%，噪声内持平），关闭后线程数 150、FD 25、RSS 20.0 MB。AnyTLS 帧编码复用/UoT 前缀直写、`Receiver.len()` 排空、mixed poller `u8` token/ack 与 CLI 空闲 poll 1s 后 58,884,351 / 755 包 = 77,993 Ir/包（较上一轮每包约 -4.1%，总 Ir -3.7%）；Hy2 99,954,063 / 732 包 = 136,549 Ir/包 → 96,336,155–96,969,590 / 729–732 包 = 131,607–133,017 Ir/包（每包约 -2.6%～-3.6%）；64 关联 30s CPU 329 → 340 ticks（+3.3%，噪声内），关闭后线程数 150、FD 25、RSS 19.0 MB；SIGTERM 退出 7.4ms。AnyTLS UDP 会话多路复用后 8 关联 callgrind 34,942,653–35,066,959 / 759–760 包 = 46,038–46,141 Ir/包（较上一轮每包约 -40.8%～-41.0%，总 Ir 约 -40.5%～-40.7%），顺序 200 包 RTT avg 0.74–0.91 ms / P50 0.68–0.74 / P95 1.10–1.71 ms，64 关联 30s CPU 264–283 ticks（基线 329–340），关闭后线程 143、FD 11、RSS 15.0–16.2 MB。Hysteria2 UDP 会话多路复用后 8 关联 callgrind 96,969,590 / 729 包 = 133,017 Ir/包 → 57,178,111 / 712 包 = 80,306 Ir/包（每包约 -39.6%，总 Ir 约 -41.0%；`hy2_connect` 48.5M → 17.9M Ir，8 次握手→1 次），顺序 200 包 RTT avg 1.62 ms / P50 1.48 / P95 1.88 ms（基线 1.79 / 1.66 / 2.18 ms），64 关联 30s CPU 227–233 ticks（基线 329–340，约 -31%～-33%），18560–18576/18576 成功 / 0 错误，关闭后线程 142（基线 142）、FD 13（基线 34）、RSS 21.2 MB（基线 25.7 MB）。
- macOS 透明代理：`macos_pf_rules` 生成 `rdr pass on lo0` 规则（DNS 53 UDP/TCP 规则排在 Fake-IP 网段之前），`macos_setup_commands` 加载 `com.apple/vein.transparent` anchor，CLI 通过 `pfctl -E` 获取引用 token 并在退出时 `pfctl -X <token>` 释放、`-F all` 清空 anchor；启动时用 `netstat -rn -f inet` 检查 `198.18.0.0/15` 路由，缺失时添加 `route -n add -net 198.18.0.0/15 -interface lo0` 并在退出时删除。`inbound/sysproxy` 新增 macOS DNS 接管：启动 `--transparent` 时用 `networksetup -setdnsservers` 把活动网络服务的 DNS 指向 `198.18.0.2`，将原 DNS 列表与 PID 写入 `~/.config/vein/dns-state.json`，退出/SIGINT/SIGTERM 时按原列表或 `Empty` 还原，启动时清理崩溃残留；接管失败会记录告警并提示手动设置 DNS。透明代理状态（PID、pf token、规则文件、是否添加路由）写入 `~/.config/vein/transparent-state.json`，启动时若发现 PID 已退出则清空 anchor、释放 token、删除路由与规则文件。macOS 分支已用 clang + `net/pfvar.h` stub 做语法检查，真实 Mac 上的 `pfctl`/`DIOCNATLOOK`/`DIOCGETSTATES`/`networksetup`/`route` 运行验收待用户环境。
- 透明 DNS 自环修复：`router.resolve_udp` 在 UDP DNS socket 上设置 `SO_MARK 0x5645494e`，Linux 透明规则在 DNS REDIRECT 之前插入 `-m mark --mark 0x5645494e -p udp/tcp --dport 53 -j RETURN`，使 Vein 自身解析 DIRECT 域名时绕过本地 Fake-IP DNS；netns 实测配置 `dns.domestic=udp://127.0.0.1:53` 时，客户端查询 `198.18.0.2:53` 得到 Fake-IP，随后 HTTP 连接 Fake-IP 经透明 TCP 还原域名并直连本地 HTTP 服务成功（修复前会再次命中 Fake-IP DNS 形成环路）。
- 透明 UDP flow 索引优化：`UdpFlowCache.entries` 改为 `std.OrderedMap`，`lookup`/`store` 的刷新、过期清理与容量淘汰通过 `get_cloned`/`remove`/`insert`/`key_at(0)` 完成，移除每次 `store` 的全表扫描与索引重建；CLI 透明 UDP 的 `direct_flows` 与 `udp_flows` 均增加 `Map<UdpFlowKey, u64>` 索引与 `seen` 时间表（`UdpFlowKey` 为 `@derive(Copy, Eq, Hash)` 的结构化四元组，替代每包字符串拼接与克隆），主循环每包按 key O(1) 定位 flow，不再 drain/rebuild 整张表；DIRECT 快速路径直接发送接收缓冲 `ubuf.view_of()`，仅在需要入队/新建 flow 时才复制 payload；`udp_flows` 将 flows/index/seen 合并到单个 `Shared<Mutex<UdpFlowTable>>`，worker 取 handles 与主循环插入/关闭/过期清理在同一锁内完成，避免索引与表不一致；仅 flow 关闭时重建索引，过期清理在主循环中每秒最多执行一次（TTL 30 秒），避免每包触发全表扫描。netns 复测：DIRECT 快速路径 3 包 echo、域名目标 worker 路径（DNS 缓存未命中经 `Outbound.serve_udp` 转发 3 包 echo）、DNS 53 绕过与 SIGTERM 清理全部通过；20 flow soak FD 12（基线）→ 32 → 空闲 35s 后 12，RSS 6288–6744 kB 稳定。
- 当前限制：透明 UDP 通过 `/proc/net/nf_conntrack` 还原原始目的地址（按客户端地址缓存 30 秒、最多 4096 条，避免每包扫描 proc 且防止长期运行缓存无限增长）；`Outbound.serve_udp` 已为 DIRECT（每 flow 一个 connected UDP socket）、AnyTLS（每 flow 一条 UoT v2 流，长度前缀 datagram 双向转发）和 Hysteria2（每 flow 在池化 QUIC 连接上建立 datagram 会话，含分片重组）实现会话式 UDP，未知代理类型仍回退为逐包 `udp_roundtrip`；mixed 入站 SOCKS5 UDP ASSOCIATE 也已改为会话式 UDP（每个关联最多 64 条 flow，按客户端地址 + 目标索引；DIRECT 目标在关联 handler 内联创建非阻塞 UDP flow 并注册到关联 poller，其余目标复用 `Outbound.serve_udp`，回复由每关联独立 reply worker 按 `UdpReply.target` 封装 SOCKS5 UDP 头后发回）；透明 TCP/DNS TCP 使用固定 worker 池与有界队列（8+256 / 2+64），UDP 使用 256 条 flow 表 + 每 flow 256 深度入站队列 + 1024 深度回复队列，队列满时新请求被关闭或丢弃；透明 UDP 的 DIRECT 快速路径覆盖 IP 目标与 DNS 缓存命中的域名目标，DNS 缓存未命中的域名目标与代理出站仍走 worker 路径；`direct_serve_udp` 与 Hysteria2 `serve_udp` 通过 `Outbound.serve_udp` 的 `wake_slot` 发布 waker 并使用 1s poll/drive 超时，调用方入队后立即唤醒；AnyTLS `serve_udp` 通过 `SessionPool.udp_mux` 将同一代理的多个 UDP flow 复用到一条共享 TLS 会话（每 flow 独立 UoT stream id，`mux_poll` 按 stream_id 路由 PSH/FIN；单 flow/≤4 flow 有待响应时阻塞 `read_frame(10ms)` 并每帧返回，>4 flow 使用非阻塞 `read_frame_now` + 10ms pending wait；会话在 flow 结束后保留供后续复用，`close_pool` 关闭）；Hysteria2 `serve_udp_pool` 通过 `Hy2Pool.udp_mux` 将同一代理的多个 UDP flow 复用到一条共享 QUIC 连接（每 flow 独立 4 字节 session_id，`hy2_mux_poll` 按 session_id 路由 datagram 并重组分片；低并发有待响应时等待至本 flow pending 减少或 10ms 超时，>4 flow 使用非阻塞 drive + 1ms pending wait 并退避至 2ms；会话在 flow 结束后保留供后续复用，`close_pool` 关闭）；AnyTLS `SessionPool` 在 acquire/put 时清理过期会话并在 put 时保留最多 8 条空闲会话（不低于 `min_idle_session`），避免持久 poller 使空闲会话 FD 无界增长；Hysteria2 `Hy2Pool` 同样在 acquire/put 时清理过期连接并最多保留 8 条空闲 QUIC 连接（空闲超时 20s、检查间隔 5s），`serve_tcp_pool` / `serve_udp_pool` / `udp_roundtrip_pool` 仅在 `.Done` 且连接未关闭时归还连接，配置重载、self-heal 与退出时关闭池；代理域名 bypass 在启动与配置热重载时解析真实 IP 并合并到 bypass 表（解析失败保留旧条目）；macOS 透明代理已实现 pf 规则、原始目的地址 shim 与系统 DNS 接管（真实 Mac 验收待做）；TUN 数据面尚未接入 CLI；`router` 的 DNS 解析已通过 `DnsTransport` 效应接口支持 UDP / DoH / DoQ，`outbound/dns` 提供 `DnsTransport.Native`（DoH HTTP/1.1 POST + DoQ RFC 9250），生产默认使用系统信任库，私有解析器可通过 `DnsServer.ca_pem` 注入 CA。

- 缺口收敛 Phase 1 更新（2026-12-29）：Hysteria2 多段端口跳跃（`hop_ranges` 全链路与 `hop_port_at` 确定性选端口）已完成；QUIC datagram 上限修复为 `min(peer max_datagram_frame_size, max_tx_udp_payload_size - 128)`，3000 字节 UDP 分片通过；Hy2/AnyTLS UDP mux 增加空闲超时、关闭会话重连、flow 结束重入与 watchdog 空闲会话清理，`route_chunk` 只复制 payload；mixed SOCKS5 UDP 多 flow job 配对竞态已修复（按 job id 存线性 Vec），`scripts/udp-mux-stress.py` 以 5 批 ×（20 关联 × 10 flow）验证 Hy2/AnyTLS 各 1000 flow 全部成功，Hy2 最大 RSS 20.9 MB / 线程 274 / FD 71，关闭后 FD 11，空闲 23s 后单关联复测 FD 回到 8；AnyTLS 最大 RSS 13.0 MB / 线程 275 / FD 70，关闭后 FD 10。偏差：4 vCPU 下 Blood blocking carrier 硬上限 254，当前每 flow 一个 `fork` 任务，真 1000 并发 flow 需后续共享事件循环/异步化；本轮验证 200 并发 × 5 批共 1000 flow。最终 64 关联 30s CPU 212 ticks（基线 227–233）、18560/18560 成功、线程 142、FD 13、RSS 20.1 MB；8 关联 callgrind 83.6k Ir/包（原始基线 133.0k，约 -37%）；测试 149/149 + 31/31、lint 0。详见 `docs/nfr-results.md`。
- 缺口收敛 Phase 2 更新（2026-12-29）：AnyTLS/Hysteria2 TCP 会话多路复用已落地（`outbound/anytls/tcp_mux.blood`、`outbound/hysteria2/tcp_mux.blood`），`serve_tcp` / `serve_tcp_pool` 改为共享 TLS 会话 / QUIC 连接上的多 stream 转发，`SessionPool`/`Hy2Pool` 持有 `tcp_mux` 并由 `close_pool` 关闭，dispatch watchdog 空闲清理同时覆盖 TCP mux；AnyTLS mux 支持 128 KiB 背压高水位、PSH/FIN 按 stream_id 分发、半关闭、超时与空闲清理，Hy2 mux 支持多 bidi stream、响应首包 `prebuf`、会话失效重连与空闲清理。新增 AnyTLS/Hy2 并发 + 顺序复用 + 重连互操作测试（目标服务器 barrier 验证 8 并发流）、AnyTLS 16 MB 背压与 200ms 超时测试；`scripts/tcp-mux-bench.py` 8/64 并发 echo flow × 10s 对比 `04a0705`：64 flow AnyTLS CPU 292→256 ticks（-12.3%）、FD 201→74、线程 142→78、建连 231→105 ms、吞吐 3,015→2,774 msg/s（-8.0%）；Hy2 CPU 623→530 ticks（-14.9%）、吞吐 2,719→2,944 msg/s（+8.2%）、FD 265→75、RSS 22.42→15.85 MB（-29.3%）、建连 220→112 ms；callgrind 2 flow × 200 echo：AnyTLS 28,941,462→14,445,944 Ir（-50.1%），Hy2 56,254,002→39,454,241 Ir（-29.9%）。偏差：raw `Libc.poll` 带超时在 fork 任务中阻塞 Blood carrier 导致并发连接 accept 饥饿，因此 relay 仅用 0 超时非阻塞探测 + `Clock.sleep` 退避；AnyTLS 吞吐较基线低约 8%，但 CPU/FD/线程/建连/每消息指令数均改善；后续如需进一步降低 64 并发 CPU，可将 client poll 与 TLS reader 收敛为每 mux 单事件循环。`blood test --skip-tag interop` 149/149、`blood test --tag interop` 35/35、`blood lint` 0 findings。详见 `docs/nfr-results.md`。
- AnyTLS TCP mux 单事件循环（2026-12-29）：`outbound/anytls/tcp_mux.blood` 新增 `TcpReader`/`TcpReader.Live`（每 mux 一个 raw 线程 + `std.sys.Poll`），统一处理 TLS 读写、client 读与非阻塞 client 写（`std.os.send` + 可写兴趣，`EAGAIN` 时保留缓冲并在可写时恢复）、EOF/FIN 与 128 KiB 背压；`TcpFlowEntry` 以唯一 `flow_key` 作为 epoll token（避免 fd 复用冲突），`TcpMux` 以 `flow_epoch`/`tls_epoch` 驱动注册刷新，`SessionPool` 在 `close_pool` 停止并 join reader；`relay_mux_stream` 改为仅等待终态 channel 并查询 `tcp_mux_flow_terminal`，不再逐消息轮询/唤醒；修复 64 帧上限或背压停止后解码器/缓冲区残留帧与 FIN 需立即续读的问题。同环境 `2086aba` 基线 64 flow × 10s：31,168 msgs / 0 错误（3,112.5 msg/s，基线 27,926 / 2,787.0，+11.7%），CPU 135 ticks（基线 270，-50.0%），峰值 FD 75（基线 74，+1 reader epoll fd）、线程 79（基线 78，+1 reader 线程）、RSS 8.31 MB（基线 8.13 MB）；8 flow：3,888 msgs（387.7 msg/s，基线 347.4，+11.6%），CPU 23 ticks（基线 45，-48.9%）。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 149/149、`blood test --tag interop` 35/35。
- 共享 UDP flow 事件循环（2026-12-29）：`outbound/api` 新增 `udp_flow_open/send/closed/close`；`outbound/anytls/udp_mux.blood` 新增 `mux_poll_all`，`outbound/hysteria2/udp_mux.blood` 新增 `hy2_mux_poll_all` 与带背压返回值的 `hy2_mux_try_send`；`Outbound.Dispatch` 为每个 `DispatchState` 启动单个 raw hub 线程（256 KiB 栈）+ 持久 poller + waker，统一驱动 direct UDP fd、AnyTLS/Hy2 mux 组轮询、每 flow FIFO `VecDeque` 发送队列、超时与关闭清理，mux 组按代理共享并在空时释放。Hy2 在 >128 flow 时每轮最多发送 2 个 datagram，发送队列背压或预算耗尽时把当前 payload 与剩余 batch 按序回队，direct `WouldBlock` 同样回队剩余 batch。mixed SOCKS5 UDP ASSOCIATE 移除每 flow `fork` 任务与 job 配对表，改为每关联将 flow 注册到 hub 并用 `udp_flow_closed` 回收，DIRECT 内联快速路径保留；旧 `Outbound.serve_udp` 保留供旧测试与兼容路径使用（CLI `--transparent` 随后已迁移到共享 hub，见下一条）。真并发压测（最终二进制）：AnyTLS 20 关联 × 50 flow = 1000/1000 成功 / 0 错误（open 67.1 ms / traffic 170.4 ms，最大 RSS 8.08 MB、线程 76、FD 73，关闭后线程 36 / FD 13）；Hy2 20 × 50 = 1000/1000 成功 / 0 错误（open 81.3 ms / traffic 607.9 ms，最大 RSS 12.30 MB、线程 75、FD 73，关闭后线程 35 / FD 13）；AnyTLS 20 × 64 = 1280/1280 成功 / 0 错误（open 10.1 ms / traffic 108.0 ms，最大 RSS 8.65 MB）；Hy2 20 × 50 × 3 批 = 3000/3000 成功 / 0 错误（各批 traffic 687.9 / 564.3 / 616.0 ms，最大 RSS 16.33 MB，关闭后 FD 13）。新增 `dispatch udp flow hub relays DIRECT flows and closes cleanly` 与 `dispatch interop: shared UDP flow hub relays AnyTLS and Hysteria2 flows`；`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 150/150、`blood test --tag interop` 36/36。
- 透明 UDP 共享 hub 迁移（2026-12-29）：CLI `--transparent` 不再为每条 UDP flow 启动 `fork` worker，改为固定 8 个 opener worker（`UdpOpenJob`/`UdpOpenResult`，负责 DNS 路由与 `Outbound.udp_flow_open`）加共享 hub；主循环按 `UdpFlowKey` 维护最多 1024 条 flow（direct 内联 + hub flow），待打开 flow 用有界 `VecDeque` 缓存首包并在 handle 就绪后按序 `udp_flow_send`，每秒通过 `udp_flow_closed` 与 30s 超时回收 flow，并修复 direct/hub flow 过期清理后的索引重建顺序；pending open 期间 poll 超时缩短到 2ms。DIRECT 且 IP/缓存命中的快速路径保留内联 UDP fd；代理与域名目标走共享 hub（AnyTLS/Hy2 复用 mux 会话）。netns 验证（最终二进制）：`scripts/transparent-soak.sh --flows 200 --idle-seconds 35` 200/200，FD 214 → 空闲 35s 后 14（基线 14）、RSS 6.78 MB；透明 AnyTLS 200 flow 对比旧路径线程 218 → 24、RSS 15.0 MB → 约 7.3–7.9 MB；AnyTLS/Hy2 各 1000 并发 flow（1000 条 flow 同时在表中）均 1000/1000 成功、线程 24/23、FD 17（AnyTLS RSS 8.33 MB，Hy2 RSS 13.48 MB）；200 Hy2 空闲 35s 后 FD 17（基线 14 + 3 个空闲 QUIC 连接 fd，无 per-flow 泄漏）；2.2s sweep 后同一 flow 继续收发（AnyTLS 与 DIRECT）以及域名目标 localhost 经代理转发均通过。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 150/150、`blood test --tag interop` 36/36。
- 透明 UDP 突发批量 conntrack 与接收缓冲优化（2026-12-29）：CLI 主循环对缓存未命中的新 flow 按最多 128 个包批量收集，一次调用新增的 `udp_original_dst_batch`；C shim 用共享手写 IPv4/端口解析器与开放寻址哈希表一次读取 `/proc/net/nf_conntrack` 匹配全部查询（重复查询键全部回填、全部命中提前退出、未命中哨兵 `UINT64_MAX`），再按原顺序回放 deferred 包；已建立 flow 的缓存命中仍走零拷贝快速路径。`open_transparent_sockets` 为透明 UDP socket 设置 4 MiB `SO_RCVBUFFORCE`（无权限回退 `SO_RCVBUF`），DNS UDP 设置 256 KiB，避免单 UDP socket 默认 212 KiB 接收缓冲在 1000 flow 突发时丢包。Hy2 hub >128 flow 预算由 4 调整为 2，稳定 1000 并发突发。netns 最终验证：优化前透明 AnyTLS 1000 flow 无 pacing 突发仅 292/1000、Hy2 745/1000（20s 超时）；优化后透明 AnyTLS 1000 flow 突发 1000/1000（205–247 ms，线程 24、FD 18、RSS 8.7 MB），Hy2 1000 flow 突发 1000/1000（726–738 ms，线程 23、FD 17、RSS 12.9–13.7 MB）；`scripts/transparent-soak.sh --flows 1000 --idle-seconds 35` 1000/1000，FD 1014 → 空闲 35s 后 14（基线 14）、RSS 7.28 MB；2.2s sweep 后同 flow 继续收发与域名目标 localhost 均通过；`scripts/udp-mux-stress.py` Hy2 20×50×3 批 = 3000/3000（各批 traffic 603.7 / 502.3 / 390.4 ms，最大 RSS 16.09 MB、线程 83、FD 73，关闭后 FD 13）。`blood check` ok、`blood lint` 0 findings、`blood test --skip-tag interop` 150/150、`blood test --tag interop` 36/36。

## 10. 未来验收标准（P1 实施时）

- Linux（容器 `--cap-add NET_ADMIN` 或 root）与 macOS 真机均可创建 TUN、接管默认流量并正常访问 HTTPS/UDP DNS。
- 代理节点 IP、LAN、回环流量 100% 不进入 TUN（抓包/路由表断言）。
- Fake-IP 分配/反查/过期/淘汰单测与属性测试全绿；DNS 拦截响应 P99 < 5ms。
- `SIGINT`/`SIGTERM` 与 `SIGKILL` 后重启均能恢复路由与 DNS，宿主机网络 100% 正常。
- 空载 RSS 增量 < 5 MB，1000 连接下无 FD 泄漏。

## 11. 缺口收敛 Phase 3 TUN spike（2026-12-29）

在 Linux netns + `/dev/net/tun` 中复跑并扩展了 `spikes/tun_probe`（新增对 Fake-IP UDP 数据包的 echo 回包，验证 TUN 读写闭环），复现脚本：`scripts/tun-spike.sh /tmp/tun-probe`（先 `blood build vein.spike.tun.main -o /tmp/tun-probe`）。实测输出：

```text
tun ready: tun0 (raw 4)
dns reply from ('198.18.0.2', 53) ancount 1 fake ip 198.18.0.3
udp echo from ('198.18.0.3', 12345) bytes 13 payload hello-tun-udp
tcp connect (expected timeout) TimeoutError
dns example.com -> 198.18.0.3
forward example.com 198.18.0.3:12345 proto 17
udp echo example.com 198.18.0.3:12345 -> 198.18.0.1:49209 bytes 13
forward example.com 198.18.0.3:443 proto 6
tun probe done
tun-spike: PASS
```

- 创建 TUN、Fake-IP 策略路由（table 2022 / pref 2000）、DNS 查询应答与 UDP 收发闭环均通过；TCP SYN 被正确反查到域名并进入 `Forward`，但由于没有用户态 TCP/IP 栈，连接按预期超时。
- `SIGTERM` 后 `tun probe done`，退出清理断言通过：`ip rule` 恢复为 baseline（无 `lookup 2022`）、`ip route show table 2022` 为空、`tun0` 设备已销毁。
- 结论与决策：完整 TUN TCP 必须引入用户态 TCP/IP 栈（lwIP/smoltcp/gVisor 或 macOS Network Extension），工作量和 FFI/安全面显著；Linux P1 已有可用的 `--transparent`（REDIRECT/TPROXY + Fake-IP DNS + TCP/UDP 数据面），满足当前 P1 目标。因此 Phase 3 不落地半成品 `--tun`（避免 TCP 静默丢包），按计划停止在 spike 结论并将完整 TUN TCP 栈作为独立评估项；macOS TUN 继续暂缓。
