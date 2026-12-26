# DKMaterial 架构设计

## 1. 设计目标与边界
`DKMaterial` 是面向 Win32 / DirectComposition / DWM / Qt 宿主的可复用 **C++20 静态库与 C ABI 动态库**，完全不依赖 Windows App SDK（`Microsoft.WindowsAppRuntime.dll`）、MFC 或 Qt 运行时。

- **独立与嵌入式双模式**：
  - 顶层独立编译可产出静态库 `DKMaterial.lib`、单文件动态库 `DKMaterial.dll`、示例程序与完整 CMake 安装包（支持 `find_package(DKMaterial CONFIG REQUIRED)`）。
  - 通过 `add_subdirectory()` 或 CMake `FetchContent` 嵌入其他项目时，默认仅构建轻量的 `DK::Material` 静态目标。
- **单窗单实例不变量**：`adapters/Win32Host.cpp` 维护 HWND 与 `MaterialSession::Impl` 唯一注册映射，阻止同一 HWND 同时附加多个竞争 `Compositor` / `DWM` 后端。
- **前景分离架构**：`DKMaterial` 仅负责**背景材质管线、几何裁剪、外环阴影、气泡尖角、子控件挖空与状态同步**；宿主侧的 D2D/Skia/Qt 前景、HDR `DXGI_FORMAT_R16G16B16A16_FLOAT` 交换链、原生字体排版与业务逻辑由各自宿主独立拥有。

## 2. 核心模块职责

| 文件 | 职责说明 |
|---|---|
| `include/DKMaterial/MaterialParameters.h` | `GlassParamsV1`、`MaterialKind(0..8)`、`Backend(0..6)`、`SurfaceRole`、`BlendPolicy`、`ControlShapeV1` 与色彩合成数学函数 |
| `include/DKMaterial/MaterialCapabilities.h` | `CapabilitiesSnapshot`、`queryCapabilities()`、`isMaterialAllowed()`、`supportsDwmSystemBackdrop()` |
| `include/DKMaterial/MaterialEngine.h` | C++ `MaterialSession` 生命周期类、`EngineOptions`、`DesktopAcrylicStrategy` 及弹窗对比度辅助函数 |
| `include/DKMaterial/MaterialABI.h` | C11 与 C++20 双兼容的稳定 C ABI 声明（`dkm_*`）及跨语言固定大小结构体 |
| `src/Diagnostics.cpp` | 线程安全 `HRESULT` 记录（`setLastError` / `getLastError`）与线程 `DispatcherQueue` 初始化 |
| `src/MaterialPolicy.cpp` | `RtlGetVersion` OS 探测、透明与高对比度检测、`calibrateDesktopAcrylicParams()` |
| `src/EffectInterop.cpp` | 通用 D2D 内置效果包装（`IGraphicsEffect` / `IGraphicsEffectD2D1Interop`），当前用于 GaussianBlur + Saturation |
| `src/GeometryClip.cpp` | `IGeometrySource2D` 圆角矩形、对称气泡尖角（`makeBubbleGeometrySource`）及外环挖空几何生成 |
| `src/ShadowEffect.cpp` | 外环裁剪 `DropShadow`（仅在有阴影时显示，参数来自 `shadowStrength` 或 `ElevationV1`，排除面板主体以防阴影透入毛玻璃） |
| `src/BackdropHost.cpp` | 伴生 click-through 宿主窗口（`WS_EX_TRANSPARENT \| WS_EX_TOOLWINDOW \| WS_EX_NOACTIVATE`）、`SetWindowSubclass` 跟随、宿主 DWM 动画关闭与截屏属性同步 |
| `src/CompanionDriver.cpp` | 伴生玻璃后端的共同基类 `CompanionDriverBase`：伴生窗口、`DesktopWindowTarget`、根视觉、外环阴影、同步/布局/清理流程；派生类只搭自己的视觉树 |
| `src/CompositionGlass.cpp` | 通用 `CompositionBackdropBrush` 模糊 + 饱和度 + 明度 + Tint + 子控件形状遮罩引擎 |
| `src/OpticalGlass.cpp` | Mode 6 光学玻璃场景（`OpticalGlassDriver`：单层模糊 + 高光/反光/菲涅尔边缘） |
| `src/SystemBackdrop.cpp` | Mode 1/2/3B/4 原生 `DWM_SYSTEMBACKDROP_TYPE` 与 `LegacyAccent` 降级驱动 |
| `src/MaterialEngine.cpp` | `MaterialSession` 策略路由、Fallback 状态机与生命周期清理 |
| `adapters/Win32Host.cpp` | 单 HWND 唯一注册表与互斥防重入保护 |
| `adapters/CAbiBridge.cpp` | `MaterialABI.h` 导出实现、跨语言二进制布局 `static_assert` 与异常安全边界；全局锁只保护会话表，调用引擎时已放锁，可在宿主窗口消息里重入 |

## 3. BlendPolicy 与宿主混合模式

- **`BlendPolicy::MultiLayerHost`**（适合 D2D / 自绘透明前景的宿主，兼容别名 `DasteMultiLayer`）：`SurfaceRole::MainPanel` 下背景玻璃不重复叠加前景 `overlay`，由宿主前景层自行绘制底色蒙版，避免双重叠加导致灰蒙；弹窗角色下自动维持对比度下限（暗色 ≥ 30%、亮色 ≥ 76%）。
- **`BlendPolicy::SingleLayerHost`**（适合 Qt / PySide6 / 单层透明宿主）：由伴生玻璃层按公式 `effective = 100 - (100 - tint) * (100 - overlay) / 100` 一次性合成底色。

## 4. 宿主同步与生命周期不变量
1. **DComp 层级 (`CreateTargetForHwnd`)**：`DwmSystem` / `LegacyAccent` 直接作用于主窗口并处理系统边距扩展；`CompositionGlass` / `OpticalGlass` 采用伴生宿主窗口置后（紧随 Owner HWND Z-order），主窗以逐像素透明方式叠加其上（DComp 交换链或 `UpdateLayeredWindow`，见接入指南 1.3）。
2. **线程与 COM 安全**：伴生后端绑定在窗口所属线程（跨线程调用返回 `RPC_E_WRONG_THREAD`）；按需复用或创建当前线程 `DispatcherQueueController`，不销毁宿主既有的消息循环或队列；`detach()` / 析构时精确摘除子类化回调、清零 `SetRoot(nullptr)`、恢复窗口样式与 DWM 属性。
3. **跨屏幕与 DPI 同步**：响应 `WM_WINDOWPOSCHANGED`（`WM_SIZE` 由它派生，不再重复处理）与显式 `resize()`，基于物理像素尺寸重算圆角矩形、气泡路径与外环阴影裁剪掩码。
