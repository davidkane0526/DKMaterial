# Changelog

## 1.4.1 (2026-12-27)

### Changed
- The dark `menuElevation()` preset casts a softer shadow: 26 % to 18 %, 16 to 22 dip blur. The measured Windows shadow looks hard around large popups over a white page. The outline and the light preset do not change.

## 1.4.0 (2026-12-26)

The C ABI stays at version 1; two exports are added.

### Added
- Elevation: `ElevationV1 {outlineDip, outlineOpacity, shadowOpacity, shadowBlurDip, shadowOffsetDip, flags}` makes a surface stand off the desktop the way Windows 11 menus do, with a translucent black outline and a shadow that falls downwards. The outline lies over the unblurred desktop just outside the glass, which is inset by it, or on the rim of the glass with `kElevationOutlineOnGlass`; the outer size stays the window's. Modes 3, 6 and 8 draw it; HostBackdrop draws the outline only. `menuElevation(dark)` is the menu preset, measured on real menus. Dark: 1 dip at 20 % outside the glass, shadow 26 %, 16 dip blur, 8 dip offset. Light: 1 dip at 8 % on the glass, so the rim stays clean on white, shadow 10 %, 13 dip blur, 10 dip offset.
  - C++: `MaterialSession::setElevation()`, `resetElevation()`, `elevation()`, `hasCustomElevation()`; `menuElevation()`, `defaultElevation()`, `kParamElevation`.
  - C ABI: `dkm_set_elevation_v1` (NULL = back to the default), `dkm_query_elevation_v1`; `DKM_PARAM_ELEVATION`.
  - Python: `ElevationV1`, `ElevationV1.menu(dark)`, `MaterialSession.set_elevation()` / `elevation()`.
  - Demo: a right click opens an empty popup with the default elevation; `--popup-sample x y width height dark|light` shows only that popup, to compare it with a real menu.

### Changed
- Popup roles (`Menu`, `Dialog`, `Tooltip`) in modes 3 and 8 use `menuElevation()` by default, so they get an outline and a shadow where they had none. `shadowStrength` above 0 still draws its own shadow instead of the default one. `setElevation(ElevationV1{})` gives the 1.3 look back.
- Much faster builds with MSVC: the source files of a target now compile in parallel (`/MP`). The library itself does not change.

## 1.3.4 (2026-12-24)

The C ABI and the C++ API stay as in 1.3.3.

### Changed
- Much less memory for the same look: the Direct3D device behind the noise tile and the glass edge images is now a WARP (software) device, so the GPU driver is no longer loaded just to upload small images computed on the CPU. A minimal window in mode 8 on an Intel UHD laptop went from about 60 MB of commit to 10 MB, with identical pixels. The system compositor still does the blur and blending on the GPU. If WARP is unavailable, the minimum-power hardware adapter and then the default adapter are used, as before.

## 1.3.3 (2026-12-23)

The C ABI and the C++ API stay as in 1.3.2.

### Changed
- Finer acrylic grain in modes 3 and 8: the noise tile is now evenly spread (blue) noise instead of plain random pixels, which clumped into coarse spots, and it is drawn at 1 % instead of 2 %. It still hides the banding of a blurred gradient. The tile is 128x128 and takes about 5 ms to generate, once per thread.

## 1.3.2 (2026-12-23)

The C ABI and the C++ API stay as in 1.3.1.

### Changed
- Less work and memory for the same look:
  - The noise tile and the glass edge images share one Direct3D device per thread instead of one each.
  - A glass edge, tone or style that is set before `attach()` is used from the start. The session used to build the default look first and replace it.
  - The four sides of a refracting glass edge share one effect graph instead of compiling the same graph four times.
- Docs: one set of Chinese and English names for the materials and their parameters, for the settings pages of host apps (`docs/backend-matrix.md`).

### Fixed
- A `MaterialSession` that is destroyed without `detach()` no longer keeps its window registered, which made every later `attach()` to that window fail with `ERROR_ALREADY_EXISTS`.
- Glass edge on rounded corners: the four refracting side layers were only as deep as the band, so a corner whose radius is larger than the band had an unpainted gap at 45 degrees, and where two sides met they did not add up to full cover. The desktop showed through as bright, jagged pixels inside the corner. The outermost pixel is now drawn by one layer only, so the outline keeps the clip's anti-aliasing.

## 1.3.1 (2026-12-23)

The C ABI stays as in 1.3.0; the C++ API gains one call.

