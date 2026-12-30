# Vein — 极简高稳原生桌面代理客户端 PRD

- **文档版本**：v1.0
- **产品形态**：桌面原生代理客户端（CLI 内核 + 原生菜单栏 UI）
- **目标平台**：macOS（主力）、Linux
- **实现语言**：Blood（无 GC、内存安全、Typed Effects、内置形式化验证）
- **主力协议**：Hysteria2、AnyTLS

---

## 1. 产品定位与边界

### 1.1 产品愿景
打造一款**极低资源占用、弱网不假死、开箱即稳**的原生桌面代理工具。只聚焦“日常代理上网稳定靠谱”这一核心诉求，剔除传统全能代理工具（如 Surge）的调试与脚本负担，把工程精力集中在**协议健壮性、连接自愈与长稳运行**上。

### 1.2 核心设计原则
1. **稳大于全**：仅深耕 AnyTLS 与 Hysteria2 两条主力协议，不堆砌长尾协议。
2. **自愈优先**：网络切换、笔记本休眠唤醒、UDP 限速/丢包场景必须自动恢复，无需手动重启。
3. **声明式配置**：单文件配置即唯一真相源，启动与热重载前执行强类型校验，拒绝静默降级。
4. **验证驱动交付**：关键状态机、连接池、配置边界必须通过 Blood 的编译期约束、属性测试与模型检查验收。

### 1.3 明确不做（Non-Goals）
为严格控制复杂度与攻击面，以下功能**明确排除**：
- HTTP/HTTPS 抓包、MitM 证书解密、请求/响应体查看器。
- URL Rewrite、Header 改写、Mock 响应、JavaScript/Lua 脚本引擎。
- 历史与长尾代理协议（Shadowsocks / SSR / VMess / VLESS / Trojan / Snell / WireGuard）。
- 复杂去广告规则引擎与第三方插件市场（仅保留基础 `REJECT` 路由动作）。
- 订阅转换后端服务与多端云同步。

---

## 2. 技术前提与安全边界约束

> **强制风险隔离要求**：Blood 当前处于 early pre-alpha 阶段，其内置密码学（`std.crypto`）与 TLS 包（`pkg/tls`）尚未经过生产级安全审计。

为确保项目既能验证 Blood 的工程能力，又在后续具备平滑切换至生产级加密层的能力，架构必须遵守以下硬约束：
1. **加密传输层抽离**：定义独立的 `TlsTransport` 与 `QuicTransport` 抽象接口（通过 Blood `needs` / `provide` 效应注入），禁止业务逻辑直接耦合 `pkg/tls` 内部实现。
2. **双 Provider 策略**：
   - `Dev/Native Provider`：接入 Blood 原生 `pkg/tls` 与 `pkg/quic`，用于快速迭代、确定性单测与协议原型验证。
   - `Prod/FFI Provider`（预留扩展点）：支持后续通过 C ABI 无痛接入经过审计的成熟 TLS/QUIC 库，上层协议与调度代码零改动。
3. **零静默信任**：默认强制校验服务端 TLS 证书与 SNI，仅当配置显式声明 `skip_cert_verify: true` 时才允许跳过，并在 UI 与启动日志中持续高亮告警。

---

## 3. 系统架构与模块边界

```text
vein/
├── config/          # 配置 Schema、Refinement Types 校验、原子热重载
├── inbound/
│   ├── mixed/       # 单端口 HTTP / HTTPS CONNECT / SOCKS5 (TCP+UDP)
│   ├── sysproxy/    # macOS (networksetup) / Linux 系统代理托管与退出还原
│   └── tun/         # [P1] 轻量 TUN 虚拟网卡与 Fake-IP 映射
├── outbound/
│   ├── transport/   # TlsTransport / QuicTransport 效应抽象层
│   ├── anytls/      # AnyTLS 协议、Padding 引擎、会话复用池、UoT
│   ├── hysteria2/   # Hysteria2 协议、Brutal 拥塞控制、Datagram、端口跳跃
│   └── builtin/     # DIRECT / REJECT
├── router/          # 规则匹配引擎、轻量 CN GeoIP、防污染 DNS 与缓存
├── resilience/      # 策略组 (select/url-test/fallback)、休眠与网卡监听、看门狗
├── verify/          # 模型检查规范 (verify.spec) 与属性测试套件
└── ui/              # 基于 pkg/ui 的极简菜单栏客户端
```

---

## 4. 功能需求规格

### 4.1 入站接管（Inbound）

#### [P0] Mixed 本地代理端口
- **协议自适应**：监听单一本地端口（默认 `127.0.0.1:7890`），通过首字节探测自动分发：
  - `0x05` → SOCKS5（支持 `CONNECT` 与 `UDP ASSOCIATE`）
  - ASCII HTTP 方法（`CONNECT` / `GET` / `POST` 等）→ HTTP/HTTPS 代理
