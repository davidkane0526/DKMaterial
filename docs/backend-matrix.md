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

模式 3 选 `DesktopAcrylicStrategy::DwmTransient` 时走系统亚克力，只剩深色和圆角三档。不支持的气泡尖角通过 C ABI 调用时返回 `E_NOTIMPL`。
