# NFR 验收结果

测量环境：Linux x86_64 云工作区（Ubuntu 24.04，Blood 0.0.23），2026-12-25。  
复现命令：

```sh
scripts/nfr.sh --idle-seconds 300 --cold-runs 20 --conns 1000 --out docs/nfr-results.md
```

## 实测结果（Linux 云工作区）

| 指标 | 目标 | 实测 | 结论 |
| :--- | :--- | :--- | :--- |
| 冷启动 P99（20 次） | < 200 ms | 6.5 ms（P50 5.8 ms） | 通过 |
| 空载 RSS（静置 300s） | < 20 MB | 5.45 MB（FD 7） | 通过 |
| 1000 活跃连接 RSS | < 80 MB | 6.93 MB（FD 1511，基线 FD 7） | 通过 |
| 连接关闭后 FD 收敛 | 回到基线 | 7（基线 7） | 通过 |
| 优雅退出 + 系统代理还原（空闲 / 活跃连接） | < 1000 ms 且 100% 还原 | 3.2 ms / 3.3 ms，还原 是 / 是 | 通过 |
| 互操作验收（自愈/切换） | 全绿 | 16/16 通过（`blood test --tag interop`） | 通过 |

说明：

- 空载 RSS 为进程启动并监听后静置 300 秒的 VmRSS；高并发为 1000 条空闲 TCP 连接到 Mixed 端口后的 VmRSS。
- 冷启动从进程 spawn 计时到 Mixed 端口可建立 TCP 连接；20 次取 P99。
- 优雅退出测量从发送 SIGTERM 到进程退出并确认 `~/.config/vein/proxy.env` 与 `sysproxy-state.json` 已清理；活跃连接场景保持一条半开 CONNECT 连接。信号处理路径先还原系统代理再退出，避免看门狗探测或活跃连接阻塞退出。
- 互操作测试使用 `scripts/interop/run-fixtures.sh` 启动的 sing-box Hysteria2 / Salamander / AnyTLS 参考服务端与端口跳跃转发器；覆盖 Hy2 阻断后 ≤3 秒切 AnyTLS、解除后 ≤2 秒回切 Hy2 的自愈断言。
- 全量非互操作测试：101 通过（`blood test --skip-tag interop`）；`blood check` ok；`blood lint` 0 findings。

## 待用户环境验收

以下两项无法在 Linux 云工作区完成，需在真实 Mac / 长期运行环境执行：

- **72 小时主力上网测试**：`scripts/nfr.sh --soak-seconds 259200 --with-interop`（需先启动 `scripts/interop/run-fixtures.sh` 并配置真实节点），记录 RSS 峰值、FD 收敛、零崩溃与自愈次数。
- **macOS 真机验收**：`networksetup` 系统代理开启/还原、`kill -TERM` 后宿主机网络 100% 正常、`NSStatusItem` 托盘图标与菜单交互（`ui/tray_macos.m` 需在 macOS 上编译验证）。
