# AGENTS.md — MobileCAD

> **Picking up work?** Read [HANDOFF.md](HANDOFF.md) first: current state, next tasks, decisions and traps.
> Update its "Now" section before you stop.

C++20 / Vulkan Android NDK app. ARM64-only target (`arm64-v8a`, `minSdk=34`, `targetSdk=34`; version and SDK levels live in `scripts/version.env`). No Gradle.
ADB WiFi device: Dynamic pairing/connect port (e.g., `192.168.0.131:<PORT>`). **Never hardcode ports**; always query via `adb devices` or ask/query at session start (`adb connect 192.168.0.131:<PORT>`).

## Prerequisites

Two env vars must be set before any command:
```bash
export ANDROID_JAR=/data/data/com.termux/files/home/android-sdk/platforms/android-34/android.jar
export ANDROID_NDK_HOME=/data/data/com.termux/files/home/android-sdk/ndk/26.1.10909125
```

The `~/AI/arm64-ndk/arm64-android.toolchain.cmake` toolchain must be present (sets Clang compiler to native ARM64, `--target=aarch64-linux-android34`, and NDK sysroot).

## Automated Build & Deployment

The entire build, 16 KB ELF alignment, packaging, signing, and auto-installation is encapsulated in a single script:
```bash
bash scripts/build_apk.sh
```
Don't run termux-fix-shebang on tracked scripts.

Both build scripts build only the **dev variant**, which installs beside the released app:

| Variant | Package | Label | Debuggable | Build | Signed with |
|---|---|---|---|---|---|
| dev | `com.mobilecad.dev` | MobileCAD Dev | yes | Debug, `build/` | `debug.keystore` |
| release | `com.mobilecad` | MobileCAD | no | Release, `build-release/` | the owner's release key |

`scripts/package_apk.sh` makes both from the one `ndk-build/AndroidManifest.xml` and sets the package, label, icon colours and debuggable flag itself. The activity class is `com.mobilecad.MainActivity` in both, so launch the dev app with `com.mobilecad.dev/com.mobilecad.MainActivity`. **Never test on, clear or uninstall `com.mobilecad`: it is the owner's own app.**

On the x86_64 laptop use `scripts/build_laptop.sh [--install]` instead: NDK cross build + package + 16 KB align + sign (`--install` presses HOME first, then `adb install -r` and launches). It runs `fetch_deps.sh`, signs with `${MOBILECAD_KEYSTORE:-debug.keystore}` and refuses to run without that key (it never generates one).

## Dependencies

Dear ImGui, Manifold and Vulkan-Headers are pinned to exact commits in `scripts/deps.lock` and fetched into `external/` (gitignored) by `scripts/fetch_deps.sh`. Every build script runs it; it is idempotent and refuses to touch a checkout with local edits. Never `git clone` a branch tip into `external/` — Manifold's latest API does not compile with this code.

To bump a dependency: change its SHA (and version comment) in `scripts/deps.lock`, run `./scripts/fetch_deps.sh`, build, then run the on-device checks before committing.

## Signing

The laptop's `debug.keystore` (gitignored, never commit it) is the canonical debug key. Termux must sign with a copy of it (`MOBILECAD_KEYSTORE=/path/to/debug.keystore ./scripts/build_apk.sh`, or place it at the repo root). An APK signed with a different key makes `adb install -r` fail with `INSTALL_FAILED_UPDATE_INCOMPATIBLE`, and the only way past that is an uninstall, which wipes the app's internal data — including `files/autosave.mcad`.

## Releases

Releases are built, signed and published by the `Release` workflow (`.github/workflows/release.yml`). Every release has the same key.

**Rules for agents:**
- Never approve a release run. Only the owner does.
- Start the workflow with a version only after the owner has said "release <that version>" in this conversation. Without those words, for that exact version, never. A run with an empty version only tests the build and is always fine.
- Never read, set or delete the release secrets. `gh secret list --env release` (names only) is fine.
- Never create, open or copy the release key, never ask for its password, and never run `release.sh` with the real key.
- Never tag or publish by hand, and never delete or retry a failed release without asking.

