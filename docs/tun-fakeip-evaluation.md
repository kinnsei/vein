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

- 默认网段 `198.18.0.0/15`（`FAKE_IP_BASE = 0xC6120000`，`FAKE_IP_SIZE = 131072`），可用 `FakeIpPool.with_config` 调整。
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

- Fake-IP 表默认容量 4096：每条目约 4B IP + 8B 时间戳 + 域名（平均 <64B）+ Vec 开销，常驻约 0.3–0.5 MB；后续可换 `std.Map` 做 O(1) 反查（当前线性扫描在 4096 条目内为微秒级，足够 MVP）。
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

## 6. 工作量估算与建议

- Linux TUN shim + 路由/DNS 接管 + 退出还原：约 1–2 周（含容器内 `CAP_NET_ADMIN` 集成测试）。
- macOS `utun` shim + 路由/DNS + 权限 helper：约 2–3 周（含真机验证与签名评估）。
- Fake-IP 分配器与单测：已完成（本次 M3）。
- 建议：M3 保持 P0 范围（sysproxy + UI + NFR），TUN/Fake-IP 作为 M3 后的 P1 迭代；下一步先做 Linux 容器内 TUN FFI spike（验证 `/dev/net/tun`、路由排除与 DNS 劫持），再决定 macOS 分发形态。

## 7. 未来验收标准（P1 实施时）

- Linux（容器 `--cap-add NET_ADMIN` 或 root）与 macOS 真机均可创建 TUN、接管默认流量并正常访问 HTTPS/UDP DNS。
- 代理节点 IP、LAN、回环流量 100% 不进入 TUN（抓包/路由表断言）。
- Fake-IP 分配/反查/过期/淘汰单测与属性测试全绿；DNS 拦截响应 P99 < 5ms。
- `SIGINT`/`SIGTERM` 与 `SIGKILL` 后重启均能恢复路由与 DNS，宿主机网络 100% 正常。
- 空载 RSS 增量 < 5 MB，1000 连接下无 FD 泄漏。