- **连接隔离**：每个入站连接运行在独立的 structured concurrency `scope` 内，任一侧关闭或超时均确保双向半关闭/清理，严禁 FD 泄漏。
- **系统代理接管**：
  - 提供一键开启/关闭系统代理（macOS 经 `networksetup` 设置 HTTP/HTTPS/SOCKS 代理并自动排除局域网绕过列表）。
  - 注册进程信号处理（`SIGINT` / `SIGTERM`）与异常退出钩子，进程结束前**强制恢复**原始系统代理状态，防止宿主机断网。

#### [P1] 轻量 TUN 模式
- 创建系统虚拟网卡（如 macOS `utun`）接管不遵循系统代理的终端与桌面应用。
- 内置 Fake-IP 保留网段（如 `198.18.0.0/15`），拦截 DNS 查询立即返回映射 IP，降低建连 RTT。
- 自动排除局域网网段、回环地址及所有代理节点自身 IP，严防路由环路。

---

### 4.2 出站协议支持（Outbound）

#### [P0] AnyTLS（主力 TCP / 抗指纹稳态协议）
- **传输与鉴权**：基于 TLS 1.3，支持自定义 SNI、ALPN、密码 SHA-256 鉴权。
- **流量整形（Padding Scheme）**：
  - 支持通过配置声明多行填充与分片策略（默认兼容标准 `stop=8` 规则），平滑首包长度特征。
  - 支持接收并动态应用服务端下发的 `cmdUpdatePaddingScheme` 控制帧。
- **会话复用池（Session Pool）**：
  - 维护空闲底层 TLS 会话池，支持配置 `idle_session_check_interval`、`idle_session_timeout`、`min_idle_session`。
  - 新建流优先复用最近活跃的健康会话；池空时异步建连，避免阻塞现有流。
- **UDP 承载**：通过 UoT（UDP-over-TCP）封装在复用流中转发 UDP 流量。
- **强制约束**：禁用 TCP Fast Open（TFO），避免延迟建连导致首包协商异常。

#### [P0] Hysteria2（主力高速 / 抗丢包 UDP 协议）
- **传输与认证**：基于 QUIC + HTTP/3 伪装认证握手，支持自定义密码与 SNI。
- **Brutal 拥塞控制**：
  - 要求配置声明上行/下行带宽上限（Mbps），按 Brutal 速率模型发包，在高丢包国际链路下维持稳定吞吐。
- **原生 UDP 转发**：基于 QUIC Datagram 帧转发 UDP 载荷，支持自动分片与 MTU 保护。
- **[P1] 抗干扰扩展**：
  - 支持 Salamander 流量混淆（`obfs.type = "salamander"`）。
  - 支持端口跳跃（Port Hopping）：配置端口区间与切换间隔（如 `20000-50000`, `hop_interval = 30s`），切换期间平滑过渡不中断既有流。

#### [P0] 内置出口
- `DIRECT`：直连目标地址。
- `REJECT`：静默丢弃或立即返回连接拒绝（用于阻断指定域名/IP）。

---

### 4.3 极简分流与防污染 DNS

#### 规则匹配引擎
按配置文件自上而下顺序匹配，**首次命中即终止**：
- `DOMAIN`：精确域名匹配
- `DOMAIN-SUFFIX`：域名后缀匹配
- `DOMAIN-KEYWORD`：域名关键词匹配
- `IP-CIDR` / `IP-CIDR6`：目标 IP 网段匹配（支持 `no-resolve` 标记，命中前跳过本地 DNS 解析）
- `GEOIP,CN`：内置轻量国内 IP 段库（支持离线文件替换），实现“国内直连、海外代理”
- `FINAL`：兜底规则（必填）

#### 防污染 DNS
- **双通道分流解析**：
  - 国内域名与直连规则走本地/国内 DoH 或 UDP DNS。
  - 代理规则域名优先透传域名给远端代理节点解析（Remote DNS），需要本地 IP 判定时经代理出口走可信 DoH/DoQ。
- **缓存策略**：内置固定容量 LRU 缓存，支持乐观缓存（TTL 过期瞬间先返回旧值，后台异步刷新）。

---

### 4.4 策略组与自愈机制（核心竞争力）

#### 策略组类型
- `select`：用户手动选定出口节点。
- `url-test`：按固定间隔并发探测组内所有节点延迟，自动选择延迟最低且通过健康检查的节点；引入**容差阈值**（`tolerance_ms`，默认 `50ms`）防止节点间频繁抖动切换。
- `fallback`：按顺序定义优先级列表（例如 `[hy2-main, anytls-backup]`）；当主节点连续失败或遇 UDP 阻断时，秒级自动切至备节点，主节点恢复后再平滑回切。

