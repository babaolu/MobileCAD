# HANDOFF.md: where the work stands

Read this first when picking up MobileCAD, then `AGENTS.md` for build, signing and code rules.
This file holds only what those don't: current state, next tasks, decisions and traps.

**Git wins over this file.** Before acting, run `git fetch origin`, `git status -sb` and
`git log --oneline -10`. If they disagree with "Now", trust git and correct this file.

**Before you stop, update "Now" and "Next tasks"** and commit the change with your work. Replace old
status, don't append a diary; finished work belongs in commit messages. When a task is finished, delete its spec below and add a row to "Done".

---

## Now

_Last updated: 2026-12-25 (Africa/Lagos)._

**Version 1.3.0 is ready to release and waits for the owner,** who runs `bash scripts/release.sh` in their own
terminal. See "Next tasks". Evidence for task G: `~/MobileCAD-shots/G/` on the laptop.

- The menu window is gone: top bar, tab bar, sheet and mode bar (`ui/Shell.cpp`, `ui/ModeBar.cpp`,
  `ui/Tab*.cpp`). Every colour comes from `ui/UiTheme.h`.
- **Development uses the dev app** `com.mobilecad.dev` ("MobileCAD Dev"), beside the owner's own
  `com.mobilecad`. Its launcher component is `com.mobilecad.dev/com.mobilecad.MainActivity`. Variants: `AGENTS.md`.
- `scripts/build_apk.sh` changed in task G and has not been run in Termux since. `release.yml` (now only a
  manual build check) has never been run on GitHub: the owner's Actions billing lock blocks it.

---

## Next tasks, in order

### Publish 1.3.0
1. **Owner:** run `bash scripts/release.sh` and enter the password there. Agents don't run it, ask for the
   password or create the key.
2. **When the owner says "publish":** check that `dist/` matches the current main commit (`commit=` in the
   APK's `assets/build_info.txt`), the version in `scripts/version.env` and its `.sha256`. Show the owner the
   certificate fingerprint and the release notes. Then tag `v1.3.0` and create the GitHub release with the
   APK and its `.sha256` using `gh`. A commit pushed after `release.sh` means it has to run again.
3. Record the certificate fingerprint here, so that every later release can be compared with it.
4. **The owner's phone:** `com.mobilecad` there is signed with the debug key, so 1.3.0 can't update it. They
   save to Download, uninstall, install 1.3.0 and use "Open file...". Only the owner does this.

---

## Done

| Task | Result |
|---|---|
| Lifecycle | Scene survives app switching (memory) and process death (autosave) |
| Files | `.mcad` v4 and `.mcadx` v2 keep all BIM values; older versions still load |
| Dependencies | Pinned in `scripts/deps.lock`; laptop and Termux share one debug key |
| B. Touch input | One owner per gesture (menu or canvas), system CANCEL handled, drag-to-scroll |
| Exit flow | Save or discard, then a fresh workspace next launch |
| C. UI scaling | Density-based `dp()`, Roboto font, real safe-area insets, UI size setting |
| D1. Code split | `CADApp.cpp` went from 7,161 to ~440 lines; layout is in `AGENTS.md` |
| E. BIM editing | Per-type inspector, opening offsets, limits in `scene/BimRules`, confirm before baking |
| F. Safety fixes | Atomic saves, no fence freeze, retired GPU buffers, Duplicate keeps materials, ask before replacing a file |
| H. Speed and loading | Debug at `-O2` (Door Wall step 34 ms to 8 ms), swapchain follows the surface, loads ask first and clear undo, "Open file..." picker |
| D2. New interface | Top bar, tabs, sheet and mode bar replace the menu window; the model stays in view; floorplan and DXF fixes |
| G. Release setup | Dev and release variants, Android 14 minimum, one version file, save beside files the app can't replace, `release.sh` |
| I. Fit, undo, exports | Fit button and fitted views, 100 m scenes, positions to 50 m, one undo step per colour drag, exports ask and never damage the old file, project name survives Android closing the app |

---

## Decisions to keep

- **Two variants, one manifest.** `scripts/package_apk.sh` sets package, label, debuggable flag, version and SDK
  levels. The version is defined only in `scripts/version.env`.
- **Releases are signed by the owner on the laptop,** never on GitHub, so that every release has the same key.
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
