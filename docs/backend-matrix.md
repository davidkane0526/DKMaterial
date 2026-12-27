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

- **模式 3 的官方亚克力配方**：校准路径按 WinUI `AcrylicBrush`（microsoft-ui-xaml，MIT）的明度配方组成一张特效图：背景先叠在不透明的兜底色上 → 模糊 → 饱和度 → 与明度色做 Color 混合 → 与 Tint 色做 Luminosity 混合 → 曝光（亮度）→ 1% 平铺噪点（均匀的蓝噪声，比 WinUI 的 2% 更细更淡）。`systemLuminosity` 就是配方里的明度不透明度（0–100%）。合成器不接受这张图时回到 1.0 的分层做法；拿不到画噪点用的 D3D 设备时只去掉噪点。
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
| 浮起（外描边和阴影）`setElevation`（1.4） | | | ✓（弹窗默认开） | | | ✓ | | ✓（弹窗默认开） |
| 玻璃厚度（立体边）`setGlassEdge`（1.2） | | | ✓ | | | ✓（默认开） | | ✓ |
| 亮度曲线 `setGlassTone`（1.2，浅色地板 / 深色天花板） | | | ✓ | | | | | ✓ |

模式 3 选 `DesktopAcrylicStrategy::DwmTransient` 时走系统亚克力，只剩深色和圆角三档。模式 3、8 拿到 `HostBackdrop` 时少了阴影（浮起只画外描边），其余同上表；`SolidColor` 只读颜色、圆角、阴影和不透明度。不支持的气泡尖角通过 C ABI 调用时返回 `E_NOTIMPL`。

## 界面用语（宿主设置页统一用这套名称）

各个宿主的设置页用同一套名称，用户在不同软件里看到的才是同一个东西。

| 材质 | 中文 | 英文 |
|---|---|---|
| 0 `Solid` | 纯色 | Solid color |
| 1 `Mica` | 云母 | Mica |
| 2 `MicaAlt` | 云母 Alt | Mica Alt |
| 3 `DesktopAcrylic` | 桌面亚克力 | Desktop acrylic |
| 4 `Aero` | Aero 玻璃 | Aero glass |
| 6 `LiquidGlass` | 液态玻璃 | Liquid glass |
| 7 `AlphaTransparency` | 纯透明 | Transparent |
| 8 `PersistentAcrylic` | 常驻亚克力 | Persistent acrylic |

| 参数 | 中文 | 英文 |
|---|---|---|
| `GlassStyleV1::thickness` | 材质厚度（0 超薄，33 薄，67 标准，100 厚） | Material thickness |
| `GlassStyleV1::accent` | 强调色浓度（颜色来自 `accentRgb`，即强调色） | Accent color strength |
| `GlassStyleV1::fill` | 底色浓度 | Surface color strength |
| `GlassEdgeV1::thicknessDip` | 玻璃厚度 | Glass thickness |
| `GlassEdgeV1::lightAngleDeg` | 光照方向 | Light direction |
| `GlassEdgeV1::intensity` | 边缘高光 | Edge highlight |
| `ElevationV1::outlineOpacity` | 外描边 | Outline |
| `ElevationV1::shadowOpacity` | 阴影浓度 | Shadow strength |

模式 3、8 设了 `GlassStyleV1` 之后，颜色和浓淡都由玻璃自己画，宿主不要在上面再叠一层底色，否则会盖住这些参数的效果。

## 浮起（外描边和阴影，1.4）

Windows 11 的菜单不在玻璃内侧画高光。它的层次来自两样东西：一圈半透明的黑色描边，加上一层往下落的阴影。`ElevationV1` 就是这两样。深色菜单的描边在玻璃外面，直接压在没模糊的桌面和阴影上，玻璃向内缩一圈；浅色菜单的描边画在玻璃自己的边上，桌面和阴影都不会透上来，压在白底上一圈亮度一致。外形尺寸都不变。

| 字段 | 范围 | 菜单预设（深色 / 浅色） |
|---|---|---|
| `outlineDip` | 0–4 dip | 1，按整像素取整（150% 缩放是 2 px） |
| `outlineOpacity` | 0–100 %，黑色 | 20 / 8 |
| `shadowOpacity` | 0–100 %，黑色 | 18 / 10 |
| `shadowBlurDip` | 0–64 dip | 22 / 13 |
| `shadowOffsetDip` | 0–32 dip | 8 / 10 |
| `flags` | `kElevationOutlineOnGlass` = 描边画在玻璃边上 | 0 / `kElevationOutlineOnGlass` |

- 数值都在白底、150% 缩放下实测：深色按开始菜单的右键菜单（描边等于 WinUI 的 `SurfaceStrokeColorFlyout`），浅色按标准 Win32 菜单。只有深色阴影有意调得更柔：实测是 26%、模糊 16 dip，围着大面板压在白底上显得生硬。
- 默认值看材质、角色和主题：模式 3、8 的 `Menu`、`Dialog`、`Tooltip` 用 `menuElevation(dark)`，深浅跟随 `kGlassFlagDark`；其他角色和模式 6 默认没有。
- 和 `shadowStrength` 的关系：调用过 `setElevation()` 就只看它；没调用过时，`shadowStrength > 0` 会替换默认阴影，描边保留。
- `setElevation(ElevationV1{})` 全部关掉，回到 1.3 的样子；`resetElevation()` / `dkm_set_elevation_v1(hwnd, NULL)` 回到默认。
- 宿主前景如果画满整个窗口，会盖住描边那一圈，要给边缘留出 1 dip。
- 想要 Windows 菜单的样子时不要再开立体边（`setGlassEdge`），两者的立体感方向相反。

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

