# Argand for the Casio fx-CG50

A calculator add-in that draws points, loci and shaded regions on an Argand diagram, with exact values where possible.

It has been built with the real SDK toolchain and tested on a computer against a mock of the calculator, but **it has not yet been run on a real calculator**. The checklist below is the way to confirm it on yours. It uses the same build and drawing method as the Binomial add-in, which already runs on your calculator.

## What it does

- Holds up to 8 items, each with its own colour:
  - a point, as `a+bi` or as modulus and argument, with an optional line from 0;
  - `|z-a| = r` (circle), `< ≤` (disc), `> ≥` (exterior);
  - `arg(z-a) = θ` (half-line), `arg(z-a) < ≤ > ≥ θ` or `α < arg(z-a) < β` (wedge);
  - `|z-a| = |z-b|` (perpendicular bisector), `< ≤ > ≥` (half-plane).
- You choose a template and fill in fields, and a preview shows what you are entering.
- Solid boundaries are included in the set and dashed ones are excluded. A hollow circle marks the vertex of an arg item, which is always excluded.
- Regions are shaded at about 35% so overlaps show as mixed colours, with the grid and axes visible through them.
- The plot has auto-fit, zoom and pan, and one unit is always the same length on both axes.
- The Info screen gives exact values where possible: `|z1| = √13 = 3.605551275`, `arg z2 = π/3 = 1.047197551`, the centre and radius of a circle, the midpoint and Cartesian equation of a bisector.

It deliberately has no operations on numbers (z+w, zw, conjugate and so on), no trace cursor, and no saving.

## Install

1. Connect the calculator to the computer with its USB cable. If the calculator asks, choose **USB Flash** (press F1).
2. It appears as a removable drive. Copy `Argand.g3a` from this folder to the **root** of that drive, not into a subfolder.
3. **Eject the drive safely** from the computer, and wait for the calculator to finish updating its storage before unplugging it.
4. Press MENU on the calculator and find **Argand**. It may be near the end of the menu.

Nothing else is needed. The add-in's own code does not use main memory or storage.

## Keys

### Typing a number

| To type | Press |
|---|---|
| `i` | **SHIFT then 0** |
| `π` | **SHIFT then EXP** (the ×10^x key) |
| `√` | **SHIFT then x²** |
| `,` | the comma key |
| `+` | `+` |
| `-` | `-` or `(-)` |
| `/` | `÷` or the fraction key |
| digits, `.` | as usual |

Each of these is one character in the field, so one DEL removes it.

Typing on the Sign row goes straight to the first field, so after F2 you can type the centre without pressing EXE first. While SHIFT is waiting for its next key, the editor shows `SHIFT` at the end of the hint row, if the calculator lets the add-in see it (see the checklist).

### Screens

| Screen | Key | Action |
|---|---|---|
| List | F1 ADD | New item |
| List | F2 EDIT or EXE | Edit the selected row |
| List | F3 DEL | Delete the selected row. Later items move up and take the colours of their new positions |
| List | F4 INFO | Values for all items |
| List | F5 CLEAR | Remove everything, on a second press. Any other key cancels |
| List | F6 PLOT | Show the diagram, even with an empty list |
| List | Up, Down | Select a row |
| Editor | F1 POINT, F2 CIRCLE, F3 ARG, F4 BISECT | Switch template. Entries in fields of the same name are kept |
| Editor | F6 ADD or SAVE | Check the entries and store the item |
| Editor | EXE | Next row. On the last row, the same as F6 |
| Editor | Up, Down | Change row |
| Editor | Left, Right | Move the cursor, change the sign, or toggle yes/no |
| Editor | DEL | Delete before the cursor |
| Editor | AC/ON | Clear the field |
| Editor | EXIT | Cancel |
| Plot | F1 AUTO | Auto-fit |
| Plot | F2 IN or `+` | Zoom in |
| Plot | F3 OUT or `-` or `(-)` | Zoom out |
| Plot | Arrows | Pan by 1/8 of the view |
| Plot | F4 INFO | Values for all items |
| Plot | F6 BACK or EXIT | Back to the list |
| Info | Up, Down | Scroll |
| Info | F6 BACK or EXIT | Back to where you came from |
| Error | EXIT, EXE or F6 | Back, with the cursor on the field at fault |
| Any | MENU | Leave the add-in |