### Added
- `MaterialSession::ready()`: false while the compositor is still compiling the glass effects. Until then the glass draws nothing, so a window shown right after `attach()` appears without its material for some frames. Hosts can keep the window cloaked until it turns true.

### Fixed
- Glass style: moving `thickness`, `accent` or `fill` no longer rebuilds the effect graph. Every step used to make the compositor compile the whole graph again (five graphs with a glass edge), so a live slider dropped frames and anything drawn with `paintControl()` lagged behind the pointer. The values are now set on the live brushes; only the theme and `kGlassStyleFlagLinear` build a new graph. If the compositor refuses the animatable graph, the 1.3.0 behaviour remains as the fallback.

### Changed
- Glass style: `accent` is a light tint. At 1.0 it now covers 18 % of the hue (was 60 %), less for warm colours on dark glass.
- Glass style: dark glass has a slightly blue base, half the hue of the card surface (#242D39), instead of a plain grey. Next to blue-grey cards the grey read brown over a white window, more so with a warm accent, which can now take back at most 60 % of that blue. Lightness and light glass are unchanged.
- Glass style: the backdrop keeps the same share of its colour at every `accent` (45 % on dark glass, 55 % on light), so the glass is calmer without an accent and the accent slider does not change the backdrop's colour.

## 1.3.0 (2026-12-22)

The C ABI stays at version 1; no exports change.

### Added
- Glass style (preview, C++ only): `GlassStyleV1 {thickness, accentRgb, accent, flags, fill}` replaces the 1.2 look parameters of modes 3 and 8 with two knobs. Like iOS materials, it takes the colour from the blurred, saturated backdrop and the lightness from a second sample pushed through a soft band curve, joined by a luminosity blend, so glass over a dark or a bright window no longer reads grey and keeps 1.3 to 2.3 times the colour of 1.2. `thickness` (0 to 1, from thin to thick) sets the blur, saturation and band; `accent` tints it with `accentRgb` and calms the backdrop's colour as it grows; `fill` lays a card colour (#131720 dark, #F6F8FC light) over the whole glass. `kGlassStyleFlagLinear` forces the linear band (the WinUI acrylic recipe), which is also the fallback when the compositor refuses two backdrop samples.
  - C++: `MaterialSession::setGlassStyle()`, `clearGlassStyle()`, `hasGlassStyle()`, `glassStyle()`, `glassStylePath()` (0 not drawn, 1 soft curve, 2 linear); `normalizeGlassStyle()`, `kParamGlassStyle`.
  - Demo: Style On / Off button (`G`), Style Thickness, Style Accent and Style Fill sliders, `C` for the card fill, `T` to switch the glass thickness between 0 and 12 dip.

### Changed
- Glass edge: an edge other than the backend's default is now a per-pixel glass rim instead of stacked strokes. The rim is brightest at the outline on the side facing the light, with a weaker reflection on the far side, a soft glow inside the lit side and a faint dark line on the far outline. With a glass style on, the band also refracts: each side shows the backdrop stretched outwards from the band's inner end, with less blur, so the outline reads as the rounded edge of a thick pane. `layers` no longer applies to it; mode 6's default rim keeps its 1.1 strokes. Bubble shapes keep the strokes.

## 1.2.0 (2026-12-21)

The C ABI stays at version 1; all 1.1 exports keep their signatures and five are added.

### Added
- Glass edge ("thickness"): `GlassEdgeV1` puts 1–8 stacked highlight strokes along the inside of the glass contour, with thickness (0–16 dip), layer count, light direction (0–360°, 315 = top left) and intensity (0–200 %). Modes 3, 6 and 8 draw it (CompositionGlass, OpticalGlass, HostBackdrop) inside the glass visual tree, under the host's content; it is not drawn on bubble shapes.
  - C++: `MaterialSession::setGlassEdge()`, `resetGlassEdge()`, `glassEdge()`, `hasCustomGlassEdge()`, `glassEdgeSpec()`; free functions `defaultGlassEdge(kind)`, `glassEdgeSpec(kind)`, `backendGlassEdgeSpec(kind, backend)`.
  - C ABI: `dkm_set_glass_edge_v1` (NULL = back to the default), `dkm_query_glass_edge_v1`, `dkm_query_glass_edge_spec_v1`; `DKM_PARAM_GLASS_EDGE` in the parameter specs.
  - Python: `GlassEdgeV1`, `GlassEdgeSpecV1`, `glass_edge_spec()`, `MaterialSession.set_glass_edge()` / `glass_edge()`.
  - The edge belongs to the session: it survives `attach()` / `detach()` on a `MaterialSession`, and a C ABI re-attach with another kind or role on the same window.
  - Changing only the light angle moves the gradient end points, so hosts can animate it.
  - Demo: Glass Thickness, Edge Layers, Light Angle and Edge Intensity sliders.
- Glass tone: `GlassToneV1 {floor, ceiling, exponent}` (20 bytes) puts one brightness curve on R, G and B alike (D2D GammaTransfer) and gives the lost contrast back as saturation (ColorMatrix, at most 4x), so the hue stays. Light theme: `out = floor + (1 - floor) * in ^ exponent` keeps a white acrylic over a black window from reading grey. Dark theme: `out = ceiling - ceiling * (1 - in) ^ exponent` keeps a black acrylic over a white window from reading grey. Off by default; mode 6 and the other backends ignore it.
  - Mode 8 puts it at the end of the glass and moves the curve's end for its tint layer; mode 3 puts it on the blurred backdrop before the luminosity and tint blends. Measured values and recommended settings are in docs/backend-matrix.md.
  - C++: `MaterialSession::setGlassTone()`, `glassTone()`; `normalizeGlassTone()`, `kParamGlassTone`.
  - C ABI: `dkm_set_glass_tone_v1` (NULL = off), `dkm_query_glass_tone_v1`; `DKM_PARAM_GLASS_TONE`.
  - Python: `GlassToneV1`, `MaterialSession.set_glass_tone()` / `glass_tone()`.
  - Demo: Floor / Ceiling and Tone Curve sliders; the light-theme luminosity default in the demo is 80 (was 65).

### Unchanged by default
- A window that never sets a tone draws no curve (the glass graph is the 1.1 one).
- A window that never sets an edge looks as in 1.1: mode 6 keeps its two-stroke Fresnel rim (it is now the default edge: 2.65 dip, 2 layers, light from the top left, same stroke widths, insets and colours), modes 3 and 8 draw none.

### Internal
- The mode 6 rim moved from `OpticalGlass` into `CompanionDriverBase` (`GlassEdge.cpp` holds the stroke layout and colours), so CompositionGlass shares it.

## 1.1.1 (2026-12-20)

### Changed
- The acrylic noise tile's Direct3D device now uses the minimum-power hardware adapter (falling back to the default adapter, then WARP). On hybrid-GPU laptops the default adapter could be the discrete GPU, which kept its driver loaded and the GPU awake for a static 256×256 tile.

## 1.1.0 (2026-12-19)

The C ABI stays at version 1 and all 1.0 exports keep their signatures; one export is added.

### Fixed
- C ABI: the global lock is no longer held while DKMaterial talks to the window. A host that calls `dkm_*` from `WM_SIZE` / `WM_WINDOWPOSCHANGED` (as the integration guide says) could re-enter a locked `std::mutex` on the same thread while `dkm_attach_v1` was running `SetWindowPos`.
- `dkm_attach_v1` with the same kind but a different role rebuilt nothing and kept the old role; it now re-creates the session.
- Every C ABI call records its result for `dkm_last_error()`; `E_HANDLE` and similar paths used to leave a stale value.
- Desktop Acrylic: when the calibrated CompositionGlass path fails and DWM/accent takes over, the result now reports `FallbackReason::CompositionFailed` and state 2 instead of looking like a clean attach.
- `MaterialSession::attach` rejects out-of-range kinds and roles, and a failed attach (including "transparency disabled") releases the window registration while keeping `queryResult()` readable.
- Detaching companion glass restores the owner's corner preference to the system default; it used to force round corners on windows that never had them. The DWM backends also restore the window's original dark-mode attribute.
- The backdrop window class is registered with DKMaterial's own module handle, so a process that loads DKMaterial twice (static library and DLL) no longer shares one module's window procedure.
- Integration guide 1.3 recommended `WS_EX_LAYERED` + `LWA_ALPHA`, which ignores per-pixel alpha and covers the glass; it now describes the DirectComposition and `UpdateLayeredWindow` set-ups that actually work.

### Changed
- `brightness` is real brightness now: a D2D Exposure step in the effect chain scales the blurred backdrop (100 = unchanged, 200 = twice the light, 50 = half, effective range 25–200). It used to lay a white or black layer over the glass, so 150 meant 50% white and looked washed out. If the system compositor refuses the Exposure effect, the old layer is used as a fallback.
- Mode 3 (calibrated Desktop Acrylic) honours the caller's blur, saturation, brightness and shadow. Up to 1.0, `calibrateDesktopAcrylicParams()` replaced them with fixed values (blur 34, saturation 116/112, brightness from `systemLuminosity`, shadow 0). The calibration now scales the caller's values (blur ×34/26, saturation ×1.16 dark / ×1.12 light), so default parameters look exactly as before; `systemLuminosity` drives a separate luminosity layer with the same ramps as before. The blend policy is still chosen by role.
- `cornerRadiusDip = 0` now means square corners for every backend. Before, the companion backends replaced 0 with an 8–16 dip default, so e.g. a maximised panel could not get square corners.
- A window that is already visible at attach time shows its companion glass straight away; `setVisible(true)` is no longer required for that case.
- While companion glass is attached, the owner's DWM open/minimise/restore animations are disabled (they scaled only the owner and made the glass look like a second layer). Restored on detach.
- The owner's display affinity (for example `WDA_EXCLUDEFROMCAPTURE`) is mirrored onto the companion window.
- Companion backends must be driven from the window's thread; other threads get `RPC_E_WRONG_THREAD` (queries stay allowed). Composition objects were never usable from other threads, so this turns crashes and silent failures into an error code.
- Owner tracking no longer handles `WM_SIZE` in addition to `WM_WINDOWPOSCHANGED`, halving sync work per move/resize.
- `resize()` arguments are documented as hints; the engine always measures the window itself.

### Added
- Mode 3 uses the WinUI `AcrylicBrush` luminosity recipe (microsoft-ui-xaml, MIT) in one effect graph: the backdrop over an opaque fallback colour, blur, saturation, a Color blend with the luminosity colour, a Luminosity blend with the tint colour, then Exposure and 2% tiled noise. `systemLuminosity` is the recipe's luminosity opacity (0–100 %), the tint keeps its blend-policy alpha. If the compositor refuses the graph, mode 3 keeps the 1.0 layers; without the D3D device needed for the noise tile it drops only the noise.
- `kGlassFlagPreferHostBackdrop` / `DKM_GLASS_FLAG_PREFER_HOST_BACKDROP` (modes 3 and 8, Windows 11 22000+): the glass is drawn inside the owner window with a `HostBackdropBrush` instead of a companion window behind it (`Backend::HostBackdrop`, no outer shadow). When the system or the window cannot do it, the session falls back to the companion window and reports `OsUnsupported` or `CompositionFailed` with state 2.
- Mica / Mica Alt on Windows 11 21H2 (builds 22000–22620) use the undocumented DWM attribute 1029 instead of falling straight back to accent blur. Mica Alt does not exist there, so it gets Mica and reports `OsUnsupported`.
- `kGlassFlagSolidFallback` / `DKM_GLASS_FLAG_SOLID_FALLBACK`: when Windows does not allow transparency, draw an opaque `rgb` (or the high-contrast window colour) behind the owner (`Backend::SolidColor`, `PolicyDisallowed`, state 2) instead of failing; with mode 0 the same background is drawn on purpose. Changing this flag or `PreferHostBackdrop` in `update()` re-attaches the session.
- Per-material parameter specs. Each material now declares the exact parameters it reads (`MaterialParam` bits with ranges and defaults): `materialParamSpec(kind)` / `dkm_query_param_spec_v1` before attach, `MaterialSession::paramSpec()` / `dkm_query_session_param_spec_v1` for the backend a window actually got. The table is in `docs/backend-matrix.md`; parameters outside a spec have no effect. `dkm_set_bubble_beak` returns `E_NOTIMPL` on a material without a beak (it returned `E_FAIL`).
- `kGlassFlagClientAreaOnly` / `DKM_GLASS_FLAG_CLIENT_AREA_ONLY`: companion glass covers only the client area, so a standard captioned window can keep its native frame.
- `dkm_query_host_hwnd` and `MaterialSession::role()`, `kind()`, `callableFromCurrentThread()`.
- Python: `GlassFlags.CLIENT_AREA_ONLY`, `MaterialSession.host_hwnd()`; `attach()` on a new window detaches the previous one first.
- CTest runs the stress soak (`--stress`) in CI.

### Internal
- New `CompanionDriverBase` holds the host window, target, root, shadow and the attach/sync/layout/teardown flow shared by CompositionGlass and OpticalGlass.
- One generic `D2DEffect` replaces the separate blur and saturation effect classes.
- OpticalGlass rebuilds its highlight gradients only when the theme changes, not on every parameter update.
- C ABI functions share one lookup helper; DWM attribute numbers are named constants.

## 1.0.0
- Initial release.