#### 网络变更与休眠自愈
- 监听系统网络接口变化（Wi-Fi 切换、热点切换、VPN 启停）及系统休眠/唤醒事件。
- 事件触发后执行**强制自愈流水线**：
  1. 立即排空（Drain）AnyTLS 空闲会话池中所有旧连接。
  2. 主动关闭 Hysteria2 失效 QUIC 会话并触发重连。
  3. 刷新 DNS 缓存中的活跃探活状态。
  4. 异步触发一轮快速 `url-test` / `fallback` 健康检查。
- **目标体验**：笔记本合盖数小时后重新打开，2 秒内恢复正常上网，无 30 秒卡顿假死。

#### 死连接看门狗
- 对半开 TCP 连接实施严格的读写空闲超时（默认 300 秒，`tcp_idle_timeout_sec` 可配）与活跃流上限保护（默认 256，`max_active_streams` 可配），异常挂起连接自动回收。

---

### 4.5 配置格式与热重载

#### 配置文件规范（JSON）
采用单一 JSON 文件（配合 Blood `@derive(std.Json)` 编译期生成序列化/反序列化代码）：

```json
{
  "mixed_port": 7890,
  "bind_address": "127.0.0.1",
  "mode": "rule",
  "log_level": "info",
  "tcp_idle_timeout_sec": 300,
  "max_active_streams": 256,
  "geoip_file": "/etc/vein/cn-cidrs.txt",
  "dns": {
    "domestic": ["[https://223.5.5.5/dns-query](https://223.5.5.5/dns-query)"],
    "remote": ["[https://1.1.1.1/dns-query](https://1.1.1.1/dns-query)"],
    "cache_size": 4096
  },
  "proxies": [
    {
      "name": "jp-hy2",
      "type": "hysteria2",
      "server": "hy2.example.com",
      "port": 443,
      "password": "replace-with-secret",
      "sni": "hy2.example.com",
      "up_mbps": 50,
      "down_mbps": 200,
      "hop_ports": "20000-30000",
      "hop_interval_sec": 30
    },
    {
      "name": "jp-anytls",
      "type": "anytls",
      "server": "anytls.example.com",
      "port": 443,
      "password": "replace-with-secret",
      "sni": "anytls.example.com",
      "min_idle_session": 2,
      "idle_session_check_sec": 30,
      "idle_session_timeout_sec": 60,
      "padding_scheme": [
        "stop=8",
        "0=30-30",
        "1=100-400",
        "2=400-500,c,500-1000,c,500-1000"
      ]
    }
  ],
  "proxy_groups": [
    {
      "name": "Auto",
      "type": "fallback",
      "proxies": ["jp-hy2", "jp-anytls"],
      "test_url": "[https://www.gstatic.com/generate_204](https://www.gstatic.com/generate_204)",
      "interval_sec": 120,
      "timeout_ms": 3000
    }
  ],
  "rules": [
    "DOMAIN-SUFFIX,cn,DIRECT",
    "GEOIP,CN,DIRECT",
    "IP-CIDR,192.168.0.0/16,DIRECT,no-resolve",
    "IP-CIDR,10.0.0.0/8,DIRECT,no-resolve",
    "FINAL,Auto"
  ]
}
```

#### 热重载要求
- 修改配置并保存后，先在内存中完整解析并执行所有类型/语义校验（包括检查引用节点是否存在、是否存在策略组循环引用）。
- 校验失败时**保持旧配置运行**并弹出精确错误提示；校验通过后原子切换路由表与策略组，不中断已有长连接，仅对新建连接生效。

---

### 4.6 原生菜单栏 UI（基于 `pkg/ui`）

仅保留高频刚需交互，杜绝复杂面板：
1. **状态栏图标**：4 种状态视觉区分（直连 / 规则 / 全局 / 异常断连）。
2. **下拉菜单（4 个固定区块）**：
   - **主控区**：代理总开关（联动系统代理）+ 模式切换（Rule / Global / Direct）。
   - **节点区**：当前策略组列表、选中节点、实时延迟（ms）与一键测速按钮。
   - **监控区**：实时上行/下行速率、当前活跃连接数。
   - **工具区**：重载配置、打开配置文件、复制终端代理环境变量命令（`export https_proxy=...`）、退出。

---

## 5. 强约束与自动化验证规范（Blood 工程护栏）

本项目的代码质量通过以下 **5 类机器可验证护栏** 强制兜底，任何 PR/里程碑交付均须 100% 通过：

