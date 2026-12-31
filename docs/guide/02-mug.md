# Lesson 2: Mug

[All lessons](README.md) · Before: [Plate with holes](01-plate-with-holes.md)

<img src="images/02-result.png" width="300" alt="A mug with a round handle on its right side">

You make a mug you could drink from. You learn to **hollow** a part, to **sweep** a handle along a line, and to join parts with **Union**. It takes about 10 minutes.

## How to see it

A mug is two things:

- **The cup** is a cylinder, 8 cm wide and 10 cm high. It is not full: somebody took out the inside and left a thin wall. The top is open.
- **The handle** is a round bar that follows a bent line. Think of toothpaste: the opening of the tube is a circle, and where you move the tube, the paste follows. In MobileCAD this is a **sweep**. The line is the **path**, and the circle is the **profile**.

There is one trap. The handle must go *into* the wall, or it falls off. It must not go *through* the wall, or you see its ends inside the mug.

```
 outside edge of the cup   4 cm from the middle
 inside edge of the cup    3.6 cm
 the handle must end here  3.8 cm, in the middle of the wall
```

The plan is: a cylinder, hollow it, draw the path, sweep the handle, stand it up, join.

## Before you start

Begin with a new scene. If lesson 1 is still open, save it, use **File**, **Exit** and open MobileCAD again.

## Steps

"Set" means: tap the number, tap **C**, type, tap **Apply**.

### An empty scene

1. Tap **Parts** in the bottom bar.
2. Tap **Delete**.

   You should see the text "The scene is empty. Choose a part in Add."

### The cup

3. Tap **Add** in the bottom bar.
4. Tap **Cylinder**.
5. Set **Height** to **0.1** (10 cm).
6. Set **Radius** to **0.04** (4 cm, so the cup is 8 cm wide).
7. Set **Segments** to **64**. **Segments** are the small flat sides that make up a round shape. More of them look rounder.
8. Tap **Fit** beside the compass.

   <img src="images/02-cylinder.png" width="270" alt="A solid cylinder with Height 0.1, Radius 0.04 and 64 segments">

   You should see a full cylinder, like a candle.

### Hollow it

9. Tap **Tools**.
10. Tap **Hollow**.
11. Set **Wall thickness** to **0.004** (4 mm).
12. In **Open side**, choose **Top**. Tap the box, then tap the word in the list.

    <img src="images/02-hollow.png" width="270" alt="The Hollow tool with Wall thickness 0.004 and Open side Top">
13. Tap **Apply hollow**.

    <img src="images/02-cup.png" width="270" alt="The cup is open at the top and has a thin wall">

    You should see a cup with a thin wall and an open top.

### Draw the path of the handle

You draw on the ground, as on a sheet of paper. Later you stand the drawing up. The path has four points, and you give each one by numbers. **X** is how far the point is from the middle of the mug. **Z** is how high it will be when the drawing stands. Z is minus here, because the top of the paper points away from you.

14. Tap **Add** in the bottom bar.
15. Tap **Sketch**. A **sketch** is a flat drawing that you turn into a part.
16. Scroll down and set **Point X** to **0.038** (3.8 cm, inside the wall).
17. Set **Point Z** to **-0.08** (8 cm). For the minus, type 0.08, then tap **+/-**.
18. Scroll down and tap **Add this point**.

    You should see "Points: 1" a little higher in the sheet.
19. Set **Point X** to **0.07** (7 cm).
20. Tap **Add this point**.
21. Set **Point Z** to **-0.03** (3 cm).
22. Tap **Add this point**.
23. Set **Point X** to **0.038**.
24. Tap **Add this point**.

    You should see a thin shape with four corners on the ground, to the right of the cup. The yellow side only closes the shape. It goes away in the next step.

### Sweep the handle

25. Scroll down and tap **Sweep**, under "Make a part".

    <img src="images/02-path.png" width="270" alt="A thin blue line on the ground beside the cup: three sides of a rectangle">

    You should see a line with three sides, open towards the cup. This is the path.
26. Scroll down and turn on **Smooth curve**, so that it has a tick. It rounds the corners.
27. Scroll down and set **Diameter** to **0.01** (1 cm). The **diameter** is the full width of a circle.
28. Tap **Make the sweep**.

    <img src="images/02-flat-handle.png" width="270" alt="The handle lies on the ground beside the cup">

    You should see the handle. It still lies flat on the ground.

### Stand it up

29. Tap **Position**.
30. Scroll down. Under **Rotation (deg)**, set **X** to **90**. **deg** means degrees, and 90 degrees is a quarter turn.
31. Tap **Iso** beside the compass. This is the view from a corner.

    <img src="images/02-standing.png" width="270" alt="The handle stands upright and touches the side of the cup">

    You should see the handle upright, at the side of the cup.

### Join the two parts

32. Tap **Parts** in the bottom bar.
33. Tap the box beside **Part_1**.

    You should see a tick at both parts.
34. Tap **Union**. **Union** joins the ticked parts into one.

    You should see the message "Joined 2 parts into one." and only one part in the list.

### Save

35. Tap **File** in the bottom bar.
36. Tap **Rename**.
37. Tap **Clear**.
38. Type **mug**.
39. Tap **Apply**.
40. Tap **Save as .mcad**.

    You should see a message that begins with "Saved".

### Look at it

41. Tap **File** in the bottom bar. This closes the sheet.
42. Tap an empty place in the view. The yellow lines go away.
43. Tap **Top** beside the compass.

    <img src="images/02-inside.png" width="270" alt="Looking into the mug from above: the inside is round and clean">

    You should look down into the mug. The inside is round and clean: the handle does not come through the wall.
44. Tap **Iso** beside the compass.

Your mug is ready. Drag with one finger to look at it from all sides.

## If it looks different

- **You see "The parts don't touch".** The handle is still lying on the ground, or it is too far out. Tap **Undo**, choose the handle in **Parts**, and check in **Edit**, **Position** that X under Rotation is 90. If it is, the first or last point was not at X 0.038: delete the handle and draw the path again.
- **The ends of the handle show inside the mug.** The first or last point is too close to the middle. X must be more than 0.036 there. Tap **Undo** until the handle is gone, then draw the path again.

## Now try

Make a cup with **two** handles, one on each side.

*Hint: make the second handle in the same way, before you use Union. On the left side, X is minus: -0.038 and -0.07.*

## The finished project

[mug.mcad](files/mug.mcad?raw=true). Tap it to download it to your phone, then open it in MobileCAD with **File**, **Open file...**

Next: Lesson 3, Vase (coming soon)
