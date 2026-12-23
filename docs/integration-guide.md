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
  GIT_TAG        v1.3.1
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

模式 3（校准亚克力）、6（液态玻璃）、8（持续亚克力）把材质画在宿主窗口**背后**紧贴的伴生窗口里，所以宿主自己必须是**逐像素透明**的，玻璃才能透出来。按宿主的绘制方式选一种：

| 宿主前景怎么画 | 推荐做法 |
|---|---|
| Direct2D / D3D / Skia（GPU） | 窗口加 `WS_EX_NOREDIRECTIONBITMAP`，用 `CreateSwapChainForComposition`（`DXGI_ALPHA_MODE_PREMULTIPLIED`）+ `IDCompositionDevice::CreateTargetForHwnd` 呈现前景。这是 `examples/win32_demo` 的做法。 |
| GDI / 位图自绘 | 窗口加 `WS_EX_LAYERED`，每帧把**预乘 Alpha** 的 32 位 DIB 用 `UpdateLayeredWindow(..., ULW_ALPHA)` 提交。 |
| Qt / PySide6 | `WA_TranslucentBackground`，见第 2 节。 |

> 注意：`WS_EX_LAYERED` + `SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA)` 只能做整窗统一透明度，GDI 位图里的逐像素 Alpha 会被忽略，结果是整块不透明地盖住玻璃。1.0 版文档曾推荐这种写法，已更正。

其余要点：

1. 伴生玻璃默认铺满**整个窗口矩形**（含标题栏），适合无边框自绘窗口。带系统标题栏的标准窗口可以在 `flags` 里加 `kGlassFlagClientAreaOnly`：玻璃只铺客户区，系统边框保持原样，宿主只需让客户区透明。
2. 伴生模式必须在**创建窗口的线程**上 `attach` 并调用后续接口；其他线程的调用会被忽略并返回 `RPC_E_WRONG_THREAD`（`dkm_query_result_v1` / `dkm_query_host_hwnd` 不受限）。`detach` 也请在该线程调用。
3. 引擎会自己跟随宿主的移动、缩放、显示/隐藏和 DPI 变化；`WM_SIZE` / `WM_DPICHANGED` 里调 `session.sync()` 即可。`resize()` 的宽高和 DPI 参数只为兼容保留，引擎总是按窗口实际尺寸和 `GetDpiForWindow` 计算。可以安全地在这些消息里调用 `dkm_*`。
4. 窗口在 `attach` 时如果已经可见，玻璃会立刻出现；隐藏的窗口在 `ShowWindow` 时自动出现，或用 `kGlassFlagInitiallyVisible` / `setVisible(true)` 提前显示。
5. 挂上伴生玻璃时，DKMaterial 会关闭宿主窗口的 DWM 打开/最小化动画（否则动画只缩放宿主，背后的玻璃已是全尺寸，看起来像两层），`detach` 时恢复。宿主用 `SetWindowDisplayAffinity`（例如 `WDA_EXCLUDEFROMCAPTURE`）时，伴生窗口会自动同步；也可用 `dkm_query_host_hwnd` / `MaterialSession::hostHwnd()` 拿到伴生窗口自行处理。
6. 每种材质能调哪些参数是固定的，见 [后端矩阵](backend-matrix.md) 末尾的表；用 `materialParamSpec()` / `dkm_query_param_spec_v1` 查询，设置界面只显示查到的控件即可。
7. `cornerRadiusDip = 0` 表示直角（1.1 起，与 DWM 后端一致；1.0 里 0 会被替换成 8–16dip 的默认圆角）。
8. 玻璃厚度（立体边，1.2）：`session.setGlassEdge(GlassEdgeV1{...})` / `dkm_set_glass_edge_v1`，参数见 [后端矩阵](backend-matrix.md#玻璃厚度立体边12)。立体边画在伴生玻璃里，宿主不用自己再画边缘高光；宿主前景在边缘处不透明时会盖住它。
9. 避免“先没有材质、后有材质”（1.3.1，C++）：合成器在 `attach()` 之后才异步编译效果，编译完之前玻璃不画任何内容。要让窗口一出现就带材质，先用 `DWMWA_CLOAK` 隐去宿主和 `hostHwnd()`，照常显示并画好第一帧，继续处理消息直到 `session.ready()` 为真（设一个上限），再同时取消隐去。
10. 亮度曲线（1.2）：`session.setGlassTone(GlassToneV1{.floor = 0.6f, .ceiling = 0.45f, .exponent = 0.75f})` / `dkm_set_glass_tone_v1`。浅色主题读 `floor`（白色亚克力在黑底上不发灰），深色主题读 `ceiling`（黑色亚克力在白底上不发灰）。只在模式 3、8 起作用；示例是模式 8 的值，模式 3 的推荐值不同，详见 [后端矩阵](backend-matrix.md#亮度曲线地板--天花板12)。
11. 玻璃厚度、亮度曲线和新样式（`setGlassEdge()` / `setGlassTone()` / `setGlassStyle()`）最好在 `attach()` 之前设好（1.3.2）：值会保留到挂载时直接使用。挂载之后再设，会先建一遍默认外观再换掉。
12. 窗口销毁前 (`WM_DESTROY` / `~Window`) 调用 `session.detach();`，释放伴生窗口与子类化钩子。

---

## 2. Python / PySide6 / PyQt6 宿主接入（含 DNest 迁移参考）

### 2.1 分发方式
- 随项目打包单文件 `DKMaterial.dll`（约 1 MB 级，无任何三方运行时 DLL 依赖）。
- 拷贝 `bindings/python/dkmaterial` 目录到工程或安装 `dkmaterial` 包；运行时自动按以下顺序查找 DLL：`DKMATERIAL_DLL` 环境变量 → `dkmaterial/DKMaterial.dll` → `build/Release/DKMaterial.dll` → 按名称加载 `DKMaterial.dll`。注意 Python 3.8+ 按名称加载时只搜索应用目录、系统目录和 `os.add_dll_directory()` 添加的目录，**不再搜索 `PATH`**。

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

    // 1.1.0+
    [DllImport("DKMaterial.dll", CallingConvention = CallingConvention.StdCall)]
    public static extern int dkm_query_host_hwnd(UIntPtr hwnd, out UIntPtr hostHwnd);
}
```