The plot auto-fits the first time you open it and after any change to the list. Otherwise the view stays as you left it. In the editor, `+` types a plus. Only on the plot does it zoom.

## Entry examples

| Field | Type | Meaning |
|---|---|---|
| z, a, b | `3+2i`, `-i`, `0.25` | Rectangular |
| z, a, b | `1/2-3/4i` | 1/2 - (3/4)i |
| z, a, b | `√2+√3i`, `2√3i`, `√3/2+i/2` | Surds |
| z, a, b | `2,π/3` | Modulus 2, argument π/3 |
| z, a, b | `√2,-3π/4`, `5,0.927` | The argument may be in plain radians |
| r | `3`, `1/2`, `√2` | One positive real term |
| θ, α, β | `π`, `-3π/4`, `2/3π`, `0.5π`, `0.927` | A multiple of π, or plain radians |

`3/4i` means (3/4)i, and `3/4√2` means (3/4)√2.

The Sign row of an Arg item cycles through `=`, `<`, `≤`, `>`, `≥`, `α<..<β`, `α≤..<β`, `α<..≤β`, `α≤..≤β`. The last four show `α:` and `β:` rows instead of `θ:`.

An exact number lists in the form `1+(√3)i`, with every non-integer imaginary coefficient in brackets. The editor keeps your text as typed. A polar number with no exact rectangular form, such as `2,π/5`, lists as you would write it.

## Limits

- 8 items. They stay while the add-in stays in memory, including when you press MENU and come back to it. Nothing is saved, so they are gone when the add-in restarts, which opening another app may cause.
- A field holds 36 characters.
- Numerators, denominators and the number under a root are each at most 10^9. Beyond that you get an error, never a wrong value.
- Each part of a number must be one term, so `1+√2` is refused.
- A wedge's angles must be from -π to π, with α less than β. They are never wrapped, since that would change the set. Only the `=` sign accepts any angle, which it normalises, so `7π/2` becomes `-π/2`.
- `arg(z-a) > π` and `arg(z-a) < -π` are refused because no z satisfies them. `arg(z-a) ≥ π` is also refused and points you to the `=` sign, because it is the half-line at π, not a wedge.
- Decimals are shown to 10 significant figures, or 6 in a decimal Cartesian equation. An exact Cartesian equation too long for one row of the Info screen is shown in that decimal form.
- Zoom stops at 1E-6 and 1E9 units per pixel, with a notice on the plot. Panning stops at 1E15.
- A bisector's a and b must differ by more than about 1 part in 10^12 of their size, or you get "a and b are too close to draw": the line is drawn with doubles, which could not place it. It takes nearly equal 8 or 9 digit fractions to reach this.
- Auto-fit includes the origin, the points, the whole of each circle, and the vertices and defining points of the rest, as specified. Half-lines, wedges and half-planes go on past that, so if a vertex is close to 0 you may see only a small part of the ray or wedge. Press F3 to zoom out.

## On-calculator test checklist

### Values

Starting from an empty list, press F1 for each row, then type as shown. EXE moves to the next row, and EXE on the last row adds the item. For a Sign, press Right the number of times shown.

| # | Keys after F1 | List row |
|---|---|---|
| 1 | `3+2i` EXE EXE | `z = 3+2i` |
| 2 | `2,π/3` EXE EXE | `z = 1+(√3)i` |
| 3 | `1/2-3/4i` EXE EXE | `z = 1/2-(3/4)i` |
| 4 | `√2,-3π/4` EXE EXE | `z = -1-i` |
| 5 | F2, Right ×2, EXE, `1+2i` EXE `3` EXE | `|z-(1+2i)| ≤ 3` |
| 6 | F3, Right ×7, EXE, `1` EXE `-π/4` EXE `π/2` EXE | `-π/4 < arg(z-1) ≤ π/2` |
| 7 | F4, EXE, `1` EXE `-i` EXE | `|z-1| = |z+i|` |
| 8 | F4, Right ×3, EXE, `1+2i` EXE `-3` EXE | `|z-(1+2i)| > |z+3|` |