**Making a release:**
1. Raise `VERSION_NAME` and `VERSION_CODE` in `scripts/version.env` (the only place), name the version in `README.md`, and rewrite `RELEASE_NOTES.md`, which starts with `# MobileCAD <version>` and becomes the release text. Push main.
2. Run the workflow with an empty version: the build must pass, and publishing is skipped.
3. The owner starts it with the version, or says "release <version>" and the agent starts it. Only the owner approves the `release` environment. Main must not move until it is published.

**What the workflow checks:** the build job has no secrets and stops early unless the ref is main, the version and notes match, `scripts/release_cert.sha256` exists, and the tag and release don't. The publish job repeats that, compares the APK's SHA-256 with the build job's, signs, and checks the signer, the pinned certificate, the commit and `check_release_apk.sh`. Only then does it create the tag and release, and it downloads both files again to compare them.

**Setup (owner, once):** `bash scripts/release.sh --setup-github` in the owner's own terminal. It creates the key at `${MOBILECAD_RELEASE_KEYSTORE:-$HOME/keys/mobilecad-release.jks}` if it is missing, writes the certificate fingerprint to `scripts/release_cert.sha256`, and stores the key and password as secrets of the `release` environment. It never replaces a key or a fingerprint. Losing the key ends all updates.

**Fallback when GitHub Actions is unavailable (owner only):** `bash scripts/release.sh` builds, signs and checks on the laptop with the same scripts, and writes the APK and its `.sha256` to `dist/` (gitignored). `bash scripts/publish_release.sh <version> dist` then publishes them with the same checks.

To try release code on the phone without the release key, build it with `build_release.sh`, package it with `scripts/package_apk.sh dev build-release out.apk --strip`, and sign that with `debug.keystore`.

## Manual Build & Package Sequence (for reference)

Run all from project root inside Termux.

```bash
# 1. Compile shaders to assets/shaders/  (standalone; NOT wired into CMake)
./scripts/compile_shaders.sh

# 2. Configure — ALWAYS use ndk-build/ as the source dir, NOT the root CMakeLists.txt
cmake -S ndk-build -B build \
  -DCMAKE_TOOLCHAIN_FILE=~/AI/arm64-ndk/arm64-android.toolchain.cmake \
  -DCMAKE_BUILD_TYPE=Debug -G Ninja

# 3. Build .so (with -Wl,-z,max-page-size=16384)
ninja -C build          # → build/libmobilecad.so

# 4. Package the dev variant: libc++_shared.so, classes.dex, manifest, assets, alignment (unsigned)
bash scripts/package_apk.sh dev build mobilecad-dev.apk

# 5. Sign
apksigner sign --ks debug.keystore --ks-pass pass:android --key-pass pass:android \
  --ks-key-alias androiddebugkey mobilecad-dev.apk
apksigner verify mobilecad-dev.apk

# 6. Install + launch
adb install -r mobilecad-dev.apk
adb shell "am force-stop com.mobilecad.dev; am start -n com.mobilecad.dev/com.mobilecad.MainActivity"

# 7. Verify
adb logcat -v threadtime | grep MobileCAD:
```

Key logcat milestones (in order):
- `android_main ENTERED` — NDK lifecycle working
- `CADApp::init: starting` → `CADApp::init: done` — Vulkan init complete
- `onWindowResized ENTRY` — swapchain rebuild triggered (fires on initial window creation too)
- Clean interactive frame loops without per-frame log spam
- Final: `android_main EXITING` — clean shutdown

## Critical quirks (these are easy to get wrong)

**`ndk-build/CMakeLists.txt` is the only correct CMake entry point.** The root `CMakeLists.txt` only defines a `compile_shaders` shim target. Gradle was completely purged; `ndk-build/` is the sole native build configuration.

**`android_main` signature must be exact** — Use `extern "C" __attribute__((visibility("default")))` on the symbol (`src/main.cpp`). Missing either → installs and launches but never calls your code (black screen, no logcat output).

**NDK r26 removed `pendingCommand` / `android_app_clear_pending_cmd`.** The event loop must use `ALooper_pollOnce()` + `source->process(state, source)` (`src/main.cpp`).

**`android:hasCode="false"` kills the process before `android_main` fires.** On Android 14/15 the zygote never spawns. The `ndk-build/AndroidManifest.xml` uses `hasCode="true"`, and a real `classes.dex` exists in the APK (generated from stubs).

