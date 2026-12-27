# DKMaterial

[![Windows CI](https://github.com/davidkane0526/DKMaterial/actions/workflows/ci.yml/badge.svg)](https://github.com/davidkane0526/DKMaterial/actions/workflows/ci.yml)

**DKMaterial** 是一个零 Windows App SDK 依赖的原生 Windows 背景材质引擎，萃取自 Daste / DNest 的桌面毛玻璃与系统材质实践，提供 **C++20 静态库 (`DK::Material`)**、**单文件零外部运行时 C ABI 动态库 (`DKMaterial.dll`)** 以及 **Python / PySide6 / PyQt6 (`dkmaterial`)** 绑定，便于各类桌面软件直接接入一致的窗口质感。

## 核心特性

- **零第三方运行时体积开销**：完全去除 `Microsoft.WindowsAppRuntime.dll` 与 WinUI/WinAppSDK 依赖，仅使用 Windows 原生 DirectComposition、`Windows.UI.Composition`、DWM (`DWMWA_SYSTEMBACKDROP_TYPE`) 与 Direct2D 几何互操作。`DKMaterial.dll` 采用静态 CRT (`/MT`) 编译，单文件即可随软件分发。
- **前景分离架构**：`DKMaterial` 只负责背景材质合成、圆角/气泡尖角几何裁剪、外环裁剪阴影 (`ShadowEffect`)、子控件形状挖空与 owner 窗口跟随；宿主侧可自由使用 Direct2D (含 HDR `scRGB FP16`)、Skia、Win32 GDI 或 Qt/PySide6 绘制清晰前景。
- **全模式统一调度与可观测降级**：
  - `0` **Solid**：纯色无特效
  - `1` **Mica** / `2` **Mica Alt**：Windows 11 Build ≥ 22621 自动走官方 `DWMSBT_MAINWINDOW` / `DWMSBT_TABBEDWINDOW`，旧系统显式标注 `OsUnsupported` 并安全降级
  - `3` **Desktop Acrylic**：默认采用视觉校准后的 `CompositionGlass`（支持即时模糊/色相/明度/圆角参数控制，失焦时保持模糊），也支持切换 `DwmTransient` 系统瞬态亚克力
  - `4` **Aero**：兼容传统 `SetWindowCompositionAttribute` 模糊
  - `5` **Gaussian Blur**：策略保留关闭位（返回不支持）
  - `6` **Liquid Glass**：单层清透模糊 + 顶部高光、底部反光与菲涅尔边缘的光学玻璃
- **浮起（外描边和阴影，1.4）**：模式 3、8 的菜单、对话框和提示默认像 Windows 11 菜单一样浮在桌面上，用 `setElevation()` 调描边和阴影
- **玻璃厚度（立体边，1.2）**：模式 3、6、8 可以用 `setGlassEdge()` 在轮廓内侧叠 1–8 层高光描边，调厚度、层数、光的方向和强度；模式 6 默认保持 1.1 的两层边缘
- **亮度曲线（1.2）**：模式 3、8 可以用 `setGlassTone()` 给浅色玻璃定黑位（地板）、给深色玻璃定白位（天花板），白色亚克力在黑底、黑色亚克力在白底上都不再发灰，颜色用饱和度补回；默认关闭
  - `7` **Alpha Transparency**：透明表面模式（由宿主直接透明合成）
  - `8` **Persistent Acrylic**：支持持续模糊、饱和度、亮度、Tint/Overlay 合成、外环阴影及气泡尖角的通用实时亚克力
- **单窗单实例保障与稳定 C ABI**：内部通过 HWND 注册表防止同一窗口重复挂载多套互争的 Compositor/DWM 后端；同时支持纯 C11、C++20、Python `ctypes`、PySide6/PyQt6 与 C# P/Invoke。

## 快速接入方式

### 方式一：C++20 项目通过 CMake `FetchContent` / `add_subdirectory` 接入

```cmake
include(FetchContent)
FetchContent_Declare(
  DKMaterial
  GIT_REPOSITORY https://github.com/davidkane0526/DKMaterial.git
  GIT_TAG        v1.4.1
)
FetchContent_MakeAvailable(DKMaterial)

target_link_libraries(YourApp PRIVATE DK::Material)
```

C++ 调用示例：

```cpp
#include <DKMaterial/MaterialEngine.h>

dk::material::MaterialSession material;
dk::material::GlassParamsV1 params{};
params.rgb = 0x20242Cu;
params.blur = 26.f;
params.tint = 14.f;
params.overlay = 28.f;
params.cornerRadiusDip = 10.f;
params.flags = dk::material::kGlassFlagDark;
params.blendPolicy = dk::material::BlendPolicy::MultiLayerHost;

material.attach(reinterpret_cast<std::uintptr_t>(hwnd),
                dk::material::SurfaceRole::MainPanel,
                dk::material::MaterialKind::DesktopAcrylic,
                params);
material.setVisible(true);
material.sync();
```

### 方式二：Python / PySide6 / PyQt6 软件接入（如 DNest 等）

将编译产出的 `DKMaterial.dll` 放到应用同级目录（或通过 `DKMATERIAL_DLL` 指定路径），把 `bindings/python/dkmaterial` 作为本地包引入（或 `pip install -e bindings/python`）：

```python
from PySide6.QtWidgets import QWidget
from dkmaterial import BlendPolicy, GlassFlags, GlassParamsV1, MaterialKind, SurfaceRole, attach_qt_widget

panel = QWidget()
params = GlassParamsV1(
    rgb=0x20242C,
    blur=28.0,
    tint=16.0,
    overlay=32.0,
    corner_radius_dip=10.0,
    shadow_strength=25.0,
    flags=GlassFlags.DARK | GlassFlags.PERSISTENT,
    blend_policy=BlendPolicy.SINGLE_LAYER_HOST,
)
host = attach_qt_widget(
    panel,
    role=SurfaceRole.MAIN_PANEL,
    kind=MaterialKind.PERSISTENT_ACRYLIC,
    params=params,
)
panel.show()
```

### 方式三：纯 C11 / C# / 其他语言调用 `DKMaterial.dll`

包含 [include/DKMaterial/MaterialABI.h](include/DKMaterial/MaterialABI.h) 并链接 `DKMaterial.dll` 导出函数：

- `dkm_abi_version` / `dkm_query_capabilities_v1`
- `dkm_attach_v1` / `dkm_update_v1` / `dkm_detach`
- `dkm_set_visible` / `dkm_set_opacity` / `dkm_set_bubble_beak`
- `dkm_resize` / `dkm_sync` / `dkm_paint_control_v1` / `dkm_remove_control`
- `dkm_query_result_v1` / `dkm_query_host_hwnd`（1.1+）/ `dkm_last_error`
- `dkm_query_param_spec_v1` / `dkm_query_session_param_spec_v1`（1.1+）：每种材质可调哪些参数，见[后端矩阵](docs/backend-matrix.md)

详细多语言接入手册见 [docs/integration-guide.md](docs/integration-guide.md)。宿主窗口怎样做成逐像素透明（伴生模式必需）见其中 1.3 节。版本变化见 [CHANGELOG.md](CHANGELOG.md)。

## 本地构建与测试

依赖环境：Windows 10/11 SDK（≥ 10.0.22621）、Visual Studio 2022/2026（MSVC C++20）、CMake ≥ 3.20，Python 3.9+（可选，用于运行 Python 绑定测试与 PE 检查）。

```powershell
cmake -S . -B build -A x64 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure --no-tests=error
python scripts/verify_pe_imports.py build/Release/DKMaterial.dll
```

运行 Win32 交互演示程序（`build/Release/dk_material_win32_demo.exe`）：
- 按 `0`–`8` 实时切换材质模式
- 按 `D` 切换深浅外观
- 按 `G` 打开或关闭 1.3 预览的新材质（Style 厚度 + 颜色，模式 3、8）；按 `C` 在整块玻璃上叠演示程序的卡片色（Style Fill 满档）；按 `T` 把 Glass Thickness 在 0 和 12 dip 之间切换（倒角边：边缘高光 + 边缘折射）
- 按 `[` / `]` 调整模糊半径

## 目录结构

- `include/DKMaterial/`：对外公共头文件（含兼容转发头支持直接 `#include "MaterialEngine.h"`）
- `src/`：DirectComposition / DWM / OpticalGlass / Win2D Custom Effect / 几何裁剪 / 伴生宿主核心实现
- `adapters/`：单窗互斥注册表、`CAbiBridge.cpp` 与模块导出定义 `DKMaterial.def`
- `bindings/python/`：零三方依赖的 `ctypes` 封装及 PySide6/PyQt6 宿主集成助手
- `examples/`：Win32 + Direct2D 交互 Demo 与纯 C11 ABI 验证程序
- `tests/` & `scripts/`：C++ 引擎与稳定性压测、PE 导入零外部依赖检查脚本
- `docs/`：[架构设计](docs/architecture.md) · [后端矩阵](docs/backend-matrix.md) · [兼容性说明](docs/compatibility.md) · [软件接入手册](docs/integration-guide.md)

## 许可协议

本项目采用 [MIT License](LICENSE) 开源。