Then press F4 and scroll with Down. Expect:

| Item | Info text |
|---|---|
| 1 | `|z1| = √13 = 3.605551275`, `arg z1 = 0.5880026035` |
| 2 | `|z2| = 2`, `arg z2 = π/3 = 1.047197551` |
| 3 | `|z3| = √13/4 = 0.9013878189`, `arg z3 = -0.9827937232` |
| 4 | `|z4| = √2 = 1.414213562`, `arg z4 = -3π/4 = -2.35619449` |
| 5 | `Centre 1+2i, radius 3`, `Inside the circle, boundary included` |
| 6 | `Wedge from 1, angles -π/4 to π/2`, `Vertex excluded` |
| 7 | `Perpendicular bisector of a and b`, `Midpoint 1/2-(1/2)i`, `y = -x` |
| 8 | `Midpoint -1+i`, `y = -2x - 1`, `Side containing b` |

### Shapes

Press F5 F5 on the list to clear it, add one item, press F6, check, then press EXIT and clear again.

| Enter | Expect on the plot |
|---|---|
| Point `3+2i`, Line from 0: yes | A blue dot labelled `z1`, up and to the right of 0, with a line from 0 to it |
| Point `3+2i`, Line from 0: no | The same dot with no line |
| Circle `=`, a `1+2i`, r `3` | A solid circle through about (4, 2) and (-2, 2), and it looks round, not oval |
| Circle `<`, a `1+2i`, r `3` | A shaded disc with a dashed edge |
| Circle `≥`, a `1+2i`, r `3` | Shading everywhere except the disc, which stays white. Solid edge |
| Arg `=`, a `1`, θ `π/3` | A solid ray up and right from a hollow circle at 1. Press F3 a few times to see more of it |
| Arg `<`, a `0`, θ `π/2` | Everything except the top left quarter. Dashed along the negative real axis and up the positive imaginary axis, with a hollow circle at 0 |
| Arg `α<..≤β`, a `1`, α `-π/4`, β `π/2` | From a hollow circle at 1: a solid edge going straight up, a dashed edge going down and right, shaded to the right. Press F3 to see more |
| Bisect `=`, a `1`, b `-i` | A solid line through 0 going down and right, `y = -x` |
| Bisect `≤`, a `3`, b `-1+2i` | Shading on the lower right of a solid line, the side containing 3 |

Then check these too:

- [ ] Add two overlapping discs. The overlap shows a third, mixed colour, and the grid and axes can be seen through all of it.
- [ ] One F2 then one F3 returns to the same picture. F1 auto-fits again.
- [ ] Press Right a few times. The picture moves by 1/8 of its width each time. When an axis leaves the plot, its tick values stay along the edge.
- [ ] Press F2 about 20 times. The strip shows `Zoom limit reached`, and the circles and lines stay correct at every step.
- [ ] Redraws feel immediate with 8 items. This is the one thing a computer test cannot confirm.
- [ ] Each of these gives its own error, and EXIT returns with the cursor on that field: `1+√2` (`each part must be one term`), r `0` (`r must be positive`), a and b the same (`a and b must be different`), `-2,π/3` (`the modulus must not be negative`), α `π/2` with β `π/3` (`α must be less than β`). Pressing F1 with 8 items gives `List is full (8 items)`.
- [ ] On the list, F5 shows a notice and changes nothing, Down cancels it, and F5 F5 clears.
- [ ] The labels on the screen sit above the matching F keys, and no text runs into them.
- [ ] In the editor, press SHIFT. A blue `SHIFT` should appear at the right of the hint row, and go when you press SHIFT again or the next key. This could not be tested off the calculator. It is safe if it never appears, as the typed character still shows in the field. If it stays on, or shows without SHIFT, please report it.
- [ ] Press MENU on each screen (list, editor, plot, info, error), then press MENU again or choose Argand. The screen should come back complete, with the list kept. **Read the OS note below first.**

## OS note

