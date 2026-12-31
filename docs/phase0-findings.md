# Phase 0 技术验证结论（Go/No-Go）

- 日期：2026-12-25
- 工具链：Phase 0 验证时为 Blood 0.0.23；当前工作区已升级并固定为 Blood 0.0.26（Harmo UI 依赖要求，`workspace.blood` 已同步）
- 环境：Ubuntu 24.04 x86-64、Clang 18.1.3、OpenSSL 4.1.1（/usr/local）、libngtcp2 1.27.0（/usr/local）、Docker 29.10.2
- 结论：**Go**。三个主要缺口都有可落地的方案与估算，可以进入 M1；Brutal 拥塞控制是唯一可能影响 M2 范围的风险项。

## 1. 工具链与仓库

- Blood 0.0.23 安装成功；`blood new` / `check` / `test` / `build` / `run` 全部通过。
- `vein` 工作区已建立：`workspace.blood` + 13 个包（`cmd/vein`、`config`、`inbound/*`、`outbound/*`、`router`、`resilience`、`verify`、`ui`）+ 4 个 Phase 0 spike 包。
- 包名统一加 `vein.` 前缀，避免与 Blood 自带 `pkg/verify`、`pkg/ui`、`pkg/config` 冲突。
- `blood check`、`blood lint`（0 findings）、`blood test`（30 个测试全绿）通过。
- CI：`.github/workflows/ci.yml` 安装 Blood 0.0.26 后跑 check/lint/test；`scripts/ci.sh` 默认跳过 `interop` 标签测试。

## 2. Spike A — TLS 通道（`spikes/tls_probe`、`outbound/transport`）

**验证结果（通过）**

- `pkg/tls` + `pkg/tls/io` 对 OpenSSL 4.1.1 `s_server` 完成 TLS 1.3 握手：SNI `localhost`、ALPN 协商为 `h2`、用测试 CA 校验服务端证书、记录层收发 `ping\n` → `gnip\n`。
- 空信任库会拒绝服务端证书（fail-closed），符合“零静默信任”。
- 已定义 `TlsTransport` 效应接口（`connect` / `read` / `write` / `close`）与 `TlsStream` 线性句柄：
  - `TlsTransport.Native`：基于 `pkg/tls/io` 的 Native provider。
  - `FakeTransport`：测试用 provider，证明业务函数 `echo_via_transport` 只依赖 `TlsTransport` 效应，不直接依赖 `pkg/tls`。
- 测试：`blood test outbound/transport`、`blood test spikes/tls_probe`（interop 标签）。

**发现与决策**

- `pkg/tls` **没有** `skip_cert_verify` 模式：`ClientConfig` 始终要求 `TrustStore`。Native provider 对 `skip_cert_verify: true` 返回 `TlsError.Unsupported`，不会静默信任；`QuicTransport.Native` 支持显式 `InsecureSkipVerify`。CLI 启动/重载/`vein check` 与 UI 菜单在配置启用 `skip_cert_verify` 时输出告警。
  - 方案：`skip_cert_verify` 由后续的 FFI provider（OpenSSL）实现，或给 `pkg/tls` 提交一个小扩展；预计 1–2 天。
- `pkg/tls` 不支持会话恢复 / 0-RTT。AnyTLS 的会话池复用完整 TLS 会话，不依赖 TLS 恢复，因此不影响 M1。
- `pkg/tls` 未审计：按 PRD 通过 `TlsTransport` 隔离，Native provider 仅用于开发/测试，生产前切 FFI provider 或等待审计。

## 3. Spike B — QUIC / Hysteria2 通道（`spikes/h3_probe`）

**环境准备**

- `pkg/quic` 需要 libngtcp2 ≥ 1.16 与 OpenSSL ≥ 3.5（`SSL_set_quic_tls_cbs`）。已从源码构建 OpenSSL 4.1.1 与 libngtcp2 1.27.0 到 `/usr/local`（`/usr/local/lib64` 已加入 ldconfig，并软链到 `/usr/local/lib` 供 `-L/usr/local/lib` 使用）。
- 参考服务端：`ghcr.io/sagernet/sing-box:latest`（1.14.11），Hysteria2 监听 UDP 18443，自签证书由 `scripts/gen-test-certs.sh` 生成。

**验证结果（通过）**

- 用 `pkg/http/h3` 的 `Client` 对 sing-box 发起 Hysteria2 认证请求（`POST /auth`，`hysteria-auth` / `hysteria-cc-rx` / `hysteria-padding`）：返回 `233`，`hysteria-udp: true`；错误密码被拒绝。
- 用 `quic.Client` + `http.h3` 公开的 QPACK/帧编码器实现最小认证（不经过 `http.h3.Client`），随后：
  - 打开 Hysteria2 TCP 请求流（varint `0x401` + 地址 + padding）；
  - 读取 `TCPResponse`（status 0）；
  - 通过代理向本地 HTTP 目标 `127.0.0.1:18080` 发 GET，收到 `hello-vein`。
