# HANDOFF.md: where the work stands

Read this first when picking up MobileCAD, then `AGENTS.md` for build, signing and code rules.
This file holds only what those don't: current state, next tasks, decisions and traps.

**Git wins over this file.** Before acting, run `git fetch origin`, `git status -sb` and
`git log --oneline -10`. If they disagree with "Now", trust git and correct this file.

**Before you stop, update "Now" and "Next tasks"** and commit the change with your work. Replace old
status, don't append a diary; finished work belongs in commit messages. When a task is finished, delete its spec below and add a row to "Done".

---

## Now

_Last updated: 2026-12-24 18:05 (Africa/Lagos)._

**Task F (safety fixes) is finished.** Nine commits, `ac3f6d4` to `0dee4d6`; that code is on the phone.
All device checks passed. The Vulkan validation layer wasn't available on the phone or laptop, so the
stress test ran without it. Evidence: `~/MobileCAD-shots/F/` on the laptop.

- Termux still needs `git pull --ff-only origin main`.
- Task H is in progress (see below).

**Waiting on the owner:** `my_cad_project.mcad` is back in the phone's Download folder (sha256
`37e9d653...`), but **the app can't open it**, most likely because Android only lets it read Download files
it created itself and this one was copied in over adb. The backup is still at
`~/MobileCAD-shots/E/g/backup_my_cad_project.mcad`. A copy in the app's own `files/` folder should load,
because "Load Workspace" falls back to it (not tried). Ask first.

---

## Next tasks, in order

### H. Speed, resize, safe loading and a file picker (in progress)
The owner asked for this on 24 Dec. One commit per item, in this order.
1. **Speed:** build our code and Manifold with `-O2` in the Debug build. Target: a Door Wall step under
   10 ms (34 ms before). `build_laptop.sh` runs 2 compile jobs by default (`MOBILECAD_JOBS`).
2. **Resize:** `drawFrame()` recreates the swapchain when the surface size differs from it.
3. **Loading:** every user load asks before dropping unsaved work, clears undo/redo, tries the newer of
   the Download and internal copies first, and says when a file can't be read.
4. **Small fixes:** "Default (Multi-Face)" restores the face colours at once; CSG Op undo works.
5. **"Open file..."** opens Android's document picker through `com.mobilecad.MainActivity`, so files the
   app didn't create can be loaded. No storage permission.

### D2. More intuitive UI
Toolbar for common actions; an inspector showing only the selected part's settings; a consistent theme;
the tight "Close Guide" button in Help. Agree the layout with the owner before building.

### G. Release signing
`.github/workflows/release.yml` generates a new key on every run, so releases can't update in place. Use
one key stored as a GitHub secret, and drop `debuggable="true"` from release builds. Blocked on the
owner: clear the GitHub Actions billing lock and create the secret.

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

---

## Decisions to keep

- **Exit vs leave:** only an explicit Exit clears the workspace. Home and Recents always keep it.
- **BIM limits live in one place,** `scene/BimRules.{h,cpp}`. The UI and rebuilds both use them. Don't
  put limits in panels.
- **Stair comfort range is a soft warning,** not enforced. Building codes vary by country.
- **BIM parts have no CSG or primitive switch;** those silently broke their dimensions.
- **File formats:** bump the version, append new fields, and keep every older version loading.
- **UI lengths** go through `dp()` or text size, never raw pixels. Touch targets are at least 44 dp.
- **Numpad and control callbacks** resolve their target when applied. Never store pointers to locals or
  into `m_objects`.

## Traps

- **Protect the owner's files.** Never save tests as `my_cad_project`. Set the file name to `e_test`
  first and delete `e_test.*` afterwards.
- `adb install -r` kills the app without autosaving. Press HOME first (`build_laptop.sh --install` does).
- Build with `ninja -j2 -C build` before `build_laptop.sh`: 8 parallel compilers ran the 7 GB laptop out of
  memory.
- `wm size` tests shrink the saved menu window. Back up `files/imgui.ini` and restore it afterwards.
- Never uninstall the app and never generate a new debug key: either one can cost the app's saved data.
- Don't edit `external/`; it is fetched and pinned.
- Hit-test ImGui windows with `NoMouseInputs`, not `NoInputs`: the latter includes the `NoNav` bits, which
  is what made the "Open CAD Menu" button untappable.
- Every `ImGui::Begin` needs an `End`, whatever it returns. Popups render at the end of `renderImGui()`,
  not inside another window.
- Run clang-format before `git add` and check its exit status separately.
- Make small edits and re-read the function afterwards; `CADApp.cpp` was once corrupted by a bad edit.
- Only one agent should edit this checkout at a time. If `git status` shows changes you didn't make, stop
  and ask.

## Testing on the phone

- Galaxy S23 Ultra over USB: `adb devices`, then `adb -s <serial>`. In Termux it uses wireless debugging.
- Laptop: `bash scripts/build_laptop.sh --install`. Termux: `bash scripts/build_apk.sh`.
- Fake a system cancel: `adb shell input motionevent DOWN|MOVE|CANCEL x y`. Pinch can't be injected.
- Simulate the OS killing the app: HOME, then `adb shell am kill com.mobilecad`, then relaunch.
- Laptop only, outside the repo, in `~/MobileCAD-shots/`: one screenshot folder per task, and `tools/`
  with `mcad_dump.py` (prints any `.mcad`/`.mcadx`), `imgdiff.py` and `dev.sh` (tap helpers).

## Working with the owner

- Finish the approved task, then report: files changed, check results, and what wasn't verified.
- For anything outside the task's scope, report it rather than fixing it silently.
- When writing a prompt for another agent, settle open decisions first, then give one complete prompt.
  Point to this file instead of repeating the history.
