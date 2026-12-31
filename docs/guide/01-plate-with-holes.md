# Lesson 1: Plate with holes

[All lessons](README.md) · Next: [Mug](02-mug.md)

<img src="images/01-result.png" width="300" alt="A flat plate with a round hole near each end">

You make a flat plate with two screw holes, and learn the main idea of MobileCAD: **you add simple shapes, and you cut with simple shapes.** It takes about 10 minutes.

## How to see it

Look at the picture and forget the word "plate". What simple shapes are there?

- **The plate** is a box. It is very flat: 20 cm wide, 10 cm deep and only 2 cm high.
- **A hole** is not a thing, it is a place where something is missing. What is missing has a shape too: a round bar, which is called a **cylinder**.
- **Two holes** are the same cylinder twice.

So the plan is: one box, two cylinders, then cut the cylinders out of the box.

The plate lies in the middle of the scene. MobileCAD measures from that middle point:

- **X** goes to the right. Minus X is left.
- **Y** goes up. Minus Y is down.
- **Z** comes towards you. Minus Z is away from you.

The plate is 20 cm wide, so it reaches 10 cm to each side of the middle. A hole 7 cm from the middle is 3 cm from the end.

All sizes in MobileCAD are in **metres**: 1 cm is `0.01`, 10 cm is `0.1`.

## Before you start

Open MobileCAD. A new scene has one grey box in it, called Part_1. If you see something else, save it if you want to keep it, then use **File**, **Exit** and open MobileCAD again.

## Steps

### An empty scene

Each thing in the scene is called a **part**. You remove the box, to start from nothing.

1. Tap **Parts** in the bottom bar.

   <img src="images/01-parts.png" width="270" alt="The Parts sheet with Part_1 in the list and the red Delete button">

   You should see a panel come up with one part in its list. This panel is called the **sheet**.
2. Tap **Delete**.

   You should see the text "The scene is empty. Choose a part in Add."

### The plate

3. Tap **Add** in the bottom bar.
4. Tap **Box**.

   <img src="images/01-box.png" width="270" alt="A new box in the scene and its sizes Width, Height and Depth in the sheet">

   You should see a new box, and its sizes in the sheet. The box starts large: 1.6 m wide.
5. Tap the number beside **Width**.

   <img src="images/01-keypad.png" width="270" alt="The keypad with the old number, the keys, C and Apply">

   You should see a keypad. The old number is still in it.
6. Tap **C**. It clears the old number.
7. Type **0.2** (20 cm).
8. Tap **Apply**.

   From now on, "Set" means these four things: tap the number, tap **C**, type, tap **Apply**.
9. Set **Height** to **0.02** (2 cm).
10. Set **Depth** to **0.1** (10 cm).
11. Tap **Fit** beside the compass. The **compass** is the small round sign with X, Y and Z, at the top right of the view.

    <img src="images/01-plate.png" width="270" alt="The flat plate fills the view above the sheet">

    You should see the plate large in the view. It had become tiny. **Fit** brings all parts into view, so tap it whenever you lose sight of your work.

### The first hole

The cylinder must be longer than the plate is thick, so that it sticks out above and below. Then the hole goes all the way through.

12. Tap **Add** in the bottom bar.
13. Tap **Cylinder**.

    You should see a huge cylinder beside the plate. New shapes start more than 1 m high. You make it small now.
14. Set **Height** to **0.06** (6 cm).
15. Set **Radius** to **0.01** (1 cm). The **radius** is half of the width of a circle, so this hole will be 2 cm wide.
16. Tap **Position**.

    You should see three rows under the word Position: X, Y and Z. They say where the part stands in the scene.
17. Under **Position**, set **X** to **-0.07** (7 cm to the left). For the minus, type 0.07, then tap **+/-**.
18. Under **Position**, set **Y** to **-0.02** (2 cm down).
19. Tap **Fit**.

    <img src="images/01-cylinder.png" width="270" alt="A thin cylinder standing in the left end of the plate">

    You should see the cylinder standing in the left end of the plate. It comes out above and below.

### Make it a Cut part

Every part is **Solid** or **Cut**. Solid parts are material. Cut parts take material away.

20. Tap **Parts** in the bottom bar.
21. Tap **Solid** beside **Part_2**.

    <img src="images/01-cut.png" width="270" alt="The list shows Part_1 Solid and Part_2 Cut, and the cylinder is transparent">

    You should see the word change to **Cut**, and the cylinder become transparent.

### The second hole

You don't have to make the cylinder again. A copy is quicker.

22. Tap **Duplicate**.

    You should see Part_2_copy in the list. The copy is placed 80 cm away, so you move it to its place now.
23. Tap **Edit** in the bottom bar.
24. Under **Position**, set **X** to **0.07** (7 cm to the right).
25. Under **Position**, set **Z** to **0**.
26. Tap **Fit**.

    <img src="images/01-two-cuts.png" width="270" alt="A transparent cylinder in each end of the plate">

    You should see a transparent cylinder in each end of the plate.

### Cut the holes

27. Tap **Parts** in the bottom bar.
28. Tap the box beside **Part_1**. The ticks show which parts are used.

    <img src="images/01-ticked.png" width="270" alt="All three parts are ticked in the list">

    You should see a tick at all three parts.
29. Scroll down and tap **Subtract**. To **scroll**, put a finger on the text in the sheet and drag it up.

    <img src="images/01-holes.png" width="270" alt="The plate with two holes, and only Part_1 in the list">

    You should see two real holes. The cylinders are gone from the list: they have done their work.

### Undo

You can always go back, so try things without fear.

30. Tap **Undo** in the top bar.

    You should see the two cylinders again, and no holes. The number beside the word Undo says how many times you can go back.
31. Tap **Redo** in the top bar.

    You should see the holes again.

### Save

32. Tap **File** in the bottom bar.
33. Tap **Rename**.

    <img src="images/01-name.png" width="270" alt="The keyboard for the project name, with Clear and Apply below it">
34. Tap **Clear**.
35. Type **plate**.
36. Tap **Apply**.
37. Tap **Save as .mcad**.

    You should see a message that begins with "Saved". Your project is now in the phone's Download folder.

### Look at it

38. Tap **File** in the bottom bar. Tapping the open tab again closes the sheet.
39. Tap **Fit** beside the compass.
40. Tap an empty place in the view. The yellow lines only show which part is selected. Now nothing is.

You have made your first object. Drag with one finger to look at it from all sides.

## If it looks different

- **There are no holes, and you see "Subtract: no Solid part selected."** Part_1 has no tick. Do steps 28 and 29 again.
- **A hole is only a dent, or there is just one hole.** A cylinder is in the wrong place. Tap **Undo** until you see the cylinders again. Then tap the cylinder's name in **Parts**, and compare its numbers in **Edit** with steps 14 to 18 (steps 24 and 25 for the copy).

## Now try

Make a plate with **four** holes, one near each corner.

*Hint: use **Duplicate** more often, and change **Position Z** too. The plate reaches 5 cm to the front and 5 cm to the back, so 0.03 and -0.03 are good values.*

## The finished project

[plate.mcad](files/plate.mcad?raw=true). Tap it to download it to your phone, then open it in MobileCAD with **File**, **Open file...**

Next: [Lesson 2, Mug](02-mug.md)