## 亮度曲线（地板 / 天花板，1.2）

1.1 的白色亚克力盖在黑色窗口上会透出灰色，黑色亚克力盖在白色窗口上也一样。`GlassToneV1` 给玻璃加一条只动亮度的曲线：

- 浅色主题，`floor > 0`：`输出 = floor + (1 − floor) × 输入 ^ exponent`，黑底被抬到 `floor`，白底不变
- 深色主题，`ceiling > 0`：`输出 = ceiling − ceiling × (1 − 输入) ^ exponent`，白底被压到 `ceiling`，黑底不变

R、G、B 用同一条曲线（D2D GammaTransfer），所以色相不变；曲线压缩掉的对比度用饱和度补回去（以 Rec.601 亮度为中心的 ColorMatrix，最多 4 倍），背后的颜色基本保住。

| 字段 | 范围 | 含义 |
|---|---|---|
| `floor` | 0–0.85 | 浅色玻璃最暗能有多暗，0 = 关（1.1 的样子） |
| `ceiling` | 0 或 0.15–1 | 深色玻璃最亮能有多亮，0 = 关 |
| `exponent` | 0.5–1.0 | 中间调曲线，推荐 0.75；两者都关时不起作用 |

- 只在模式 3 和 8（`CompositionGlass`、`HostBackdrop`）里画；浅色主题只看 `floor`，深色主题只看 `ceiling`；模式 6 和其他后端忽略它。`paramSpec()` 带 `kParamGlassTone` 时表示当前后端会读它，否则 `setGlassTone()` 返回 `E_NOTIMPL`，值仍保留。
- 模式 8 把曲线放在玻璃最后，并按着色层的颜色和透明度移动曲线端点，保证叠完着色后正好落在 `floor` / `ceiling`。模式 3 把曲线放在模糊、饱和度之后，亮度和着色混合之前，所以成品比设定值更亮（浅色）或更暗（深色）一些，要用比模式 8 小的值。
- CI 实测（0–255）：亮度是玻璃盖在黑 / 50% 灰 / 白背景上的亮度；色度是盖在红 / 绿 / 蓝背景上的最大减最小通道，越大颜色越浓。浅色玻璃着色 F4F7FA、16、叠加 42；深色 202020、叠加 24：

  | 设置 | 黑 | 灰 | 白 | 红 | 绿 | 蓝 |
  |---|---|---|---|---|---|---|
  | 模式 8 浅色默认 | 129 | 190 | 251 | 97 | 74 | 102 |
  | 模式 8 浅色 + 地板 0.6 | 153 | 212 | 251 | 79 | 72 | 79 |
  | 模式 8 浅色 + 地板 0.78 | 199 | 230 | 251 | 54 | 69 | 55 |
  | 模式 3 浅色明度 80 | 196 | 221 | 246 | 45 | 43 | 44 |
  | 模式 3 浅色明度 80 + 地板 0.5 | 221 | 236 | 246 | 30 | 43 | 30 |
  | 模式 3 浅色明度 65 + 地板 0.5 | 203 | 229 | 247 | 45 | 61 | 44 |
  | 模式 8 深色默认 | 12 | 93 | 173 | 131 | 94 | 130 |
  | 模式 8 深色 + 天花板 0.45 | 12 | 54 | 115 | 123 | 71 | 133 |
  | 模式 8 深色 + 天花板 0.3 | 12 | 39 | 76 | 110 | 57 | 124 |
  | 模式 3 深色默认 | 23 | 67 | 110 | 125 | 78 | 140 |
  | 模式 3 深色 + 天花板 0.5 | 23 | 41 | 67 | 117 | 60 | 150 |
  | 模式 3 深色 + 天花板 0.3 | 23 | 34 | 49 | 112 | 54 | 164 |

  曲线把黑白之间的差距压小了，这就是“不发灰”的代价：背景透出来的明暗变少。深色玻璃上颜色几乎不掉；浅色玻璃本身接近白，抬高地板后颜色会变淡，饱和度补偿能补回一部分。
- 推荐值：模式 8 浅色地板 0.6–0.78，深色天花板 0.3–0.45；模式 3 浅色用明度 65 + 地板 0.5（亮度接近明度 80，绿色更浓），深色天花板 0.5。
- 开着时改 `floor` / `ceiling` / `exponent` 只更新效果属性；打开、关闭、切深浅色或者饱和度补偿变化较大时会重建玻璃画刷。
- 值属于会话，规则和立体边一样：`MaterialSession` 的 `attach()` / `detach()` 之间保留，C ABI 换材质时保留，`dkm_set_glass_tone_v1(hwnd, NULL)` 关掉。