**`cleanupSwapchain()` must be called before `m_vkContext.reset()`.** `cleanupSwapchain()` reaches `m_vkContext->getDevice()` — resetting context first is a null-pointer dereference. Order must be: `vkDeviceWaitIdle()` → `cleanupSwapchain()` → `m_swapchain.reset()` → `m_vkContext.reset()` (`CADApp.cpp`).

**`-lgcc` is absent from the NDK sysroot.** Built into `ndk-build/CMakeLists.txt`: `-rtlib=compiler-rt`, `-unwindlib=libunwind`, `-resource-dir`, and `-L` paths for Clang 17 builtins and libunwind.

**Shader compilation is a separate step.** `ndk-build/CMakeLists.txt` has no shader target. Run `./scripts/compile_shaders.sh` or `./scripts/build_apk.sh`; output lands in `shaders/compiled/` and is bundled from `assets/shaders/`.

**Slang submodule must be initialised first** — `vk_video` headers (AV1, VP9) are copied from `external/slang/build/_deps/vulkan_headers-src/include/vk_video/` by `ndk-build/CMakeLists.txt`. Run `git submodule update --init --recursive` in `external/slang/` before configure.

**`aapt2 link -A` does not bundle `.so` files.** Add `lib/arm64-v8a/` after `aapt2 link` with `zip -0 -ur` (uncompressed for 16 KB mmap alignment). Must include both `libmobilecad.so` and `libc++_shared.so`.

## Source layout

