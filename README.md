# Vein

极简高稳原生桌面代理客户端：CLI 内核 + 原生菜单栏 UI，实现语言为 [Blood](https://blood-lang.org/)。

产品需求见 `docs/vein-prd.md`（PRD v1.0），Phase 0 技术验证结论见 `docs/phase0-findings.md`。

## 目录

```text
vein/
├── cmd/vein/            # CLI 入口（vein run / vein check）
├── config/              # 配置 Schema、Refinement Types、原子热重载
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
├── ui/                  # 基于 pkg/ui 的极简菜单栏客户端
├── spikes/              # Phase 0 技术验证探针
├── scripts/             # CI、互操作测试（sing-box）
└── docs/                # PRD、Phase 0 结论
```

## 开发环境

- Blood 0.0.23（`workspace.blood` 已固定 `toolchain: "0.0.23"`）
- Linux x86-64：glibc 2.27+、Clang 16+
- `pkg/quic` 需要 libngtcp2 ≥ 1.16 与 OpenSSL ≥ 3.5（`SSL_set_quic_tls_cbs`）
- 互操作测试需要 Docker（sing-box 参考服务端）

```sh
export PATH="$HOME/.blood/bin:$PATH"
blood check
blood test
blood lint
```

## 当前状态

Phase 0 已完成（Go）：Blood 0.0.23 工具链、TLS 通道、Hysteria2 认证与 TCP 代理、SysEvent 原型、验证护栏均已验证。结论与复现步骤见 `docs/phase0-findings.md`。下一步进入 M1（config / AnyTLS / mixed inbound / router / CLI）。