| 护栏维度 | 对应 Blood 能力 | 必须覆盖的强约束与验收规则 |
| :--- | :--- | :--- |
| **值域与配置合法性** | Refinement Types (`where`) | 端口严格限定 `1..=65535`；带宽 `up_mbps`/`down_mbps > 0`；超时 `timeout_ms` 限定 `100..=30000`；非法字面量编译期报错，运行时输入经 `.check` 校验。 |
| **并发与资源零泄漏** | `race_ok` + `scope` | 策略组竞速测速必须使用 `race_ok`，首个可用结果返回后自动取消其余探测并完成清理；所有连接读写绑定 `scope`，退出时 FD 计数回归基线。 |
| **关键状态机不变量** | 模型检查 (`verify.spec`) | 必须通过以下不变量的穷举证明：<br>1. AnyTLS 会话池绝不把已关闭/正在排空的会话分配给新流；<br>2. 策略组故障切换期间不产生死锁或空指针路由；<br>3. 系统代理状态机在任意异常退出路径下必执行还原动作。 |
| **协议与解析健壮性** | 属性测试 (`std.Tape`) | 对 HTTP/SOCKS5 入站解析器、AnyTLS 帧解码器、规则匹配器注入随机/畸形字节流，保证零 Panic、零越界、最小复现自动收敛。 |
| **弱网确定性回归** | Typed Effects (`needs`/`provide`) | 核心代理逻辑仅依赖抽象效应 `needs { Net, Clock, SysEvent }`；CI 中注入虚拟时钟与丢包/断网模拟环境，在无外网条件下 5 秒内完成休眠唤醒、超时切换与端口跳跃回归测试。 |

---

## 6. 非功能性验收指标（NFR）

| 指标项 | 目标阈值 | 验证方式 |
| :--- | :--- | :--- |
| **空载常驻内存（RSS）** | < 20 MB | 启动静置 5 分钟采集进程 RSS |
| **高并发内存占用** | 1,000 活跃连接下 < 80 MB | 本地压测工具持续压测 10 分钟，无线性泄漏 |
| **冷启动耗时** | < 200 ms（进程启动至 Mixed 端口监听就绪） | CLI 启动计时脚本取 P99 |
| **网络切换/休眠自愈** | < 2 秒恢复代理连通性 | 模拟 `SysEvent.Wake` 与真实 Wi-Fi 切换测试 |
| **长稳运行能力** | 7×24 小时零 Panic、FD 数量稳定收敛 | 持续流量回放 + 周期性弱网注入 |
| **优雅退出与还原** | 收到 `SIGINT`/`SIGTERM` 后 < 1 秒还原系统代理 | 自动化集成测试校验 `networksetup` 状态 |

---

## 7. 分阶段交付里程碑（Roadmap）

### M1 — 极简可用内核（CLI + AnyTLS）
- **交付物**：
  - `config` 模块：JSON Schema 解析、Refinement Types 校验、循环引用检测、原子热重载。
  - `inbound/mixed`：HTTP / HTTPS CONNECT / SOCKS5（含 UDP ASSOCIATE）单端口入站。
  - `router`：基础规则引擎（`DOMAIN*` / `IP-CIDR` / `GEOIP,CN` / `FINAL`）与防污染 DNS 缓存。
  - `outbound/anytls`：基于 `TlsTransport` 抽象层的完整 AnyTLS 客户端（Padding + 会话池 + UoT）。
  - `verify`：AnyTLS 会话池 `verify.spec` 模型检查 + 入站解析器属性测试通过。
- **Go/No-Go 验收**：本地通过 Mixed 端口经真实 AnyTLS 服务端稳定访问海外网站与 UDP DNS，单测与验证套件全绿。

### M2 — 双协议高可用与自愈引擎
- **交付物**：
  - `outbound/hysteria2`：QUIC + HTTP/3 认证、Brutal 拥塞控制、Datagram UDP 转发（P1 补充 Salamander 与端口跳跃）。
  - `resilience`：`select` / `url-test` / `fallback` 策略组（基于 `race_ok`）、系统网卡与休眠唤醒监听、死连接看门狗。
  - `verify`：故障转移状态机模型检查 + 基于 `needs/provide` 虚拟时钟/弱网的确定性回归测试通过。
- **Go/No-Go 验收**：主节点（Hy2）模拟丢包或阻断后 3 秒内自动切至备节点（AnyTLS）；模拟休眠唤醒后 2 秒内自动恢复。

### M3 — 桌面端体验打磨（原生菜单栏 + 系统托管）
- **交付物**：
  - `inbound/sysproxy`：macOS / Linux 系统代理托管与异常退出强制还原机制。
  - `ui`：基于 Blood `pkg/ui` 的极简菜单栏客户端（4 状态图标 + 4 区块菜单）。
  - 可选 P1 评估：轻量 TUN 模式 + Fake-IP。
- **Go/No-Go 验收**：连续 72 小时日常主力上网测试，满足全部 NFR 内存、FD 与自愈指标；`kill -TERM` 后宿主机网络 100% 正常。