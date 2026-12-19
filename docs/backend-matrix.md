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