```
src/
├── main.cpp                                  # NDK entry — android_main, lifecycle/session/autosave, BACK key, event loop
├── platform/
│   ├── AndroidInsets.{h,cpp}                 # System-bar + cutout insets via JNI (retried until the view is attached)
│   ├── FilePicker.{h,cpp}                    # "Open file...": document picker via java/com/mobilecad/MainActivity.java
│   ├── WebPage.{h,cpp}                       # "Open the guide" in Help: opens the browser via MainActivity.java
│   └── TouchRouter.{h,cpp}                   # Per-gesture touch ownership (ImGui vs 3D canvas), CANCEL/POINTER_UP
├── app/
│   ├── CADApp.h                              # CADApp class (all members)
│   ├── CADApp.cpp                            # Core: ctor/dtor, init, cleanup, undo/redo history, session export/import, autosave
│   ├── CADAppRender.cpp                      # Vulkan setup (swapchain, render pass, pipelines), drawFrame, recordCommandBuffer, resize
│   ├── CADAppScene.cpp                       # Geometry rebuilds, materials, sketch points, wall chain
│   ├── CADAppTools.cpp                       # Worker thread jobs, "Working...", Subtract and Union
│   ├── BackgroundJob.h                       # One modelling step on its own thread
│   ├── CADAppIO.cpp                          # .mcad/.mcadx save/load, safe file writing
│   ├── CADAppExport.cpp                      # STL/OBJ/STEP/DXF export, ask before replacing or save beside
│   ├── CADAppView.cpp                        # Fit, view directions, eased camera moves
│   ├── CADAppInput.cpp                       # onTouchEvent: per-action handlers + per-mode tap dispatch
│   └── CADAppInternal.h                      # LOG macros + declarations shared by the CADApp .cpp files
├── scene/
│   ├── SceneTypes.h                          # PrimitiveParams, SceneObject, HistoryState, SessionState, ...
│   ├── PartBuilder.{h,cpp}                   # Part values -> mesh; solids with materials (worker and tests)
│   ├── Floorplan.h                           # Plan outline, layer and door swing, shared by the overlay and DXF
│   └── BimRules.{h,cpp}                      # BIM limits and opening placement, shared by the UI and rebuilds
├── ui/
│   ├── UiTheme.h                             # Every UI colour by name, applied by applyUiScale()
│   ├── UiIcons.h                             # Icons of assets/fonts/MaterialIcons-Regular.ttf (text labels without it)
│   ├── UiWidgets.{h,cpp}                     # app::ui layout helpers (wrapping checkboxes/combos/buttons, button rows, sub-tabs)
│   ├── UiControls.cpp                        # Steppers, numeric/int/Vec3 controls, numpad targets
│   ├── UiStyle.cpp                           # ImGui init, fonts, dp scale, UI prefs, safe area, window clamp, drag-scroll
│   ├── Shell.cpp                             # renderImGui: top bar, view buttons, tab bar, sheet, BACK order, view shift
│   ├── ModeBar.cpp                           # setMode() and the bar shown during sketch, wall chain, measure, choose a face
│   ├── TabParts.cpp                          # Part list, selection, Subtract/Union
│   ├── TabAdd.cpp                            # Shapes | Building | Sketch
│   ├── TabEdit.cpp                           # Size | Position | Material | Tools of the selected part
│   ├── TabView.cpp                           # Camera, measure, layers, VSync, UI size, statistics
│   ├── TabFile.cpp                           # Name, save, open, export, scanner, Help, Exit
│   ├── PanelBim.cpp                          # BIM inspector (wall, door, window, stair, roof), shown in Edit > Size
│   ├── PanelShape.cpp                        # "Make a part": Extrude, Revolve, Sweep, Loft, and their Edit > Size
│   ├── PanelTools.cpp                        # Edit > Tools: Pattern, Mirror, Hollow, Slice and their previews
│   ├── PopupImport.cpp                       # STL/OBJ import: unit, size, centre
│   ├── PanelHelp.cpp                         # Help
│   ├── Popups.cpp                            # Numpad, file-name keyboard, exit flow
│   └── Overlays.cpp                          # Compass, caliper and blueprint overlays
├── io/                                       # SceneSerializer (.mcad), ArchFormat (.mcadx), exporters, importer
├── geometry/
│   ├── ModelOps.{h,cpp}                      # General tools on solids. No Android, Vulkan or ImGui
│   └── Primitives.h                          # Mesh/manifold builders
├── rendering/
│   ├── VulkanContext.{h,cpp}                 # VkInstance, device, surface, command pool, sync ring (2 frames, kMaxFrames=2)
│   ├── Swapchain.{h,cpp}                     # VkSwapchainKHR & D32_SFLOAT depth buffer (recreated on resize)
│   ├── Pipeline.{h,cpp}                      # SPIR-V module loading from APK assets or fallback filesystem
│   ├── Camera.h                              # Spherical Arcball camera (orbit/pan/zoom, multi-touch & S-Pen)
│   ├── ViewFit.h                             # fitCamera(): camera that shows a set of points inside a screen window
│   └── shaders/*.slang                        # Slang shader sources (simple.vert.slang, simple.frag.slang)
└── utils/math/{Vec3,Mat4}.h                  # Custom 3D vector & matrix math (Vulkan right-handed NDC, reversed depth)

ndk-build/
├── CMakeLists.txt                            # Primary CMake entry (vk_video copy, compiler-rt flags, 16KB alignment)
├── AndroidManifest.xml                       # Canonical APK manifest (hasCode=true, Vulkan 1.3/1.4)
└── res/                                      # App icon: adaptive + themed. Colours per variant: scripts/package_apk.sh
tests/                                        # Laptop tests (run.sh), and ui_probe.cpp for phone tests
assets/shaders/*.spv                           # Bundled at package time
scripts/build_apk.sh                          # Automated one-step build & package & install script
```

## Code conventions

- **Language / flags**: C++20, `-Wall -Wextra -Wpedantic`
- **Style**: Allman braces, 4-space indent, left pointer alignment (`int* p`)
- **Namespaces**: `app::`, `rendering::`, `utils::`
- **Naming**: `PascalCase` types/files, `camelCase` locals/members, `snake_case` free functions, `m_` prefix on members
- **Ownership**: `std::unique_ptr` everywhere; Vulkan handles are raw `Vk*` managed by RAII classes; copy/move deleted on RAII types
- **Sync ring**: 2 frames max — `m_waitSemaphores[2]`, `m_signalSemaphores[2]`, `m_fences[2]`, `m_cmdBuffers` (vector) — `kMaxFrames = 2` in VulkanContext.h
- **Re-format before editing**: `clang-format -i src/**/*.cpp src/**/*.h` (`.clang-format`: Google / Allman / 4-space / left pointer / 100-col / sorted includes)

## Scripts reference

