# MobileCAD 1.3.0

**Needs Android 14 or newer** on a 64-bit ARM phone or tablet with Vulkan.

## If you have an older version

Android can't update versions up to 1.2.0 to this one. Uninstalling the old version deletes everything saved inside the app, so save your work first:

1. In the old version, save your projects as `.mcad` or `.mcadx`, and check in a file manager that the files are in **Download**.
2. Uninstall the old version.
3. Install 1.3.0.
4. In the File tab, tap **Open file...** and choose your project from Download.

From 1.3.0 on, new versions install as normal updates.

## New in this version

- **New interface.** Undo, Redo and Save are always in the top bar. The tabs Parts, Add, Edit, View and File open a sheet over the lower part of the screen, so the model stays in view. Sketch, wall chain, measure and choose-a-face have their own bar with a Done button.
- **Fit.** One tap shows all parts. Iso, Top, Front, Right and Reset also fit. Scenes can be 100 m across, and parts can be placed up to 50 m from the centre.
- **Building parts** keep editable sizes: walls, doors, windows, stairs and roofs, with openings placed anywhere along the wall.
- **Safer files.** Saving and exporting ask before replacing a file, never damage the old one if something goes wrong, and save beside files the app can't replace. **Open file...** opens a project or mesh from anywhere on the phone.
- **Nothing lost.** The scene and project name come back after Android closes the app. Exit asks whether to save.
- **Undo** treats a colour drag as one step and also covers Solid/Cut and the wall chain.
- **Readable on any screen.** Text and buttons follow the screen density, with four UI sizes in View.

## Files

- `MobileCAD-arm64-v8a.apk`: the app
- `MobileCAD-arm64-v8a.apk.sha256`: its SHA-256, to check the download
