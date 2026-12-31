<img src="docs/icon.svg" width="96" alt="MobileCAD icon: a 3D block shaped like an M">

# MobileCAD

[![Latest Release](https://img.shields.io/github/v/release/babaolu/MobileCAD?color=brightgreen&label=Latest%20Release)](https://github.com/babaolu/MobileCAD/releases/latest)
[![Download APK](https://img.shields.io/badge/Download-Release%20APK-brightgreen?logo=android)](https://github.com/babaolu/MobileCAD/releases/latest)
[![Platform](https://img.shields.io/badge/Platform-Android%2014%2B%20(API%2034%2B)-green.svg)](https://developer.android.com)
[![Architecture](https://img.shields.io/badge/Architecture-ARM64%20(arm64--v8a)-blue.svg)]()
[![Vulkan](https://img.shields.io/badge/Graphics-Vulkan%201.1--1.4-red.svg)](https://www.vulkan.org)
[![C++](https://img.shields.io/badge/Language-C%2B%2B20-orange.svg)]()
[![Page Size](https://img.shields.io/badge/ELF%20Alignment-16%20KB%20Compliant-brightgreen.svg)]()

A high-performance, native Android 3D CAD application built from the ground up in C++20 and **Vulkan 1.1–1.4** with Cook-Torrance GGX PBR specular shading. Designed specifically for touchscreens and active styluses (Samsung S-Pen), MobileCAD bypasses bloated intermediate abstractions (no X11, no Wayland, no GLFW, no Gradle) by interfacing directly with Android's `NativeActivity` and `ANativeWindow`.

The entire engineering toolchain is self-hosting: development builds are configured, compiled, packaged, aligned, signed, and deployed **on-device** inside native Termux on a Samsung Galaxy S23 Ultra (Snapdragon 8 Gen 2 / Adreno 740 GPU), with releases built and signed by GitHub Actions.

**New to CAD? Start with the [beginner's guide](docs/guide/README.md):** illustrated lessons, from an empty scene to a finished object.

---

## Download

[![Download APK](https://img.shields.io/badge/Download%20APK-v1.4.0%20(ARM64)-brightgreen?style=for-the-badge&logo=android)](https://github.com/babaolu/MobileCAD/releases/latest)

This page describes version 1.4.0. It needs **Android 14 or newer** on a 64-bit ARM phone or tablet with Vulkan.

- **Release page**: [github.com/babaolu/MobileCAD/releases/latest](https://github.com/babaolu/MobileCAD/releases/latest)
- **APK**: [`MobileCAD-arm64-v8a.apk`](https://github.com/babaolu/MobileCAD/releases/latest/download/MobileCAD-arm64-v8a.apk), with its SHA-256 in `MobileCAD-arm64-v8a.apk.sha256`

### If you have an older version

Versions up to 1.2.0 weren't signed with the permanent release key, so Android can't update them to this one. **You must uninstall the old version first, and uninstalling deletes everything saved inside the app.**

1. In the old version, save your project as `.mcad` or `.mcadx`, and check in a file manager that the file is in **Download**.
2. Uninstall the old version, then install 1.4.0.
3. In the File tab, tap **Open file...** and choose your project from Download.

Android doesn't let the new installation replace files the old one made. When you save, MobileCAD puts a new file beside the old one, such as `house_2.mcad`, and tells you its name.

From 1.3.0 on, every release is signed with the same key and installs as a normal update.

---

## What you can build

MobileCAD is for building anything, from a 1 cm bolt to a 100 m city block. It has a few general tools that combine:

| Where | Tools |
|:---|:---|
| **Add > Shapes, Building** | Box, cylinder (or any prism from 3 sides), sphere; walls, doors, windows, stairs and roofs |
| **Add > Sketch** | Draw or type an outline, then **Extrude** (with twist and taper), **Revolve**, **Sweep** along a path or helix, or **Loft** between two outlines. All stay editable. |
| **Edit > Tools** | **Pattern** (line, grid, circle), **Mirror**, **Hollow** and **Slice**, each with a preview |
| **Parts** | **Subtract** and **Union** |

Lengths are in metres, from 0.01 to 50. STL and OBJ files open at their true size. For example, a helical gear is a twisted tooth, repeated in a circle, on a cylinder with holes subtracted.

---

## System & Device Requirements

| Requirement Category | Specification & Details |
|:---|:---|
| **CPU Architecture** | **`arm64-v8a`** (64-bit ARMv8-A / ARMv9-A). 32-bit `armeabi-v7a` and `x86_64` emulators are not targeted. |
| **Android OS Version** | **Minimum:** Android 14 (API 34)<br>**16 KB Memory Page Compliance:** Fully aligned and verified for Android 15+ kernels (`-Wl,-z,max-page-size=16384` and `zipalign -P 16 4`). |
| **GPU & Vulkan Driver** | **Hardware Vulkan 1.1 / 1.3 / 1.4 Driver** with SPIR-V 1.3 support and `VK_FORMAT_D32_SFLOAT` hardware depth buffering.<br>*Supported GPUs include:* Qualcomm Adreno 600/700/800 series, ARM Mali-G76/G78/Immortalis series, Samsung Xclipse (AMD RDNA2/3). |
| **Display & Refresh Rate** | Capacitive multi-touch screen supporting **60Hz, 90Hz, or 120Hz** locked frame cadence via Vulkan FIFO presentation mode (`VK_PRESENT_MODE_FIFO_KHR`). |
| **Stylus Support** | Full native support for **Samsung S-Pen** and active styluses (pressure-free hover, sub-millimeter 2D freehand/spline drawing, and 3D surface picking). Standard touch is fully supported. |
| **File Storage Access** | Standard POSIX read/write access to `/sdcard/Download/` for CAD file exchange (`.mcad` / `.mcadx` projects, `.stl` meshes, `.obj` models, ISO 10303-21 `.step` solids, and AutoCAD `.dxf` drawings), with a fallback to app-private internal storage only if Download can't be written at all. |

---

## Technical Architecture

```
                  +----------------------------------------------+
                  |           Android OS / SurfaceFlinger        |
                  +----------------------------------------------+
                                         |
                                         v
                  +----------------------------------------------+
                  |         NativeActivity (ANativeWindow)       |
                  +----------------------------------------------+
                                         |
                +------------------------+------------------------+
                |                                                 |
                v                                                 v
  +---------------------------+                     +---------------------------+
  |    Touch & S-Pen Input    |                     |   Vulkan 1.4 Render Loop  |
  |  (AMotionEvent / ALooper) |                     |   (2-Frame Sync Ring)     |
  +---------------------------+                     +---------------------------+
                |                                                 |
                v                                                 v
  +---------------------------+                     +---------------------------+
  |      Arcball Camera       |                     |  Hardware Depth Buffer    |
  | (Orbit / Pan / Pinch-Zoom)|                     |     (VK_FORMAT_D32_SFLOAT)|
  +---------------------------+                     +---------------------------+
                |                                                 |
                +------------------------+------------------------+
                                         |
                                         v
                  +----------------------------------------------+
                  |       Dynamic Push Constants (MVP Matrix)    |
                  +----------------------------------------------+
                                         |
                                         v
                  +----------------------------------------------+
                  |       Slang SPIR-V 1.3 Shader Pipeline       |
                  |     (Adreno-optimized, bufferless cube)      |
                  +----------------------------------------------+
```

### Core Graphics Engine
- **Vulkan 1.4 API Core**: Initialized with `VK_API_VERSION_1_4` targeting modern mobile Vulkan drivers.
- **Hardware Depth Buffer**: `VK_FORMAT_D32_SFLOAT` device-local attachment with optimal tiling and `VK_IMAGE_ASPECT_DEPTH_BIT`, enabling clean occlusion for complex 3D meshes.
- **Two-Frame Synchronization Ring**: Double-buffered in-flight frame synchronization (`kMaxFrames = 2`) using dedicated fences and acquire/render semaphores, eliminating GPU pipeline stalls while respecting mobile thermal and driver constraints.
- **Dynamic Viewport & Scissor**: Viewport and scissor states are bound dynamically (`VK_DYNAMIC_STATE_VIEWPORT`, `VK_DYNAMIC_STATE_SCISSOR`) to automatically accommodate Android multi-window, split-screen, and orientation changes without costly pipeline recreations.
- **Push Constant Transform Dispatch**: High-throughput 64-byte vertex push constants (`VK_SHADER_STAGE_VERTEX_BIT`) dispatch the combined Model-View-Projection (MVP) matrix directly into fast command buffers without descriptor set allocation overhead.

### Mobile-Optimized Shaders
- **Slang Shading Language**: Shaders are authored in modern Slang (`.slang`) and compiled to SPIR-V.
- **Adreno Compatibility Profile (`glsl_450+SPIRV_1_3`)**: Compiled targeting SPIR-V 1.3 to comply with Qualcomm Adreno mobile driver linker specifications, preventing non-input/output variables (such as PushConstant blocks) from invading the `OpEntryPoint` interface list.
- **Algorithmic Bufferless Geometry**: The reference 3D CAD cube is procedurally evaluated in `simple.vert.slang` using vertex IDs, eliminating stack-allocated constant composite memory pressure.

### Custom 3D Math & Arcball Camera
- **Vulkan NDC Clip Space**: Custom header-only math library (`Vec3<T>`, `Mat4<T>`) designed strictly for Vulkan right-handed clip space:
  - Inverted Y-axis ($+Y$ down: $M_{1,1} = -\frac{1}{\tan(\text{fovy}/2)}$).
  - Reversed depth, $1$ at the near plane and $0$ at the far plane ($M_{2,2} = \frac{zNear}{zFar - zNear}$, $M_{2,3} = \frac{zFar \cdot zNear}{zFar - zNear}$), compared with `GREATER_OR_EQUAL`. With a float buffer this keeps small parts free of flicker in a 100 m scene.
  - Canonical row-major matrix memory layout matching shader `row_major float4x4`.
- **Spherical CAD Arcball Camera**:
  - **Single-Finger / S-Pen Orbit**: Incremental azimuth (yaw) and elevation (pitch) rotation, clamped to $[-1.48, 1.48]$ radians to prevent gimbal lock.
  - **Two-Finger Pinch-to-Zoom**: Continuous distance scaling relative to touch cluster distance.
  - **Two-Finger Midpoint Pan**: Translates the camera focus target along the camera's local right and up axes proportional to distance and viewport height.

---

## 16 KB Page-Size Compliance

Modern Android 15+ devices and 64-bit ARM architectures require binaries to support **16 KB (16384 bytes)** virtual memory page sizes:
1. **Application Shared Library (`libmobilecad.so`)**: Linked with `-Wl,-z,max-page-size=16384` to ensure ELF `LOAD` segments are aligned to 16 KB boundaries.
2. **C++ Standard Library (`libc++_shared.so`)**: Because NDK r26 ships unaligned 4 KB `libc++_shared.so` prebuilts, MobileCAD's build pipeline dynamically re-links `libc++_static.a` and `libc++abi.a` with `-Wl,-z,max-page-size=16384`, caching the aligned runtime in `build/mcad-tmp/`.
3. **APK Packaging Alignment**: Native `.so` libraries are stored uncompressed (`zip -0`) and aligned using `zipalign -P 16 4`, satisfying both the 16 KB memory-mapping requirement and standard 4-byte zip alignment.

---

## Repository Structure

```
MobileCAD/
├── assets/
│   └── shaders/                     # Compiled SPIR-V shaders packaged into APK
│       ├── simple.vert.spv
│       └── simple.frag.spv
├── ndk-build/
│   ├── AndroidManifest.xml          # Canonical APK manifest (hasCode="true", NativeActivity)
│   ├── CMakeLists.txt               # Primary NDK CMake configuration
│   └── res/                         # App icon (colours per variant: scripts/package_apk.sh)
├── scripts/
│   ├── build_apk.sh                 # Full automated build, package, sign, & install pipeline
│   ├── build_laptop.sh              # The same on an x86_64 Linux laptop
│   ├── release.sh                   # Release key setup, and signing on the laptop as a fallback (owner only)
│   ├── publish_release.sh           # Checks and publishes a signed release
│   ├── version.env                  # Version and Android level, in one place
│   ├── compile_shaders.sh           # Slang to SPIR-V compilation script
│   └── setup_android.sh             # Native Termux environment dependency installer
├── src/
│   ├── main.cpp                     # NativeActivity entry point (android_main, input event loop)
│   ├── app/
│   │   ├── CADApp.h                 # Main application controller & touch dispatcher
│   │   └── CADApp.cpp               # Vulkan swapchain, render pass, and frame orchestrator
│   ├── geometry/
│   │   ├── ModelOps.{h,cpp}         # Extrude, sweep, loft, pattern, mirror, hollow, slice (runs on a laptop too)
│   │   └── Primitives.h             # 3D CAD Primitives, Splines, Bevels, Revolve
│   ├── io/
│   │   ├── StepExporter.h           # ISO 10303-21 STEP AP214 B-Rep solid/surface exporter
│   │   ├── ArchFormat.h             # .mcadx Super-Format container & AutoCAD .dxf dual exporter
│   │   ├── MeshImporter.h           # Watertight Binary/ASCII STL & Wavefront OBJ importer
│   │   ├── MeshExporter.h           # Binary STL and multi-part Wavefront OBJ exporter
│   │   └── SceneSerializer.h        # Binary .mcad workspace serializer (v5)
│   ├── rendering/
│   │   ├── Camera.h                 # Spherical Arcball camera (orbit, pan, zoom)
│   │   ├── MeshBuffer.{h,cpp}       # Vulkan GPU vertex and index buffer abstraction
│   │   ├── VulkanContext.{h,cpp}    # VkInstance, VkDevice, Surface, Queues, Sync objects
│   │   ├── Swapchain.{h,cpp}        # VkSwapchainKHR, VkImageViews, Depth buffer (D32_SFLOAT)
│   │   ├── Pipeline.{h,cpp}         # SPIR-V asset loader and VkShaderModule factory
│   │   └── shaders/
│   │       ├── simple.vert.slang    # Vertex transform & PBR push constant unpacking
│   │       └── simple.frag.slang    # Studio PBR Metallic-Roughness lighting & CAD unlit lines
│   └── utils/math/
│       ├── Vec3.h                   # 3D vector math (dot, cross, normalize)
│       ├── Mat4.h                   # 4x4 matrix transforms (perspective, lookAt, rotations)
│       └── Ray.h                    # 3D Ray-AABB and Möller-Trumbore Ray-Triangle intersection
└── README.md
```

---

## On-Device Build & Deployment Workflow

### 1. Prerequisites (Inside Native Termux)
Run the setup script to install Clang, CMake, Ninja, OpenJDK, and Android build tools:
```bash
./scripts/setup_android.sh
```

Ensure your environment variables are configured (e.g., in `~/.bashrc`):
```bash
export ANDROID_JAR=$HOME/android-sdk/platforms/android-34/android.jar
export ANDROID_NDK_HOME=$HOME/android-sdk/ndk/26.1.10909125
```

### 2. Compile Shaders
If modifying `.slang` sources, compile them to SPIR-V (using `slangc`):
```bash
./scripts/compile_shaders.sh
```

### 3. One-Command Build & Run
To compile `libmobilecad.so`, generate `classes.dex`, assemble the staging package, align to 16 KB, sign with debug keystore, and install over wireless ADB:
```bash
./scripts/build_apk.sh
```

If an active ADB device is connected (e.g. `adb connect 192.168.0.x:<port>`), `build_apk.sh` automatically installs `mobilecad-dev.apk` and launches it. This development build is called **MobileCAD Dev** (`com.mobilecad.dev`). It installs beside the released app and keeps its own scene and settings.

### 4. Live Logcat Monitoring
```bash
adb logcat -v threadtime -s MobileCAD
```

Expected startup sequence:
```text
MobileCAD: android_main ENTERED
MobileCAD: CADApp::init: starting
MobileCAD: VulkanContext created
MobileCAD: Swapchain created: format=37, extent=1080x2316
MobileCAD: Render pass initialized
MobileCAD: Pipeline layout initialized
MobileCAD: Graphics pipeline initialized
MobileCAD: Framebuffers initialized
MobileCAD: CADApp::init: done
MobileCAD: onWindowResized: rebuild complete swap=1080x2316
```

---

---

## New in version 1.3.0

| Model | Edit | Blueprint | Subtract |
|:---:|:---:|:---:|:---:|
| <img src="docs/screenshots/model.png" width="200" alt="A small house with a gable roof, with the view buttons under the compass"> | <img src="docs/screenshots/edit-door-wall.png" width="200" alt="The Edit tab with the sizes of a door wall, and the model above it"> | <img src="docs/screenshots/blueprint.png" width="200" alt="The house from above with wall lengths, layers and door swings"> | <img src="docs/screenshots/subtract.png" width="200" alt="The Parts tab after cutting two round holes in a plate"> |

- **New interface.** Undo, Redo and Save are always in the top bar. The tabs Parts, Add, Edit, View and File open a sheet over the lower part of the screen, so the model stays in view. Sketch, wall chain, measure and choose-a-face have their own bar with a Done button.
- **Fit.** One tap shows all parts. Iso, Top, Front, Right and Reset also fit. Scenes can be 100 m across, and parts can be placed up to 50 m from the centre.
- **Building parts** keep editable sizes: walls, doors, windows, stairs and roofs, with openings placed anywhere along the wall.
- **Safer files.** Saving and exporting ask before replacing a file, never damage the old one if something goes wrong, and save beside files the app can't replace. **Open file...** opens a project or mesh from anywhere on the phone.
- **Nothing lost.** The scene and project name come back after Android closes the app. Exit asks whether to save.
- **Undo** treats a colour drag as one step and also covers Solid/Cut and the wall chain.
- **Readable on any screen.** Text and buttons follow the screen density, with four UI sizes in View.

---

## New in v1.2.0: ISO STEP, Architectural BIM Studio & .mcadx / .dxf Formats

### 1. Custom Touch QWERTY Project & File Naming
- **On-Screen Touch Keyboard Modal (`renderKeyboardPopup`)**: Integrated touch-friendly 4-row QWERTY keyboard with `[ CAPS / Shift ]`, `0-9`, `a-z`, `-`, `_`, backspace, and clear buttons.
- **Filename Sanitization**: Automatically validates and sanitizes input strings to filesystem-safe alphanumeric characters.
- **Unified Across All Exporters**: Renaming the project instantly updates the filenames for all export targets: STL, OBJ, STEP, DXF, MCAD, and MCADX in `/sdcard/Download/`.

### 2. Native ISO 10303-21 STEP AP214 B-Rep Solid Exporter (`.step`)
- **Topological B-Rep Modeling**: Exports true solid representations (`MANIFOLD_SOLID_BREP`) compliant with the `AUTOMOTIVE_DESIGN` AP214 schema.
- **Exact Geometry**: Generates `CLOSED_SHELL` containing `ADVANCED_FACE` entities with exact `AXIS2_PLACEMENT_3D` plane normals and `SI_UNIT(.MILLI.,.METRE.)` millimeter scaling.
- **Embedded Surface Styling**: Injects `COLOUR_RGB` styling entities directly derived from Cook-Torrance PBR surface properties.
- **CAD Interoperability**: Seamlessly imports into FreeCAD, SolidWorks, Autodesk Fusion, Rhino, and CATIA.

### 3. Architectural BIM & Floorplan Studio
- **Parametric Architectural Elements**:
  - `ArchWall`: Solid concrete/masonry wall segment with customizable length, thickness, and height.
  - `ArchDoor`: Wall with framed doorway opening, jambs, header, and 90° swinging door leaf on `A-DOOR` layer.
  - `ArchWindow`: Wall with centered aperture, timber sill, surround framing, and glass pane on `A-WIND` layer.
  - `ArchStair`: Watertight solid staircase prism with customizable step count, total rise, total run, and tread width on `A-STAIR` layer.
  - `ArchRoof`: Pitched gabled roof prism with customizable width, length, ridge height, and eave overhangs on `A-ROOF` layer.
- **2D Continuous Wall Chain Tool**: Tap ground sequentially ($P_0 \to P_1 \to P_2$) to dynamically project ray-ground intersections ($Y=0$) and generate connected 3D wall segments with automatic length and angle calculations. Includes `[ Close Wall Loop ]` for watertight floorplan enclosures.
- **2D Blueprint Plan View Overlay**: Snaps the camera to an orthographic top-down viewpoint and renders dynamic 2D vector dimensions, 90° door swing arcs, and CAD layer badges directly onto the viewport canvas.

### 4. Extended Super-Format Container (`.mcadx`) & AutoCAD DXF (`.dxf`)
- **`.mcadx` Super-Format Container**: Next-generation binary CAD container format featuring the `MCADX100` magic header, 16-byte chunk alignment, and IEEE 802.3 CRC32 data integrity verification. Stores project metadata, camera state, layer mappings, architectural BIM properties, Cook-Torrance PBR materials, and GPU mesh geometry.
- **AutoCAD DXF Exporter (`.dxf`)**: Standards-compliant AutoCAD 2000 (`AC1015`) dual-format exporter outputting full 3D mesh geometry (`3DFACE`) alongside projected 2D floorplan vectors (`LINE`, `ARC`, `TEXT` dimension annotations) organized across industry-standard CAD layers (`A-WALL`, `A-DOOR`, `A-WIND`, `A-STAIR`, `A-ROOF`, `A-DIMS`, `3D-MESH`).

---

## Development Roadmap

- [x] **Phase 0 — Toolchain Foundation**: On-device ARM64 Clang/CMake/Ninja build system in Termux.
- [x] **Phase 1 — Vulkan 1.4 Render Loop**: Stable `NativeActivity` event loop, 2-frame synchronization ring, device-lost recovery.
- [x] **Phase 2 — Non-Gradle Packaging**: Standalone `aapt2`, `d8` stub dex generator, `zipalign`, and `apksigner` automation.
- [x] **Phase 3 — 16 KB Page-Size Compliance**: Segment alignment enforcement for `libmobilecad.so` and `libc++_shared.so`.
- [x] **Phase 4 — Diagnostic Cleanliness**: Silenced per-frame log spam and verified lifecycle transitions.
- [x] **Phase 5 — Dynamic Surface & Color**: Enabled dynamic viewport/scissor and resolved composite alpha blending.
- [x] **Phase 6 — 3D Projection & Depth Buffer**: Hardware `VK_FORMAT_D32_SFLOAT` depth buffer, push constant MVP dispatch, and procedural reference cube.
- [x] **Phase 7 — Touch & S-Pen CAD Camera**: Spherical Arcball camera supporting single-pointer orbit, two-pointer pinch zoom, and pan.
- [x] **Phase 9 — Memory Allocator & CAD Grid**: Device-local vertex/index buffers (`MeshBuffer`), XYZ triad, lit solid mesh pipeline, and CAD reference grid.
- [x] **Phase 10 — Viewport UI Overlay**: Dear ImGui Vulkan/Android HUD overlay, camera view presets, and parametric solid primitives.
- [x] **Phase 11 — Geometric Modeling Kernel & STL Export**: Manifold C++20 CSG Boolean kernel (Subtract/Drill Hole, Union, Intersect, Hollow Pipe), interactive parametric dimension sliders, and watertight binary STL export.
- [x] **Phase 12 — Mobile Direct Numeric & Keypad Input**: On-screen touch numeric keypad popup with direct entry and +/- steppers.
- [x] **Phase 13 — Viewport Ray-Casting & 3D Object Picking**: Screen-to-world unprojection, Möller-Trumbore ray-triangle intersection, and bounding box selection highlighting.
- [x] **Phase 14 — Interactive 3D Compass Gizmo**: Orthographic viewport indicator with touch-interactive XYZ cardinal view snapping.
- [x] **Phase 15 — Precision Direct-Touch Styling**: Touch-optimized HUD layouts, collapsed unhide button below system status bar, and horizontal scrolling.
- [x] **Phase 16 — Multi-Selection, Cutters, & 2D Sketch Profiles**: Alpha-blended ghost pipeline for negative cutters, multi-part CSG Boolean union/subtract/grouping, 2D freehand S-Pen drawing, Catmull-Rom splines, parametric 2D shapes, and 3D bevel/chamfer extrusion.
- [x] **Phase 17 — 3D Revolve / Lathe, Workspace Save/Load, & OBJ Export**: Radial polygon lathe generator, native `.mcad` binary workspace serialization, and multi-part Wavefront `.obj` export.
- [x] **Phase 18 — Zero-Lag Undo / Redo History & 3D Caliper**: Bounded CPU snapshot history stack for non-blocking undo/redo, and 3D surface point-to-point caliper with vertex snapping and screen-space dimension overlay.
- [x] **Phase 19 — STL/OBJ Mesh Importer & Studio PBR Materials**: Watertight Binary/ASCII STL and Wavefront OBJ importer with automatic millimeter scaling, mobile file scanner for `/sdcard/Download/`, 128-byte push constant packing, Studio PBR Metallic-Roughness shader pipeline, and per-part CAD material presets.
- [x] **Phase 20 — Multi-Face PBR Materials & Precision Numpad**: Individual face selection/picking, per-face Cook-Torrance material assignments, and precision numpad direct keypad input.
- [x] **Phase 21 — In-App User Guide**: Comprehensive multi-category in-app reference guide with quick close and category navigation.
- [x] **Phase 22 — CI/CD Automation & GitHub Release Packaging**: Automated GitHub Actions workflow with NDK r26, standalone Android build tools, and automated release asset bundling.
- [x] **Phase 23 — Architectural BIM Studio, ISO STEP Exporter, & .mcadx / .dxf Formats**: Parametric BIM primitives, continuous wall drawing, 2D Blueprint Plan View, native ISO 10303-21 STEP AP214 exporter, AutoCAD DXF dual exporter, and `.mcadx` Super-Format container with CRC32.
- [x] **Phase 24 — v1.2.0 Release Packaging & Documentation**: Version bump to `v1.2.0`, comprehensive documentation, and signed release APK publishing.
- [x] **Phase 25 — v1.3.0**: New touch interface, Fit, safe file handling, separate development app, and releases built and signed on GitHub with one permanent key.

- [x] **Phase 26 — v1.4.0 General tools**: Twist, taper, sweep and loft; pattern, mirror, hollow and slice; a worker thread with Cancel; sizes from 1 cm to 50 m; import at true size; laptop tests in `tests/`.

---

## License

Licensed under the [MIT License](LICENSE).
