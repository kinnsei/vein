# Vein Harmo UI 集成说明

## 依赖与版本

- `ui/package.blood` 以 git 依赖引入纯视图包 `harmo`：`github:windrunner21/harmo-blood@v0.2.0`，路径 `pkg/harmo`（MIT License，© Harmo contributors / windrunner21）。`package.lock` 锁定 tag `v0.2.0` 对应 commit `b75bf046e3ef` 及其传递依赖（`motion`、`ui`、`ui.tokens` 等）。
- 不引入 `harmo.app`；`harmo` 为 `caps: []` 的纯 `ui.View` 组件库，不新增 FFI 或能力。
- Harmo v0.2.0 要求 Blood 0.0.26，因此 `workspace.blood`、CI 与文档已同步从 0.0.23 升级到 0.0.26。0.0.26 起 `pkg/ui` 通过 section 属性输出 `.deplibs`，不再需要旧版 `scripts/linux-gui-cc.sh` 编译器包装。

## 为什么保留 `ui.app.Runner`

Vein 的桌面 popover 需要：

- 托盘点击切换同一个窗口实例的 `visible` 状态（`WindowSpec.Standard.visible`），保持 250ms 刷新定时器不中断；
- `on_close`/`on_quit` 统一转成 `MenuAction.Quit`，退出时通知 CLI 清理；
- 现有 `TrayIcon.Native`（macOS `NSStatusItem` / Linux StatusNotifierItem）与 `window_visible` 状态机。

`harmo.app.run_with` 只接受固定窗口参数、state、draw 与 on，不暴露窗口显隐切换与定时器回调；因此保留 `ui.app.Runner`，仅使用纯视图 `harmo` 组件与 tokens。Harmo 组件在 `Runner` 的 `draw` 中直接工作。

## Blood Edition 视觉与组件映射

- 主题：`harmo.Tokens.blood()`（Blood Edition：slate `#0F1216` / `#15191E` + crimson `#C52B30` / `#E8605B`，WCAG AA），保持深色单主题。
- 直接使用 Harmo：`Tokens`、`harmo.icon`（SDF 状态图标）、`harmo.divider`、`harmo.switch`（代理开关）、`harmo.segmented`（Rule / Global / Direct，ASCII 标签）、Harmo spacing/type/radius/control 尺寸常量与按钮配色逻辑。
- 360×600 紧凑布局：
  - 头部：状态 SDF 图标 + `Vein` 标题 + 状态副标题 + 模式/连接 badge；`icon_name` 用于图标的无障碍描述。
  - 固定 banner：`last_error`（Error）、`status_message`（Info）、`insecure_proxies`（Warning），不随主体滚动隐藏。
  - 主控：代理开关行 + 模式分段控件（断开时渲染禁用态）。
  - 节点：单策略组时显示策略组名（省略号截断）+ 策略 badge；多策略组时显示 `当前/总数` 与 Harmo `icon_button` 切换条（`ChevronsLeft`/`ChevronsRight` 上一个/下一个并循环，中间显示当前组名截断 + 策略 badge），切换仅更新 UI 本地 `selected_group` 并由 250ms 快照刷新保持，节点选择命令携带所选组名；节点行显示选中 check、名称截断、健康/延迟 badge（≤100ms Success、≤300ms Warning、>300ms 或超时 Danger、无延迟 Neutral）；一键测速；无策略组/空节点显示 empty state。
  - 监控：上行、下行、活跃连接三个紧凑 stat tile。
  - 工具：重载配置、打开配置文件（长路径省略）、复制终端代理环境变量命令、退出（destructive）；按钮标签来自 `menu_sections` 保持模型/视图一致。
  - 主体放在 `v.scroll` 中，节点或 banner 增多时可滚动到全部工具；窗口仍保持 360×600。

## Linux 中文渲染适配

实测在 Linux 上直接使用 Harmo 文本组件会把中文渲染为 tofu：Harmo 组件硬编码 `ui.FACE_REGULAR/SEMIBOLD/BOLD/MEDIUM`，而 Vein 为 Linux 注册的中文 face 位于 `ui.FACE_USER` / `ui.FACE_USER + 1`（`Noto Sans CJK SC` 常规/粗体；`ui.Window.font` 只接受 `FACE_USER` 及以上槽位）。

因此新增 `ui/vein_harmo.blood` 薄适配层：

- 保留 Harmo 的 Blood Edition tokens、颜色、spacing、圆角、控件高度、SDF 图标与无文本组件（switch/divider/icon/segmented）。
- 文本型组件（按钮、badge、banner、section 标题、stat tile、empty state、禁用分段控件、节点行）按 Harmo 样式实现，但文本统一使用 `regular_face()` / `strong_face()`；Linux 指向已注册的中文 face，macOS/其他平台回退系统 face。
- 不 fork/vendoring Harmo；未来若 Harmo 支持字体槽覆盖，可逐步替换为直接组件调用。

## 测试与验证

- `ui/vein_ui_tests.blood` 新增展示辅助测试（连接/模式/延迟映射、insecure 警告）、策略组切换/回绕/快照保持与组名命令测试，以及 360×600 headless `ui.Scene` + `ui.Window.headless(.Dark)` 严格布局 lint 测试，覆盖 Rule/Global/Direct、断开/空组、多策略组长名称、错误/状态/不安全代理 banner、8 个长名称节点、长配置路径、大数值监控指标，均要求 0 findings。
- 全量：`blood check`、`blood lint`、`blood test --skip-tag interop`、`blood test --tag interop`、CLI/UI 构建。
- Xvfb 原生 E2E：真实 CLI + UI，点击模式 Global、节点 REJECT、代理开关、测速、重载配置、打开配置、复制 env、退出，验证 ack/snapshot/剪贴板/进程清理与截图中文无 tofu、无截断；双策略组配置下验证 `1/2 Auto` 切换到 `2/2 Manual` 后节点列表切换，点击 `DIRECT` 写入 `Manual` 组选择命令并使快照 `Manual.current=DIRECT`。
- 已在私有 D-Bus 会话中用最小 `StatusNotifierWatcher` 复验新 UI：StatusNotifierItem 注册成功，初始 `Title`/`IconName` 为 `Vein · Rule`/`network-vpn`，`Activate` 两次分别将 X11 窗口切到 `IsUnMapped` 与 `IsViewable`，点击 Global 后属性更新为 `Vein · Global`/`network-workgroup`。
- 限制：真实 GNOME/KDE 面板宿主渲染与 macOS 真机视觉/交互仍需对应桌面环境验收；Harmo 为 Early Preview，升级需重新验证 `package.lock`、CJK 适配层与布局 lint。