- 结论：`pkg/quic` + `pkg/http/h3` 足以承载 Hysteria2 的认证与 TCP 代理路径；`http.h3.Client` 隐藏了底层 `quic.Client`，Hysteria2 采用已验证的“raw QUIC + 最小 H3 认证”路径（或后续给 `pkg/http/h3` 加 accessor）。

**Brutal 拥塞控制（关键风险）**

- ngtcp2 公开 API 只支持 `NGTCP2_CC_ALGO_RENO` / `CUBIC` / `BBR`；`ngtcp2_cc` 是内嵌在 `ngtcp2_conn` 里的函数指针表，`ngtcp2_conn.c` 用 `switch (settings->cc_algo)` 初始化，没有自定义 CC 钩子，也没有直接设置 cwnd / pacing 的公开接口。
- 可行方案：
  1. **给 ngtcp2 打补丁**（推荐）：新增 `NGTCP2_CC_ALGO_BRUTAL`、`ngtcp2_cc_brutal` 实现与速率参数注入（`up_mbps` / `down_mbps`），在 `quic_shim.c` 暴露配置。改动集中在 `ngtcp2_cc.{c,h}`、`ngtcp2_conn.c`、`ngtcp2.h` 与 shim，预计 3–5 天；需要固定 ngtcp2 版本并维护补丁。
  2. **换用可插拔 CC 的 QUIC 库**（如 quiche）作为 FFI provider：工作量更大（约 1 周+），但长期更可控。
  3. **降级**：先用 BBR/Cubic 交付 Hysteria2 其余能力，Brutal 作为后续项。这会改变 M2 范围，需确认。
- Salamander / 端口跳跃：`quic.Client` 自己持有 UDP socket，不暴露原始包钩子；改用 sans-I/O `quic.Connection`（`read_packet` / `write_packet`）+ 自有 UDP socket 即可在包层做 Salamander XOR 与目标端口切换。无阻塞。

## 4. Spike C — 平台事件与菜单栏（`spikes/sysevent_probe`）

**SysEvent**

- `std.sys` 没有网络变更 / 休眠唤醒事件 API。
- 已定义 `SysEventSource` 效应与可移植的 `Polling` provider：
  - 网卡变化：对比 `std.sys.Net.local_addrs()` 快照；
  - 休眠唤醒：对比 wall clock 与 monotonic clock 的差值跳变（休眠时 monotonic 停走、wall 继续走）。
- 测试通过：地址集合 diff、wall 跳变判定、安静主机 50ms 轮询无事件。
- 生产 provider 方案：
  - macOS：`NWPathMonitor`（Network.framework）或 `SCNetworkReachability` + `NSWorkspace.willSleepNotification` / `didWakeNotification`，通过 `pkg/objc` / FFI 接入；
  - Linux：netlink（`RTMGRP_LINK | RTMGRP_IPV4_IFADDR`）+ logind D-Bus `PrepareForSleep`；
  - 轮询 provider 作为兜底与 CI 可注入实现。
- 已落地 Linux 原生 provider：`resilience/sysevent_shim.c` 打开 `NETLINK_ROUTE` 并订阅 `RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR`，`SysEventSource.Native` 通过 `SysEventShim` 等待/排空 netlink 事件并保留 wall-clock 跳变唤醒检测；其他平台 shim 返回 `-ENOTSUP`，provider 自动回退到地址轮询。CLI `vein run` 已切换到 `SysEventSource.Native`。`scripts/sysevent-netlink-test.sh` 在 `unshare -Urn` 网络命名空间内创建/删除 veth 验证 `InterfaceChanged` 事件；macOS 原生后端已补 `resilience/sysevent_macos.m`（`NWPathMonitor` 监听接口变化、`NSWorkspaceDidWakeNotification` 监听唤醒，经非阻塞 pipe 复用同一 fd 接口），仍需真实 Mac 编译/运行验收。

**菜单栏 / Tray UI**

- `pkg/ui` 已有做 popover 所需的能力：
  - `SurfaceMode.FloatingPanel`（无边框、浮于其他应用之上、可非激活焦点、`Window.set_visible` 显隐）；
  - `SurfaceMode.OverlayHud`、`Window.panel_origin`、`WindowHost.set_panel_origin`、`WindowHost.set_dock_icon_visible`、`Window.watch_fd`。
- 缺的只是**状态栏图标**本身：`pkg/ui` 没有 `NSStatusItem` / StatusNotifierItem API。
  - macOS：用 `pkg/objc` + FFI 调 `NSStatusBar.systemStatusBar` / `statusItemWithLength:` / `button`（4 状态模板图标），点击切换 `pkg/ui` 的 `FloatingPanel`；
  - Linux：StatusNotifierItem（D-Bus）或 AppIndicator；
  - 预计 2–3 天。
