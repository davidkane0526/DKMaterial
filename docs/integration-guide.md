# DKMaterial 多语言与宿主接入指南

本文档面向希望接入 `DKMaterial` 的各类 Windows 桌面项目（C++ Win32/D2D、Python/PySide6/DNest、C11、C#）。

---

## 1. C++20 / CMake 项目接入

### 1.1 通过 `FetchContent` 引入

```cmake
include(FetchContent)
FetchContent_Declare(
  DKMaterial
  GIT_REPOSITORY https://github.com/davidkane0526/DKMaterial.git
  GIT_TAG        v1.0.0
)
FetchContent_MakeAvailable(DKMaterial)

target_link_libraries(MyApp PRIVATE DK::Material)
```

> 嵌入子目录或使用 `FetchContent` 时，默认仅启用静态库 `DK::Material`，不会构建测试与示例目标，也不会冲突修改父工程的运行时库设置。

### 1.2 通过 `find_package` 引入（系统预安装模式）

```powershell
cmake -S . -B build -A x64 -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded
cmake --build build --config Release --parallel 4
cmake --install build --config Release --prefix C:/SDK/DKMaterial
```

宿主工程中：

```cmake
list(APPEND CMAKE_PREFIX_PATH "C:/SDK/DKMaterial")
find_package(DKMaterial CONFIG REQUIRED)
target_link_libraries(MyApp PRIVATE DK::Material)
```

### 1.3 窗口生命周期接入要点

1. 宿主窗口在创建时应允许透明区域合成（使用伴生毛玻璃/光学模式时加 `WS_EX_LAYERED` + `SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA)`；若采用 D2D 交换链透明绘制则由 `Composition` 交换链负责）。
2. 在窗口消息循环中的 `WM_SIZE` / `WM_DPICHANGED` 调用 `session.resize(widthPx, heightPx, dpi); session.sync();`。
3. 窗口销毁前 (`WM_DESTROY` / `~Window`) 调用 `session.detach();`，释放伴生窗口与子类化钩子。

---

## 2. Python / PySide6 / PyQt6 宿主接入（含 DNest 迁移参考）

### 2.1 分发方式
- 随项目打包单文件 `DKMaterial.dll`（约 1 MB 级，无任何三方运行时 DLL 依赖）。
- 拷贝 `bindings/python/dkmaterial` 目录到工程或安装 `dkmaterial` 包；运行时自动按以下顺序查找 DLL：`DKMATERIAL_DLL` 环境变量 → `dkmaterial/DKMaterial.dll` → `build/Release/DKMaterial.dll` → 系统 `PATH`。

### 2.2 PySide6 窗口与单层融合设置

Qt `QWidget`（启用 `WA_TranslucentBackground`）属于**单层透明宿主**，接入时建议将 `blend_policy` 设为 `BlendPolicy.SINGLE_LAYER_HOST`，以保持正确的 `tint` + `overlay` 叠加透明度及可选气泡尖角/阴影：

```python
from dkmaterial import BlendPolicy, GlassFlags, GlassParamsV1, MaterialKind, SurfaceRole, attach_qt_widget

params = GlassParamsV1(
    rgb=0x1F232A,
    blur=28.0,
    tint=15.0,
    overlay=35.0,
    saturation=110.0,
    brightness=100.0,
    corner_radius_dip=10.0,
    shadow_strength=28.0,
    flags=GlassFlags.DARK | GlassFlags.PERSISTENT,
    blend_policy=BlendPolicy.SINGLE_LAYER_HOST,
)
host = attach_qt_widget(widget, role=SurfaceRole.MAIN_PANEL, kind=MaterialKind.PERSISTENT_ACRYLIC, params=params)
```

对于气泡提示窗 (`SurfaceRole.TOOLTIP`) 可随时调用 `host.set_bubble_beak(8.0, -1)`（顶部尖角）或 `(8.0, 1)`（底部尖角），以及淡入淡出时的 `host.set_opacity(alpha)`。

### 2.3 DNest 现有 `dnest_glass.dll` 迁移对策
- DNest 原有玻璃接口与 `DKMaterial` 在单层混合公式、外环挖空阴影 (`shadowStrength`)、对称气泡尖角 (`set_bubble_beak`) 与控件挖空 (`dkm_paint_control_v1`) 上一一对应。
- 既可以直接迁移至 Python 侧 `dkmaterial.MaterialSession`，也可以保留薄 DLL 垫片静态链接 `DKMaterial.lib` 并沿用 `dnest_glass` 导出签名，实现最小回归风险。

---

## 3. C# / .NET P/Invoke 接入示例

将 `DKMaterial.dll` 复制到 `bin/x64/` 并按结构体精确声明（`GlassParamsV1` 共 52 字节、`MaterialResult` 共 20 字节）：

```csharp
using System;
using System.Runtime.InteropServices;

internal static class DKMaterialNative
{
    [StructLayout(LayoutKind.Sequential)]
    public struct GlassParamsV1
    {
        public uint structSize;
        public uint abiVersion;
        public uint rgb;
        public float blur;
        public float tint;
        public float overlay;
        public float saturation;
        public float brightness;
        public float systemLuminosity;
        public float cornerRadiusDip;
        public float shadowStrength;
        public uint flags;
        public uint blendPolicy;
    }

    [DllImport("DKMaterial.dll", CallingConvention = CallingConvention.StdCall)]
    public static extern uint dkm_abi_version();

    [DllImport("DKMaterial.dll", CallingConvention = CallingConvention.StdCall)]
    public static extern int dkm_attach_v1(UIntPtr hwnd, uint role, uint kind, ref GlassParamsV1 p);

    [DllImport("DKMaterial.dll", CallingConvention = CallingConvention.StdCall)]
    public static extern void dkm_detach(UIntPtr hwnd);
}
```
