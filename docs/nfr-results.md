# NFR 验收结果

测量环境：Linux x86_64 云工作区（Ubuntu 24.04，Blood 0.0.23），2026-12-27。  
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
| 透明 UDP flow 长稳采样（200 flow） | 空闲后 FD 收敛、无崩溃 | 200 flow 后 FD 611 → 35s 空闲后 FD 11（基线 11），RSS 6.10 MB → 11.51 MB，无崩溃 | 通过 |
| 透明 UDP 转发延迟 / 空闲 CPU（netns 基准） | P99 < 50 ms、空闲 CPU < 1% | 顺序 200 包 RTT avg 10.19 ms / P50 10.59 ms / P99 10.77 ms；空闲 CPU 0.2%（1 tick/5s）；200 包突发 200/200（约 14.8k pkt/s） | 通过 |
| 互操作验收（自愈/切换 + 会话 UDP） | 全绿 | 18/18 通过（`blood test --tag interop`） | 通过 |

说明：

- 空载 RSS 为进程启动并监听后静置 300 秒的 VmRSS；高并发为 1000 条空闲 TCP 连接到 Mixed 端口后的 VmRSS。
- 冷启动从进程 spawn 计时到 Mixed 端口可建立 TCP 连接；20 次取 P99。
- 优雅退出测量从发送 SIGTERM 到进程退出并确认 `~/.config/vein/proxy.env` 与 `sysproxy-state.json` 已清理；活跃连接场景保持一条半开 CONNECT 连接。
- 透明 UDP flow 长稳采样在 netns 中运行 `vein run --transparent`，200 个独立客户端端口各发送 1 个 UDP datagram 到 Fake-IP 目标；35 秒空闲后每 flow worker 的 UDP socket 与 poller 全部释放，FD 回到基线；随后新 flow 仍可正常转发。复现命令：`scripts/transparent-soak.sh --flows 200 --idle-seconds 35`（72 小时长稳可加 `--soak-seconds 259200`）。主循环使用持久 poller 同时监听 mixed 监听 socket 与 4 个透明 socket，无活跃 flow 时 100ms、有 flow 时 5ms 超时；每 flow 入站队列 256、回复队列 1024。
- 透明 UDP 延迟/CPU 基准在 netns 中运行 `vein run --transparent`，经 Fake-IP 目标 `198.18.0.3:18082` 的 UDP echo 顺序发送 200 包并统计 RTT，随后静置 5 秒读取 `/proc/<pid>/stat` 的 utime+stime 计算空闲 CPU，再突发 200 包；优化前同环境为 RTT avg 48.10 ms / P99 48.55 ms、空闲 CPU 1.0%、200 包突发仅 128/200。
- 互操作测试使用 `scripts/interop/run-fixtures.sh` 启动的 sing-box Hysteria2 / Salamander / AnyTLS 参考服务端与端口跳跃转发器；覆盖 Hy2 阻断后 ≤3 秒切 AnyTLS、解除后 ≤2 秒回切 Hy2 的自愈断言，以及 AnyTLS UoT v2 / Hysteria2 datagram 会话式 UDP 多包测试。
- 全量非互操作测试：119 通过（`blood test --skip-tag interop`）；`blood check` ok；`blood lint` 0 findings。mixed 入站新增 SOCKS5 UDP ASSOCIATE 会话式 UDP 多 datagram / 多目标测试，以及 CLI 端到端 SOCKS5 UDP 三包会话冒烟验证。

## 待用户环境验收

以下两项无法在 Linux 云工作区完成，需在真实 Mac / 长期运行环境执行：

- **72 小时主力上网测试**：`scripts/nfr.sh --soak-seconds 259200 --with-interop`（需先启动 `scripts/interop/run-fixtures.sh` 并配置真实节点），记录 RSS 峰值、FD 收敛、零崩溃与自愈次数。
- **macOS 真机验收**：`networksetup` 系统代理开启/还原、`kill -TERM` 后宿主机网络 100% 正常、`NSStatusItem` 托盘图标与菜单交互（`ui/tray_macos.m` 需在 macOS 上编译验证）。CI 已增加 `macos-check`（`macos-14`）job，在 macOS runner 上执行 `blood check`/`blood lint`/`blood test --skip-tag interop` 并构建 CLI 与 UI 原生 shim；真机交互验收仍需 Mac。
