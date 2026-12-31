# HANDOFF.md: where the work stands

Read this first when picking up MobileCAD, then `AGENTS.md` for build, signing and code rules.
This file holds only what those don't: current state, next tasks, decisions and traps.

**Git wins over this file.** Before acting, run `git fetch origin`, `git status -sb` and
`git log --oneline -10`. If they disagree with "Now", trust git and correct this file.

**Before you stop, update "Now" and "Next tasks"** and commit the change with your work. Replace old
status, don't append a diary; finished work belongs in commit messages. When a task is finished, delete its spec below and add a row to "Done".

---

## Now

_Last updated: 2026-12-31 (Africa/Lagos)._

**Version 1.4.0 "General tools" is published** (tag `v1.4.0`, version code 6). The laptop tests pass.

**In progress on branch `guide`: the illustrated beginner's guide** (`docs/guide`, plus "Open the guide" in Help, which
ships with the next release). Lessons 1 and 2 are written and were followed on the phone. The owner now tries them;
lessons 3 to 8 (vase, bolt, fan, gear, house, city block) follow when they say "continue". Don't merge or release
before the owner says so. After that, the roadmap continues with 1.5.0 Build scripts.

On the phone, the gear, fan, bolt, spring, mug, vase and city block were built by tapping, and saving,
undo, redo and reopening gave identical files. Cancel, BACK and Home during "Working...", all the new tools, importing,
the largest UI size, a 1 cm part beside a 50 m plate, the 184,452-triangle scene (120 fps) and .mcadx were checked too.
The view moves by itself only when an edit takes the part out of it (`rendering/PartWatch.h`), never because the camera
moved. Importing an STL (mm) and an OBJ ("Centre it" off) through "Open file..." works. Hollow takes parts of up to 3,500
triangles, about 10 s for the slowest, and Cancel stops it within 0.3 s. Not checked on the phone: a real pinch (adb
can't make one) and the Termux build.

- Release certificate SHA-256, the same for every release (`scripts/release_cert.sha256`):
  `b827c57a490d2923a4191472b2fcf4c3b6d3dd46b0783eaa14613b64a9c9dc0d`
- The menu window is gone: top bar, tab bar, sheet and mode bar (`ui/Shell.cpp`, `ui/ModeBar.cpp`,
  `ui/Tab*.cpp`). Every colour comes from `ui/UiTheme.h`.
- **Development uses the dev app** `com.mobilecad.dev` ("MobileCAD Dev"), beside the owner's own
  `com.mobilecad`. Its launcher component is `com.mobilecad.dev/com.mobilecad.MainActivity`. Variants: `AGENTS.md`.
- `scripts/build_apk.sh` works in Termux with the dev variant.
- GitHub Actions works again: the billing lock is gone, and the release build passes there.

---

## Next tasks, in order

### Roadmap
**Principle: MobileCAD is for building anything.** Prefer general tools that combine. A narrow tool is only an option
inside a general one.

- **1.5.0 Build scripts:** a readable list of steps with named values, played on screen step by step, each a normal
  undoable action. An agent can build a large model live, and changing one value rebuilds it.
  - **The lessons in `docs/guide` become build scripts**, played inside the app. So each numbered step is one action on
    one control with one value, and starts with one of these forms (more text may follow the first sentence):
    `Tap **X**` (+ "in the bottom bar", "in the top bar", "beside the compass", "beside **Part_1**"),
    `Tap the number beside **X**`, `Tap the box beside **Part_1**`, `Set **X** to **0.1**`,
    `Under **Position**, set **X** to **0.1**`, `In **X**, choose **Y**`, `Turn on **X**`, `Type **x**`,
    `Tap an empty place in the view`. A step whose control is out of view begins with "Scroll down". Steps are numbered through the whole lesson. Keep new lessons and changes to these forms; test a lesson by
    doing exactly what the text says from a new scene.
- **1.6.0 Free surfaces.**
  - Organic: smooth union, bend, and surface textures, with brain-like folds as one texture.
  - Terrain: from elevation files or greyscale height pictures; raise, lower, flatten and smooth by finger; colour by
    height; contour lines; cut and fill volume; OpenStreetMap buildings and roads; scenes several km across.
- **Later:** rounding any edge, sketches with locked dimensions, true curved surfaces in STEP.

### Switch the owner's phone to a signed release (owner only)
`com.mobilecad` there is signed with the debug key, so 1.3.0 and later can't update it. The owner saves their projects to
Download, uninstalls, installs the latest version from the release page and uses "Open file...". Agents never do this.

---

## Done

| Task | Result |
|---|---|
| Lifecycle | Scene survives app switching (memory) and process death (autosave) |
| Files | `.mcad` (v5) and `.mcadx` (v3) keep all values; older versions still load |
| Dependencies | Pinned in `scripts/deps.lock`; laptop and Termux share one debug key |
| B. Touch input | One owner per gesture (menu or canvas), system CANCEL handled, drag-to-scroll |
| Exit flow | Save or discard, then a fresh workspace next launch |
| C. UI scaling | Density-based `dp()`, Roboto font, real safe-area insets, UI size setting |
| D1. Code split | `CADApp.cpp` went from 7,161 to ~440 lines; layout is in `AGENTS.md` |
| E. BIM editing | Per-type inspector, opening offsets, limits in `scene/BimRules`, confirm before baking |
| F. Safety fixes | Atomic saves, no fence freeze, retired GPU buffers, Duplicate keeps materials, ask before replacing a file |
| H. Speed and loading | Debug at `-O2` (Door Wall step 34 ms to 8 ms), swapchain follows the surface, loads ask first and clear undo, "Open file..." picker |
| D2. New interface | Top bar, tabs, sheet and mode bar replace the menu window; the model stays in view; floorplan and DXF fixes |
| Signing on GitHub | `Release` workflow, `release` environment, shared signing and publishing scripts, `--setup-github` |
| G. Release setup | Dev and release variants, Android 14 minimum, one version file, save beside files the app can't replace, `release.sh` |
| I. Fit, undo, exports | Fit button and fitted views, 100 m scenes, positions to 50 m, one undo step per colour drag, exports ask and never damage the old file, project name survives Android closing the app |
| General tools (1.4.0) | Twist, taper, Sweep, Loft; Pattern, Mirror, Hollow, Slice; worker thread with Cancel; 1 cm to 50 m; import at true size; laptop tests |
| App icon (1.3.1) | Adaptive icon with a themed layer, own colours for dev and release, release check refuses an APK without one |

---

## Decisions to keep

- **1 unit = 1 metre,** and the scene ends 50 m from its centre (1.4.0).
- **Shape or solid:** Extrude, Revolve, Sweep and Loft stay editable. Pattern as one part, Mirror, Hollow, Slice, Subtract
  and Union give a combined solid.
- **Geometry stays testable:** `geometry/ModelOps` and `scene/PartBuilder` have no Android, Vulkan or ImGui calls.
- **`ShapeParams::forEachField()` is the only list of the shape values in the file formats.** Append at its end and bump
  both versions.
- **File limits live in `io/SceneLimits.h`** and are checked when saving and loading.
- **Two variants, one manifest.** `scripts/package_apk.sh` sets package, label, debuggable flag, version and SDK
  levels. The version is defined only in `scripts/version.env`.
- **Releases are signed on GitHub** (owner's decision, 2026-12-25; it replaces signing on the laptop). The key is a
  secret of the `release` environment, which needs the owner's approval, and is the same for every release:
  `scripts/release_cert.sha256` pins its certificate. `scripts/release.sh` on the laptop is the fallback.
- **Who starts a release** (owner's decision, 2026-12-26): an agent may start the `Release` workflow with a version
  only after the owner says "release <that version>" in that conversation. It never approves a run.
- **The app icon's design is final.** Don't change the shapes or colours.
  - Files: `ic_launcher.xml` (in `ndk-build/res/mipmap-anydpi-v26/`), `ic_launcher_foreground.xml` and
    `ic_launcher_monochrome.xml` (the themed layer; both in `ndk-build/res/drawable/`), and `docs/icon.svg` (README).
  - Colours, set per variant in `scripts/package_apk.sh`:

    | | background | top | left | right | inside |
    |---|---|---|---|---|---|
    | release | `#1D4ED8` | `#6C99FB` | `#FFFFFF` | `#BCD2FF` | `#0F2C7A` |
    | dev | `#2A2D34` | `#F2B84B` | `#FFFFFF` | `#C9CDD6` | `#14161A` |
- **Files the app can't replace** (another app's, or from before a reinstall) are never asked about: saves go
  to `<name>_2` and keep that name, exports go to `<name>_2` without renaming the project.
- **Exit vs leave:** only an explicit Exit clears the workspace. Home and Recents always keep it.
- **BIM limits live in one place,** `scene/BimRules.{h,cpp}`. The UI and rebuilds both use them. Don't
  put limits in panels.
- **Stair comfort range is a soft warning,** not enforced. Building codes vary by country.
- **BIM parts have no CSG or primitive switch;** those silently broke their dimensions.
- **Picked files are temporary copies.** They are never remembered as the project file, so Save asks first.
- **File formats:** bump the version, append new fields, and keep every older version loading.
- **UI lengths** go through `dp()` or text size, never raw pixels. Touch targets are at least 44 dp.
- **One mode at a time.** Sketch, wall chain, measure and choose-a-face are one `ToolMode`; change it only
  through `CADApp::setMode()`.
- **The view shift never enters the GPU matrix or a file.** The shader derives lighting from clip
  coordinates, so the viewport moves instead. Picking and overlays use `screenMatrix()`.
- **Reversed depth:** 1 at the near plane, 0 at the far plane, compare `GREATER_OR_EQUAL`, clear to 0. It keeps
  small parts steady in a 100 m scene; don't switch it back.
- **Camera moves happen in `updateCamera()`,** before the overlays are drawn, so picture, overlays and
  taps always use the same camera.
- **The project name record** (`files/autosave.mcad.name`) is optional: a missing or damaged one is ignored
  and the scene still loads. An explicit Exit removes it.
- **Accent colour** only for the main action, the active tab and the selected row; danger only for Delete,
  Discard and Exit.
- **Numpad and control callbacks** resolve their target when applied. Never store pointers to locals or
  into `m_objects`.

## Traps

- **Protect the owner's files.** Never save tests as `my_cad_project`. Set the file name to `e_test`
  first, read it on screen before every save, and delete `e_test.*` afterwards.
- Java code: no anonymous or inner classes, use named static nested ones. javac 21 plus the d8 in build-tools 34 crashes on them.
- **Device tests need the phone to themselves.** Test input once went into another app's chat. Check that
  MobileCAD or its picker is in front before every tap or typed text, and clear text fields before typing.
  Check `mCurrentFocus` too: the notification shade doesn't change `topResumed`, and a test tap once moved
  the owner's brightness slider in it.
- `adb install -r` kills the app without autosaving. Press HOME first (`build_laptop.sh --install` does).
- `build_laptop.sh` runs 2 compile jobs (`MOBILECAD_JOBS`): 8 ran the 7 GB laptop out of memory.
- **Never test on `com.mobilecad`,** clear its data or uninstall it: the owner uses it.
  `~/MobileCAD-shots/tools/d.sh` refuses adb commands that name it.
- Never generate a new debug key: the dev app could then only be updated by uninstalling it.
- Don't edit `external/`; it is fetched and pinned.
- Hit-test ImGui windows with `NoMouseInputs`, not `NoInputs`: the latter includes the `NoNav` bits, which
  once made a button untappable.
- Every `ImGui::Begin` needs an `End`, whatever it returns. Popups render at the end of `renderImGui()`,
  not inside another window.
- Run clang-format before `git add` and check its exit status separately.
- Make small edits and re-read the function afterwards; `CADApp.cpp` was once corrupted by a bad edit.
- Only one agent should edit this checkout at a time. If `git status` shows changes you didn't make, stop
  and ask.

## Testing on the phone

- Run anything that puts an app on screen through `scripts/on_phone.sh` so Termux always comes back to the front (see "Phone tests" in `AGENTS.md`).
- Galaxy S23 Ultra over USB: `adb devices`, then `adb -s <serial>`. In Termux it uses wireless debugging.
- Laptop: `bash scripts/build_laptop.sh --install`. Termux: `bash scripts/build_apk.sh`.
- Fake a system cancel: `adb shell input motionevent DOWN|MOVE|CANCEL x y`. Pinch can't be injected.
- Simulate the OS killing the app: HOME, then `adb shell am kill com.mobilecad.dev`, then relaunch.
- Laptop only, outside the repo, in `~/MobileCAD-shots/`: one screenshot folder per task, and `tools/`
  with `mcad_dump.py` (prints any `.mcad`/`.mcadx`), `imgdiff.py` and `dev.sh` (tap helpers).

## Working with the owner

- Finish the approved task, then report: files changed, check results, and what wasn't verified.
- For anything outside the task's scope, report it rather than fixing it silently.
- When writing a prompt for another agent, settle open decisions first, then give one complete prompt.
  Point to this file instead of repeating the history.
