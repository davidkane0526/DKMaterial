# DKMaterial 材质与后端调度矩阵

| 模式 ID | 枚举值 (`MaterialKind`) | 默认调度后端 (`Backend`) | 特性与支持参数 | 降级策略与说明 |
|---:|---|---|---|---|
| `0` | `Solid` | `Backend::Solid` | 纯色背景，不创建伴生窗口与 DComp 特效 | — |
| `1` | `Mica` | `Backend::DwmSystem` | Win11 Build ≥ 22621 使用 `DWMSBT_MAINWINDOW (2)` + 深浅色同步 | Build < 22621 时记 `FallbackReason::OsUnsupported` 并显式降级 `LegacyAccent` |
| `2` | `MicaAlt` | `Backend::DwmSystem` | Win11 Build ≥ 22621 使用 `DWMSBT_TABBEDWINDOW (4)` | 同上，保留与 Mica 的层次差异 |
| `3` | `DesktopAcrylic` | `Backend::CompositionGlass`（`CalibratedComposition`） | 通过 `calibrateDesktopAcrylicParams()` 在调用方的模糊、饱和度上乘校准系数，`systemLuminosity` 控制系统亚克力式的明度层，亮度和阴影照常生效，失焦保持模糊 | 可通过 `EngineOptions::acrylicStrategy = DwmTransient` 切换系统 `DWMSBT_TRANSIENTWINDOW (3)`；校准路径失败时退到 DWM/Accent，并记 `FallbackReason::CompositionFailed` |
| `4` | `Aero` | `Backend::LegacyAccent` | 调用 `SetWindowCompositionAttribute (state=3)` | 不允许透明或高对比度时退回 `Solid` |
| `5` | `GaussianBlur` | —（策略禁用） | `attach()` 固定返回 `false`（错误码 `ERROR_NOT_SUPPORTED`） | 为历史兼容保留模式槽位，引导使用 Mode 3 或 Mode 8 |
| `6` | `LiquidGlass` | `Backend::OpticalGlass` | 单层清透模糊 + 顶部高光、底部反光、菲涅尔边缘 | 无光学条件或透明禁用时降级 `Solid` |
| `7` | `AlphaTransparency` | `Backend::AlphaSurface` | 不接管伴生底衬，交由宿主 D2D/透明交换链直接透明绘制 | — |
| `8` | `PersistentAcrylic` | `Backend::CompositionGlass` | 完整支持实时模糊、饱和度、亮度、Tint/Overlay、外环阴影、气泡尖角及子控件形状遮罩 | 高对比度或系统关闭透明效果时记录 `FallbackReason::PolicyDisallowed` |

### 1.1 新增的三个可选路径

- **模式 3 的官方亚克力配方**：校准路径按 WinUI `AcrylicBrush`（microsoft-ui-xaml，MIT）的明度配方组成一张特效图：背景先叠在不透明的兜底色上 → 模糊 → 饱和度 → 与明度色做 Color 混合 → 与 Tint 色做 Luminosity 混合 → 曝光（亮度）→ 2% 平铺噪点。`systemLuminosity` 就是配方里的明度不透明度（0–100%）。合成器不接受这张图时回到 1.0 的分层做法；拿不到画噪点用的 D3D 设备时只去掉噪点。
- **`kGlassFlagPreferHostBackdrop`（模式 3、8，Win11 22000+）**：玻璃直接画在宿主窗口里（`HostBackdropBrush`），不再创建伴生窗口，报告 `Backend::HostBackdrop`（7）。这种模式没有外阴影。系统或窗口做不到时退回伴生窗口，`fallbackReason` 为 `OsUnsupported` 或 `CompositionFailed`，state 为 2。用 `WS_EX_LAYERED` / `UpdateLayeredWindow` 绘制的宿主可能不支持这种模式，需要实机确认。
- **Win11 21H2 上的 Mica**：22000–22620 没有 `DWMSBT`，改用未公开的 DWM 属性 1029 打开 Mica；该版本没有 Mica Alt，模式 2 会拿到 Mica 并报告 `OsUnsupported`。
- **`kGlassFlagSolidFallback`**：系统不允许透明（关闭透明效果、高对比度等）时，在宿主背后画不透明的 `rgb`（高对比度下用系统窗口色），报告 `Backend::SolidColor`（8）、`PolicyDisallowed`、state 2，而不是直接失败。模式 0 加这个标志时也会画这层纯色背景。

这两个标志都在 attach 时决定后端；`update()` 里改动它们会自动重新 attach。


## 每种材质的可调参数