- `pkg/ui` 在 Linux 上已实测可编译并打开原生窗口：需要 Clang 19+、Wayland/XCB/xkbcommon/FreeType/HarfBuzz/Fontconfig 开发包、Vulkan 驱动、wgpu-native v29 与 `Noto Sans CJK SC` 字体；Blood 0.0.23 时代 `ui_linux.h` 的 `.deplibs` 使用 GNU inline asm，需要 `BLOOD_CC` 包装改写 `-fno-gnu-inline-asm`，0.0.26 起改为 section 属性输出 `.deplibs`，已验证可直接用默认 Clang 构建/测试。macOS 需要 Xcode CLT 16.3+，真机验收仍需真实 Mac。
- 已落地：`ui/tray_macos.m`（`NSStatusItem`，4 状态图标、标题与点击激活）与 `ui/tray_linux.c`（StatusNotifierItem over D-Bus，`dlopen("libdbus-1.so.3")` 动态加载，无会话总线时降级），由 `TrayIcon.Native` provider 统一接入；Linux 原生窗口已在 Xvfb 中完成中文渲染、滚动与真实 CLI 联动验证，并在私有 D-Bus 会话中用最小 StatusNotifierWatcher 验证托盘注册、属性更新、点击切换窗口显隐与退出（详见 `docs/nfr-results.md`），Linux 真实桌面宿主托盘与 macOS 真机交互验收仍需用户环境。
- Harmo UI（2026-12-31）：`ui` 引入 Harmo v0.2.0（`pkg/harmo`，MIT，lockfile 锁定）并使用 Blood Edition tokens、SDF 图标、switch 与 segmented；因 Harmo 文本组件硬编码系统 face 槽在 Linux 上中文为 tofu，`ui/vein_harmo.blood` 提供 CJK-safe 文本/按钮/banner/节点行等适配层，继续使用 `ui.FACE_USER`/`FACE_USER + 1` 注册的 `Noto Sans CJK SC`；保留 `ui.app.Runner` 以维持托盘显隐、250ms 刷新与 `on_close`/`on_quit`。工具链同步升级到 Blood 0.0.26，详见 `docs/ui-harmo.md`。

## 5. Spike D — 验证护栏（`spikes/verify_probe`）

- `verify.spec` 模型检查：AnyTLS 会话池模型（Idle / Active / Draining / Closed + Acquire / Release / Drain / CloseDraining / Replenish / CloseIdle）：
  - 正确模型 → `Proof.Proved`；
  - 植入“把 Draining 会话分配给新流”的 bug → `Proof.Violated` 被捕获。
- `std.Tape` 属性测试：长度前缀帧解码器 200 次随机输入，零 Panic，且 `Some` 结果满足 `len <= 1024`、`consumed == len + 2`、`consumed <= 输入长度`。
- `std.sim.SimHost` 弱网确定性测试：虚拟时钟 + `NetFaults.base_delay_ns`，30ms 延迟在 100ms 截止内成功；200ms 延迟在 50ms 截止内确定性超时。
- 6 个测试总耗时约 3 秒，适合放进 CI。

## 6. Go/No-Go 与后续

| 缺口 | 方案 | 估算 | 阻塞？ |
| :--- | :--- | :--- | :--- |
| Brutal CC | 给 ngtcp2 打补丁（首选）或换 quiche FFI；降级 BBR/Cubic 需确认 | 3–5 天 | 不阻塞 M1，M2 前完成 |
| 菜单栏图标 | `pkg/ui` FloatingPanel + NSStatusItem / StatusNotifierItem shim | 2–3 天 | 不阻塞 M1/M2 |
| SysEvent | Linux netlink 与 macOS NWPathMonitor/NSWorkspace 原生 provider 已实现；macOS 待真机编译/运行验收 | 2–3 天 | 不阻塞 M1 |
| `skip_cert_verify` | FFI provider 或扩展 `pkg/tls` | 1–2 天 | 不阻塞 M1 |
| DoH/DoQ 客户端 | 已完成：`router` 的 `DnsTransport` 效应接口 + `outbound/dns` Native provider（DoH HTTP/1.1 POST / DoQ RFC 9250，经 `TlsTransport` / `QuicTransport`） | M1 内 | 不阻塞 |

**结论：Go，进入 M1。** 建议 M1 先做 `config`、`outbound/transport`、`outbound/anytls`、`inbound/mixed`、`router`/DNS、`outbound/builtin` 与 CLI；M2 开头先落地 ngtcp2 Brutal 补丁，再实现 Hysteria2 与 `resilience`。

## 7. 复现

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood check
blood lint
blood test --skip-tag interop        # 纯 Blood 测试
scripts/interop/run-fixtures.sh &    # 启动 s_server / DoH / sing-box / 本地 HTTP 目标
blood test --tag interop             # 互操作测试
```
