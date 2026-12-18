# DKMaterial 兼容性与依赖边界

## 1. Windows 版本与无障碍能力探测 (`CapabilitiesSnapshot`)

`queryCapabilities()` 在运行时通过 `RtlGetVersion`、DWM 状态与系统个性化/无障碍标志实时返回环境能力：

| 环境条件 | `backdropAllowed` | `systemBackdropSupported` | Mode 1/2 (`Mica`/`MicaAlt`) | Mode 3/8 (`DesktopAcrylic`/`PersistentAcrylic`) | Mode 4 (`Aero`) |
|---|---|---|---|---|---|
| **Windows 11 Build ≥ 22621**（透明开启、非高对比度） | `true` | `true` | 原生 `DwmSystem` (`DWMSBT_*`) | `CompositionGlass` | `LegacyAccent` |
| **Windows 11 Build 22000** | `true` | `false` | 显式 `OsUnsupported` → `LegacyAccent` | `CompositionGlass` | `LegacyAccent` |
| **Windows 10 (≥ 1809)** | `true` | `false` | 显式 `OsUnsupported` → `LegacyAccent` | `CompositionGlass`（若支持 DComp）/ 降级 | `LegacyAccent` |
| **高对比度开启 / `EnableTransparency=0` / DWM 禁用** | `false` | `false` | `PolicyDisallowed` → 宿主 `Solid` | `PolicyDisallowed` → 宿主 `Solid` | `PolicyDisallowed` → 宿主 `Solid` |

## 2. 二进制零外部依赖边界

`scripts/verify_pe_imports.py` 强制校验产出的 `DKMaterial.dll` 仅静态/系统导入 Windows 操作系统标准库，禁止以下依赖进入导入表：
- `Microsoft.WindowsAppRuntime*` / `Microsoft.WindowsAppSDK*` / `Microsoft.UI.Composition*`
- `Qt5*` / `Qt6*` / `PySide*` / `MFC*`
- `VCRUNTIME*` / `MSVCP*` / `ucrtbase.dll` 以外的动态 C++ 运行时（DLL 使用 `/MT` 静态编译 CRT）

## 3. 需实体硬件环境手工验收的边界（`NOT RUN`）

以下场景依赖物理显示硬件或未安装任何运行时的全新离线虚拟机，自动化测试中无法覆盖，集成到宿主软件发行前建议实机核验：
1. **物理 HDR 物理显示器下透明前景切换 (`NOT RUN`)**：在连接物理 HDR 显示器开启 HDR 的环境验证前景 `scRGB FP16` 与背景伴生玻璃层的合成色温。
2. **多屏异构 DPI（例如 100% + 150% 负坐标副屏）跨屏拖放 (`NOT RUN`)**：在双屏高分环境下验证 `WM_DPICHANGED` 与伴生窗口外扩阴影位置对齐。
3. **无网络且未预装任何 Visual C++ Redistributable / Windows App SDK 的全新 Windows 10 虚拟机验证 (`NOT RUN`)**。