每种材质只读取下表里打勾的参数，其余参数传了也不生效。程序里用 `materialParamSpec(kind)`（C++）/ `dkm_query_param_spec_v1`（C ABI）/ `material_param_spec`（Python）查询同一张表，设置界面可以只显示这些控件；挂上之后用 `MaterialSession::paramSpec()` / `dkm_query_session_param_spec_v1` 查询窗口实际拿到的后端（例如旧系统上 Mica 退到 Accent 时会多出颜色和不透明度）。

| 参数 | 0 Solid | 1/2 Mica / Mica Alt | 3 Desktop Acrylic（校准） | 4 Aero | 5 Gaussian | 6 Liquid Glass | 7 Alpha | 8 Persistent Acrylic |
|---|:-:|:-:|:-:|:-:|:-:|:-:|:-:|:-:|
| 颜色 `rgb` | | | ✓ | ✓ | | ✓ | | ✓ |
| 不透明度 `tint` | | | ✓ | ✓ | | ✓ | | ✓ |
| 叠加 `overlay` | | | ✓ | ✓ | | ✓ | | ✓ |
| 模糊 `blur` | | | ✓ | | | ✓ | | ✓ |
| 饱和度 `saturation` | | | ✓ | | | ✓ | | ✓ |
| 亮度 `brightness`（25–200） | | | ✓ | | | ✓ | | ✓ |
| 明度层 `systemLuminosity` | | | ✓ | | | | | |
| 圆角 `cornerRadiusDip` | | ✓（直角/小/圆三档） | ✓ | ✓（三档） | | ✓ | | ✓ |
| 阴影 `shadowStrength` | | | ✓ | | | ✓ | | ✓ |
| 深色 `kGlassFlagDark` | | ✓ | ✓ | ✓ | | ✓ | | |
| 气泡尖角 `setBubbleBeak` | | | ✓ | | | | | ✓ |
| 控件挖空 `paintControl`（弹窗角色） | | | ✓ | | | | | ✓ |
| 整体淡入淡出 `setOpacity` | | | ✓ | | | ✓ | | ✓ |
| 玻璃厚度（立体边）`setGlassEdge`（1.2） | | | ✓ | | | ✓（默认开） | | ✓ |

模式 3 选 `DesktopAcrylicStrategy::DwmTransient` 时走系统亚克力，只剩深色和圆角三档。模式 3、8 拿到 `HostBackdrop` 时少了阴影，其余同上表；`SolidColor` 只读颜色、圆角、阴影和不透明度。不支持的气泡尖角通过 C ABI 调用时返回 `E_NOTIMPL`。

## 玻璃厚度（立体边，1.2）

`GlassEdgeV1` 在玻璃轮廓内侧叠几层高光描边，让面板看起来像一块有厚度的玻璃。由模式 3、6、8 的伴生后端（`CompositionGlass`、`OpticalGlass`、`HostBackdrop`）画在玻璃的视觉树里，位于宿主自己的前景之下。

| 字段 | 范围 | 含义 |
|---|---|---|
| `thicknessDip` | 0–16 dip | 整条立体边的宽度，0 = 不画 |
| `layers` | 1–8 | 叠几层描边。宽度按 1.1 的外 1.25 : 内 1.4 的比例分配；第 3 层起向内逐层变淡 |
| `lightAngleDeg` | 0–360° | 光从哪边来：0 上、90 右、180 下、270 左，315 = 左上（1.1 的对角方向） |
| `intensity` | 0–200 % | 高光强度，100 = 标准 |

- 没调用过 `setGlassEdge()` 的窗口用 `defaultGlassEdge(kind)`：模式 6 是 1.1 的两层描边（2.65 dip、2 层、左上光、100%），和 1.1 逐像素相同；模式 3、8 默认不画。
- 值属于会话：C++ 的 `MaterialSession` 在 `attach()` / `detach()` 之间保留；C ABI 在同一个窗口换材质（重新 attach）时也保留，直到 `dkm_detach`。`dkm_set_glass_edge_v1(hwnd, NULL)` / `resetGlassEdge()` 回到默认。
- 只改光的方向时只移动渐变端点，可以跟着动画每帧调用。
- 后端不画立体边时（DWM、Accent、Alpha、纯色）返回 `E_NOTIMPL`，值仍保留给下次 attach。气泡尖角形状上不画。
- 查询范围和默认值：`glassEdgeSpec(kind)` / `dkm_query_glass_edge_spec_v1` / Python `glass_edge_spec()`；`MaterialParam` 里对应 `kParamGlassEdge`。
