# HANDOFF.md: where the work stands

Read this first when picking up MobileCAD, then `AGENTS.md` for build, signing and code rules.
This file holds only what those don't: current state, next tasks, decisions and traps.

**Git wins over this file.** Before acting, run `git fetch origin`, `git status -sb` and
`git log --oneline -10`. If they disagree with "Now", trust git and correct this file.

**Before you stop, update "Now" and "Next tasks"** and commit the change with your work. Replace old
status, don't append a diary; finished work belongs in commit messages. When a task is finished, delete its spec below and add a row to "Done".

---

## Now

_Last updated: 2026-12-24 17:09 (Africa/Lagos)._

**Task E (BIM editing) is finished and pushed.** `origin/main` and the laptop are at `0bd8270`; the same
code is on the phone. All device checks passed, including steppers on BIM, Transform and integer fields.
Evidence: `~/MobileCAD-shots/E/final/` on the laptop.

- Termux still needs `git pull --ff-only origin main`.
- `HANDOFF.md` and its pointers in `AGENTS.md` / `CLAUDE.md` are uncommitted. The owner asked for them:
  commit them first, as `docs: add HANDOFF.md`, then delete this bullet.
- Next: task F.

**Waiting on the owner:** `my_cad_project.*` is missing from the phone's Download folder (cause unknown;
it was gone before the 24 Dec testing). A backup of the `.mcad` (6 parts, sha256 `37e9d653...`) is at
`~/MobileCAD-shots/E/g/backup_my_cad_project.mcad`. Ask before copying it back.

---

## Next tasks, in order

### F. Safety fixes, then editing stutter (next)
The owner starts this task by asking for it. One commit per numbered item, in this order, each building with no new project warnings.
Items 1-3 were found by reading the code and have not been reproduced on the phone.

1. **A failed save destroys the old file.** `saveWorkspace()` and `saveMCADX()` (`CADAppIO.cpp`) call
   `std::remove()` on the existing file before writing the new one. Write to `<name>.tmp` beside it, then
   rename over the target, as `autosave()` does. On any failure keep the old file, remove the `.tmp`, and
   only then use the internal-storage fallback. The status text must say which path was really written.
2. **Possible permanent freeze.** `drawFrame()` (`CADAppRender.cpp`) resets the frame's fence, and if
   `vkAcquireNextImageKHR` then returns OUT_OF_DATE it returns without submitting. The next frame waits
   on that fence forever. Reset the fence only just before `vkQueueSubmit`. Treat SUBOPTIMAL on acquire
   as success (the image is acquired); the present path already recreates the swapchain. Both recreate
   paths in `drawFrame()` also need `vkDeviceWaitIdle` before `cleanupSwapchain()`.
3. **GPU buffers freed while in use, and the edit stall.** "Delete" (`PanelMain.cpp`) and the
   `m_sketchLineMesh.reset()` calls free buffers the previous frame may still be drawing. Elsewhere this is
   avoided with `vkDeviceWaitIdle`, which is the stall on every stepper step. One fix for both:
   - `MeshBuffer` destruction and move-assignment hand their Vulkan handles to a retire queue instead of
     destroying them, so every erase, clear and replace is covered.
   - Tag each entry with the serial of the last submitted frame. Record the serial per frame slot; after
     that slot's fence wait, free entries whose serial has completed. Don't assume the slot always
     advances: `drawFrame()` can return early.
   - Flush the queue after `vkDeviceWaitIdle` at teardown, before the device is destroyed. If
     `m_deviceLost`, make no Vulkan destroy calls, as `cleanup()` does now.
   - Then remove `vkDeviceWaitIdle` from the mesh rebuild, sketch, material, CSG, undo and load paths.
     Keep it for resize, VSync change, swapchain recreation and teardown.
   - Measure first: log the average and worst rebuild time and the live and retired buffer counts while
     holding a stepper for 5 s on a Door Wall, before and after. Remove the logging before committing.
4. **Double rebuild.** In `renderSelectedPartSection()`, controls given `onGeomChanged` rebuild, then
   `if (changed)` rebuilds again. Rebuild exactly once per change, including for controls that have no
   callback (CSG combo, primitive radios).
5. **Duplicate loses materials.** Also copy `materialPreset`, `materialColor`, `metallic`, `roughness`,
   `surfaceMaterials` and `selectedSurfaceId`. Preset 0 surfaces with custom metallic or roughness need
   the `applySurfaceMaterial()` step that `loadWorkspaceFile()` uses.
6. **Project name and overwriting.**
   - Split loading from naming: autosave restore must not rename the project (drop the `main.cpp`
     workaround). A user load of `.mcad` sets the name as now; make a user load of `.mcadx` do the same.
   - Remember the file last saved or loaded in this session, in `SessionState` too. Saving to that same
     path stays one tap. Saving over any other existing file asks "<file> already exists. Replace it?"
     [Replace] [Cancel], as a top-level popup. Applies to `.mcad` and `.mcadx`, not to mesh exports.
     The exit flow keeps its own dialog and must not ask twice.
7. **Hardcoded path.** Replace every `/data/data/com.mobilecad/files` in `src/` with the activity's
   `internalDataPath` (already passed in as `UiConfig::dataDir`).
8. **Cancelled touch counts as a tap.** In `releaseImGuiPointer()` (`TouchRouter.cpp`) move the pointer
   away before releasing the button.
9. **Docs.** `AGENTS.md`: `android_main` is no longer at `main.cpp:125`, `minSdk` doesn't match the
   manifest (29), and the source layout lacks `BimRules` and `PanelBim`. Remove the duplicated second half
   of `MOBILECAD_CONTEXT.md`. Don't rewrite anything else.

**Device checks** (screenshots in `~/MobileCAD-shots/F/`, file name `e_test` only):
- a. Save, change something, save again: one tap, no dialog. Rename to a second existing `e_test2`: the
  dialog appears; Cancel leaves the file's sha256 unchanged, Replace changes it. Repeat for `.mcadx`.
- b. Force a failed save (debug-only change, then revert): the old file is byte-identical and no `.tmp`
  is left behind.
- c. Toggle VSync, dark mode, and `wm size` (then reset it) several times: the app keeps drawing.
- d. Before and after timings from item 3. Retired buffers return to 0 when idle and don't grow.
- e. 30 fast cycles of add, step, delete and undo, plus sketch add and clear: no crash, same PID. If the
  Vulkan validation layer is available, run it here and report any error; if not, say so.
- f. Duplicate a part with a preset, one with custom metallic/roughness, and one with a single coloured
  face: each copy matches, also after save and load.
- g. After HOME and `am kill`, autosave restores the scene and the project isn't named "autosave".
- h. Cancel a touch on a stepper and on a normal button: nothing happens. A tap and a hold still work.
- i. Regression: undo/redo, Subtract and Union, Save & Exit, Discard & Exit, swipe over steppers.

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