| Script | What it does |
|--------|-------------|
| `tests/run.sh` | Laptop tests of the geometry and file formats |
| `scripts/build_apk.sh` | Termux: dev app, automated end-to-end build, 16 KB realignment, packaging, signing, and auto-install |
| `scripts/build_laptop.sh` | The same on the x86_64 laptop (`--install` to install and launch) |
| `scripts/release.sh` | Owner only: `--setup-github`, or the laptop fallback that writes `dist/` |
| `scripts/sign_release.sh` | Signs a release APK and checks a signed one (used by `release.sh` and GitHub) |
| `scripts/publish_release.sh` | Checks that a version can be released (`--check`), or publishes it (owner and GitHub only) |
| `scripts/ci_setup.sh` | GitHub only: installs the Android tools |
| `scripts/build_release.sh` | Builds and checks the unsigned release variant (used by `release.sh` and GitHub) |
| `scripts/package_apk.sh` | Packages a built library as the dev or release variant, aligned and unsigned |
| `scripts/compile_shaders.sh` | Runs `slangc` over `src/rendering/shaders/*.slang` → `shaders/compiled/*.spv` & `assets/shaders/` |
| `scripts/build_slang.sh` | Builds Slang from source (interactive, prompts for Enter key) |
| `scripts/setup_android.sh` | Termux native package install (clang, cmake, ninja, openjdk-17, aapt2, zipalign, apksigner, android-tools) |

## Related docs
- `CLAUDE.md` — Architecture overview, NDK lifecycle, Vulkan object lifetimes, C++ Core Guidelines
- `BUILD_FIXES.md` — Root-cause history of every build issue encountered (22 numbered sections)
- `MOBILECAD_CONTEXT.md` — Session context, verified state, git log

> `AGENTS.md` covers the how-to-build facts agents actually miss. Architecture details, testing status, and deeper build diagnostics live in the linked files.

## Slow modelling steps

- Anything that can take longer than a frame or two goes through `CADApp::startJob()`: `work` runs on the worker with copies and returns finished parts or an error; `apply` runs on the main thread after the GPU buffers exist. Only then is the undo state saved, so the scene is always the old one or the finished one.
- A new `MeshBuffer` member of `CADApp` must be reset in `CADApp::dropMeshes()`. Otherwise it is freed on the next window's device, and the app crashes after Home and back.
- `work` must not touch `CADApp`, Vulkan or ImGui. Pass its `ops::Context` on, or Cancel can't stop it.
- Get a part's solid from `worldSolid(part)` or `getWorldManifold()`, never from `localManifold`: after Undo and loading, that is empty. An empty result means that the mesh isn't closed.

## Laptop tests

`bash tests/run.sh` builds and runs all of them in about 2 minutes: geometry results, 5,000 random inputs, and both file formats with every older version. Run it after changing `geometry/`, `scene/` or `io/`.

## Phone tests

- To tap controls by name, build with `MOBILECAD_UI_PROBE=ON` into its own folder (`build-probe`). See `tests/ui_probe.cpp`. Finish with the normal build on the phone.

- MobileCAD on screen means a test is running. The owner relies on this, so never leave it there. The end-of-batch buzz is one long for a pass, three short for a problem.
- Anything that puts MobileCAD or another app on screen runs through `scripts/on_phone.sh`. Put a whole test (launch, taps, screenshots, logcat) in one command or temporary script, not one `adb` call at a time.
- A test that needs a popup to stay open must fit in one batch, because each batch ends back in Termux. The scene survives the switch.
- Before a group of taps, check that MobileCAD is the focused app. If it isn't, stop the batch with an error, because the taps would land in another app.
- A notification banner covers the top bar for a few seconds, and a tap on it opens somebody's private message. Before
  every tap or swipe in the top 700 px, check that the `NotificationShade` window says `isReadyForDisplay()=false`
  (`dumpsys window windows`), and wait if it doesn't.
- When another app or a call comes to the front, end the command with code 75: `on_phone.sh` then leaves the screen as
  it is. `on_phone.sh` itself waits until `scripts/wait_rest.sh`
  says "at rest" (a minute without activity or a call), doesn't start on a locked phone, and stops with code 75 when
  somebody touches the phone. Installing with adb counts as a batch too.
- Never ask the owner anything, wait for approval, or report while MobileCAD is on screen.
- A batch that timed out or stopped with an error is not a pass. Say so in the report.