Third-party add-in crashes have been reported on OS 3.80.0 (03.80.0202 on the fx-CG50, your build): a System ERROR / TLB ERROR when relaunching an add-in after a trip through the menu. These are reports, not something tested for this project. The sources are the [Cemetech thread](https://www.cemetech.net/forum/viewtopic.php?p=302536) and the [KhiCAS documentation](https://xcas.univ-grenoble-alpes.fr/backup/casio/khicasioen.pdf), and the Binomial project's README has the details. The same steps apply here as for Binomial, including what to do if it happens.

## Troubleshooting

- **Not in the menu.** Check that `Argand.g3a` is in the root of the storage, not in a folder, and that the drive was ejected safely before unplugging.
- **Part of a ray or wedge is missing after opening the plot.** It carries on past the edge. Press F3 to zoom out. See the auto-fit note under Limits.

## Rebuilding

The build needs [PrizmSDK 0.6 for Windows](https://github.com/Jonimoose/libfxcg/releases/tag/v0.6) (`PrizmSDK-win-0.6`), which is not kept in this repository: unzip it so that `sdk/PrizmSDK-win-0.6/bin/make.exe` exists in this folder. Nothing is installed on the system. From this folder, on Windows:

```
build.bat
```

or `powershell -ExecutionPolicy Bypass -File build.ps1`. This writes `Argand.g3a` here. The SDK's make cannot handle spaces in a path, so the script maps the folder to a temporary drive letter, builds from there, removes its intermediate files and always unmaps the drive. Add `-KeepBuildTo <folder>` to keep the objects and link map.

The `src/font9x15.h` header and the icons in `assets/` are checked in. To regenerate them with any Python 3 (the font comes from X11 misc-fixed `9x15.bdf`, public domain, which is not kept in this folder):

```
python tools/gen_font.py path/to/9x15.bdf
python tools/gen_icons.py
```

### Tests

These need a host C compiler, for which [Zig](https://ziglang.org/) 0.13 works unpacked anywhere, and any Python 3. Binaries and screenshots go to the folder you name:

```
powershell -ExecutionPolicy Bypass -File tests/mock/run.ps1 -Zig path\to\zig.exe -OutDir path\to\output -Python path\to\python.exe
powershell -ExecutionPolicy Bypass -File tests/run_engine_tests.ps1 -Zig path\to\zig.exe -Python path\to\python.exe -OutDir path\to\output
powershell -ExecutionPolicy Bypass -File tests/run_plot_tests.ps1 -Zig path\to\zig.exe -Python path\to\python.exe -OutDir path\to\output
powershell -ExecutionPolicy Bypass -File tests/run_device_tests.ps1 -Zig path\to\zig.exe -Python path\to\python.exe -OutDir path\to\output
```

- `tests/mock/run.ps1` builds the real `src` against a mock of the calculator (`tests/mock`), runs the key scripts in `tests/mock/scripts` and pseudo-random keys, and writes PNG screenshots. The `MENU` script action fills the screen with junk, undoes the display settings and checks that the app redraws the same picture. `08_readme_checklist.txt` is the checklist above.
- `tests/run_engine_tests.ps1` runs `tests/engine_test.c`, then compares the number and item code with an independent implementation in `tests/oracle.py`.
- `tests/run_plot_tests.ps1` runs `tests/plot_test.c`, judges its pixels with `tests/geometry_oracle.py`, and counts the double operations of a worst-case redraw with `tests/cost_test.c`.
- `tests/run_device_tests.ps1` checks what host builds cannot: it rebuilds with `build.ps1`, scans the SH objects for reads of MAC that trust it across a call (`-mhitachi` assumes MAC survives calls, the SDK's `libgcc` does not keep it, so the Makefile adds `-mnomacsave`), then runs the linked image with the real `libgcc` on a small SH-4A interpreter (`tests/device`) and compares each frame with a host build. It is an emulator with the OS calls stubbed, not the calculator.

All run with UBSan on a 32-bit target, with both signed and unsigned `char`. If Windows reports that an Application Control policy blocked a freshly built test program, running the script again a minute later has worked.

## Credits

Built with [PrizmSDK](https://github.com/Jonimoose/libfxcg) 0.6 (libfxcg). Font: X11 misc-fixed 9x15, public domain.
