# MobileCAD 1.4.0

**Needs Android 14 or newer** on a 64-bit ARM phone or tablet with Vulkan.

## New in this version

**Make more from a sketch** (Add > Sketch). Every value stays editable in Edit > Size.

- **Extrude** can twist and taper, up to a point.
- **Sweep** carries a profile along your sketch or a helix: pipes, handles, roads, springs, screw threads.
- **Loft** blends one outline into another, such as a square into a circle.
- Points can be typed, and tapped points snap to 1 cm, 5 cm, 25 cm or 1 m.

**Change any part** with the new page Edit > Tools. Each tool shows a preview first.

- **Pattern** repeats a part in a line, grid or circle.
- **Mirror** makes a mirror image, joined or separate.
- **Hollow** leaves a wall of the thickness you set, with open ends if you like.
- **Slice** cuts a part in two along a flat plane.

**Sizes and files**

- Sizes go from 1 cm to 50 m, and the camera comes close enough for the smallest. Cylinders have a height, and 3 to 128 segments: 6 makes a hexagon.
- STL and OBJ files open at their true size: choose mm, cm, m or inches, or fit them to 3 m.
- Slow steps show "Working..." with Cancel, and never leave a half-finished scene.

**Fixed**

- Projects with a part of more than 4,096 surfaces could be saved but not opened. They open now.
- Subtract didn't work on a cylinder after Undo.

Projects saved in 1.4.0 can't be opened in older versions. Projects from every older version open in 1.4.0.

## Installing

**From 1.3.0 or 1.3.1:** install 1.4.0 over it as a normal update. Your work stays in the app.

**From 1.2.0 or older:** Android can't update these versions to this one. Uninstalling the old version deletes everything saved inside the app, so save your work first:

1. In the old version, save your projects as `.mcad` or `.mcadx`, and check in a file manager that the files are in **Download**.
2. Uninstall the old version.
3. Install 1.4.0.
4. In the File tab, tap **Open file...** and choose your project from Download.

## Files

- `MobileCAD-arm64-v8a.apk`: the app
- `MobileCAD-arm64-v8a.apk.sha256`: its SHA-256, to check the download