## Automated On-Device Debugging, UI Interaction & Visual Verification Playbook

### 1. Wireless ADB Connection & Lifecycle Management
- **Device & Port Discovery**: Ports on Android Wi-Fi debugging rotate dynamically upon toggle. Never hardcode ports; verify connection via:
  ```bash
  adb devices
  # If offline or unattached:
  adb connect 192.168.0.131:<PORT>
  ```
- **Launching MobileCAD**:
  ```bash
  adb shell "am force-stop com.mobilecad.dev; am start -n com.mobilecad.dev/com.mobilecad.MainActivity"
  ```
- **Stopping MobileCAD**:
  ```bash
  adb shell "am force-stop com.mobilecad.dev"
  ```

### 2. Real-Time Diagnostics & Logcat Tracing
- Monitor engine status and touch events without spam:
  ```bash
  adb logcat -v threadtime | grep MobileCAD:
  # Or filter directly:
  adb logcat -s MobileCAD:V
  ```
- **Key Milestones to verify**:
  1. `android_main ENTERED` — NativeActivity runtime alive.
  2. `CADApp::init: starting` -> `CADApp::init: done` — Vulkan context, swapchain, pipeline, and buffers loaded.
  3. `onWindowResized ENTRY` — Swapchain initialized or dynamically resized.
  4. Stable 120 FPS frame cadence reported in ImGui stats without stutter or frame drops.
  5. `android_main EXITING` — Orderly teardown reversed via RAII.

### 3. Safe Touch & UI Input Automation
- **Status Bar Clearance**: The Android notification/status bar intercepts touches at $y < 110\text{px}$. All ImGui windows and collapsed unhide buttons are pinned to $y \ge 110.0\text{f}$.
- **OneUI System Gesture Clearance**: Swipes or taps too close to screen edges ($x < 60$ or $x > 900$ on 1080p display) trigger Samsung OneUI "Back" or "Edge Panel" gestures. Keep automated tap coordinates within safe central bounds:
  - Safe UI interaction & tapping: $x \in [200, 600]$, $y \in [200, 1500]$.
- **Simulating Tap**:
  ```bash
  adb shell input tap 400 300
  ```
- **Simulating Camera Arcball Orbit / Pan**:
  ```bash
  adb shell input swipe 500 800 300 600 250
  ```
- **Simulating Clean App Exit**:
  ```bash
  adb shell input keyevent 4
  ```

### 4. Lossless Framebuffer Visual Verification
- Take screenshots directly from the hardware compositor:
  ```bash
  adb exec-out screencap -p > screen.png
  ```
- Use screenshots to visually verify UI visibility, button alignments, PBR specular highlights, and geometry without guesswork.

### 5. Vulkan, Shader & Memory Invariants
- **Push Constants std430 Limit**: Vulkan standard guarantees at least 128 bytes of push constants. Passing MVP (64B) + 3 rows of Normal Matrix (48B) + PBR parameters (16B) consumes exactly 128B. View-space position is reconstructed from clip-space coordinates `float3(clipPos.x * 0.25, -clipPos.y * 0.45, -clipPos.w)` in `simple.vert.slang` to preserve push constant capacity.
- **Vertex Layout (48 bytes)**: Location 0 = `position` (`R32G32B32_SFLOAT`, 12B), Location 1 = `normal` (`R32G32B32_SFLOAT`, 12B), Location 2 = `color` (`R32G32B32_SFLOAT`, 12B), Location 3 = `pbr` (`R32G32B32_SFLOAT`, 12B: `{metallic, roughness, surfaceId}`).
- **CSG Crease Normals**: Mesh builders and boolean operations (`fromManifold`) cluster surfaces with normal threshold $> 0.82f$ ($35^\circ$) and split vertex normals along sharp crease edges ($\mathbf{n}_1 \cdot \mathbf{n}_2 \le 0.707f$). Solid triangle vertices are guaranteed non-zero unit normals to avoid triggering unlit wireframe rendering paths in the fragment shader.
- **16 KB ELF Alignment**: Native binaries and shared libraries must be compiled with `-Wl,-z,max-page-size=16384` and zip-aligned with `zipalign -P 16 4` for Android 15 compatibility.
