# Argand for fx-CG50: specification

Target: Casio fx-CG50. Output: `Argand.g3a`, built with PrizmSDK 0.6 (`sdk/PrizmSDK-win-0.6`). The sibling project `../CG 50 binomial expansion` is confirmed working on the user's real calculator: follow its structure, build approach and drawing method. `bigint`, `rational`, `gfx`, the mock and the build scripts were copied here as a starting point and may be adapted.

## 1. Requirements from the user (authoritative)

| # | Decision |
|---|----------|
| 1 | Draws points, loci and shaded regions. |
| 2 | Not wanted, do not add: operations on numbers (z+w, zw, z/w, conjugate, z^n), trace cursor, saving between restarts. |
| 3 | Numbers can be entered as a+bi or as modulus and argument, chosen per number. |
| 4 | Readout: exact values where possible, in radians; arg as a multiple of π when it is one, otherwise a decimal. |
| 5 | Navigation: auto-fit, zoom and pan. |
| 6 | One unit is always the same length on both axes. |
| 7 | Loci and regions are entered by choosing a template and filling fields, with a live preview. |
| 8 | Each shaded region has its own colour; overlaps show as mixed shading. |
| 9 | Same look as Binomial: white background, dark text, blue header, compact one-line maths. |
| 10 | A solid magenta border on every screen. It is the LCD frame round the 384x216 area (`DrawFrame`), so it covers no content. |

## 2. Items

A list of up to 8 items, kept while the add-in stays in memory, including across MENU trips. The item's number is its position in the list.

| Type | Forms | Meaning |
|---|---|---|
| Point | `z = c`, with option "line from 0" yes/no (default yes) | A filled dot labelled `z1`, `z2`... by item number, with an optional segment from 0 |
| Circle | `|z-a| op r`, op in `= < ≤ > ≥` | Circle; disc; exterior |
| Arg | `arg(z-a) op θ`, op in `= < ≤ > ≥`, or `α op1 arg(z-a) op2 β`, op1, op2 in `< ≤` | Half-line; wedge |
| Bisector | `|z-a| op |z-b|`, op in `= < ≤ > ≥` | Perpendicular bisector; half-plane containing a (for `<`, `≤`) or b |

`=` gives a locus (a curve). Any other operator gives a shaded region.

### Boundary conventions

- Non-strict and `=`: solid boundary. Strict: dashed boundary.
- Half-lines and wedges exclude the vertex a, because arg 0 is undefined: draw a hollow circle at a.
- arg is principal, in (-π, π].
- `arg(z-a) = θ`: θ is normalised into (-π, π] first.
- `arg(z-a) < θ` means the wedge from -π to θ, and `arg(z-a) > θ` the wedge from θ to π. Inequality θ and range values must satisfy -π ≤ α < β ≤ π; otherwise an error names the field. These are never normalised, since wrapping would change the set.
- A wedge's edge at -π is never included, because no principal arg equals -π: dashed. An edge at π is included exactly when its operator is non-strict: `arg(z-a) ≤ π`'s π edge is solid, `arg(z-a) < π`'s is dashed. An empty set (such as `arg(z-a) < -π`) is an error.
- For a wedge whose both edges coincide on screen (from -π to π), shade everything and draw the single ray with the rule above.

### Validation errors, each naming its field

Empty or unparsable field; r ≤ 0 (r must be positive); a = b in a bisector; negative modulus in polar entry; α ≥ β; list full (8 items) when adding.

## 3. Number entry

A complex field accepts either form on one line.

- Rectangular: at most one real term and one imaginary term, in either order, e.g. `3+2i`, `-i`, `1/2-3/4i`, `√2+√3i`, `2√3i`, `√3/2+i/2`, `0.25`.
- Term: an optional sign, then a coefficient of integer, decimal or fraction; an optional `√N`; an optional `/den`. `i` may appear after the coefficient or after the surd, before or after `/den`. `3/4i` means (3/4)i. `3/4√2` means (3/4)√2.
- Polar: `r,θ` with a comma, e.g. `2,π/3` or `√2,-3π/4` or `5,0.927`. The r part is one real term and must be non-negative.
- Angle (θ in polar, and the θ, α, β fields): a real number of radians, or a rational multiple of π: `π`, `-π`, `π/3`, `-3π/4`, `2/3π`, `0.5π`, `0.927`.
- Real field (r): one real term, as above.

Two real or two imaginary terms, such as `1+√2`, are refused with a message saying each part must be one term. Numerators and denominators are at most 10^9 and N at most 10^9. Overflow gives an error, never a wrong value.

Keys: digits, `.`, both minus keys, `+`, `÷` and the fraction key for `/`, `,`, SHIFT+0 `KEY_CHAR_IMGNRY` for i, SHIFT+EXP `KEY_CHAR_PI` for π, SHIFT+x² `KEY_CHAR_ROOT` for √. DEL, AC, left, right and up, down as in Binomial. In the code each of the multi-key characters is one byte in the field.

## 4. Values and exact arithmetic

Each number holds a double value of (re, im) always, plus whichever exact forms are known.

- Exact re and im are each `k√R`: k a signed rational, R a square-free positive integer.
- From polar `r,θ` with θ a rational multiple of π: exact modulus r, exact arg (normalised into (-π, π]), and exact re and im only when the denominator of θ/π is in {1, 2, 3, 4, 6} and the result is a single term. Otherwise re and im are decimals.
- From rectangular: exact modulus = `√(re² + im²)`, simplified to `k√R`. The sum under the root is rational because each square is rational.
- Exact arg from rectangular: when re = 0 or im = 0, by quadrant (0 itself has no arg); otherwise only if `(im/re)²` is exactly one of {1, 3, 1/3}, because rational tan² only occurs at multiples of π/4 and π/6 and the like. Check the ratio exactly with rationals, and find the quadrant from the signs.
- If a multiple-of-π arg is not available, show a decimal.
- A polar number with θ in plain radians has an exact modulus if r is exact, but only decimal rectangular parts and arg.
- z = 0: `|z| = 0` and `arg z undefined`.

Midpoints and radii for the readout are exact when computed terms have the same R, or are rational; otherwise decimal.

No libm is linked. `src/mathx.c` implements sqrt, sin, cos and atan2 on doubles, accurate to within 1e-13 relative or absolute for the input range, with argument reduction. Decimals are shown to 10 significant figures, trailing zeros removed, with E-notation outside `1e-4 <= |c| < 1e10`, exactly as the Binomial project's format.

## 5. Text formats

Bytes in strings: √ 0x80, · 0x81, π 0x82, θ 0x83, α 0x84, β 0x85, ≤ 0x86, ≥ 0x87. Always cast through unsigned char. Regenerate `src/font9x15.h` to include them.

Compact complex format: `3+2i`, `i`, `-i`, `(3/4)i`, `1/2-(3/4)i`, `√2+(√3)i`, `(√3/2)i`, `2i`, `(2√3)i`, `0`. Bracket every non-integer imaginary coefficient, so `(√3)i` cannot read as `√(3i)`.

A polar number lists in rectangular form when that is exact, otherwise as `r,θ` in canonical form. `2,π/3` lists as `1+(√3)i`, and `2,π/5` lists as `2,π/5`. The editor always shows the text as the user typed it.

Item previews, which appear both on the list and on the editor:

- `z = 3+2i`
- `|z-(1+2i)| ≤ 3`; `|z-3| = 2`; `|z+2i| < 1`; `|z| ≥ 4` when a = 0; a single-term centre has no brackets, and a negative single term flips the sign.
- `arg(z-1) = π/3`; `-π/4 < arg(z-a) ≤ π/2` with the real a substituted; `arg z < 2` when a = 0.
- `|z-1| = |z+i|`, same rules. `|z| = |z-2|` when one is 0.

Blank editor fields preview as `?`.

## 6. Interface

Screen 384x216, RGB565. Same gfx, 9x15 font, header and six-tab F-key bar as Binomial.

### List screen, opening screen

Header "Argand diagram". One row per item: a colour swatch, its number, its preview (truncated with `..` if longer than the row). Empty list shows a short hint.

F1 ADD, F2 EDIT, F3 DEL, F4 INFO, F5 CLEAR, F6 PLOT. Up and down select; EXE edits the selected row. F5 CLEAR removes everything only on a second press (first press shows a notice), and any other key cancels. Plotting an empty list is allowed: it shows empty axes.

### Editor screen

Header "Add item" or "Edit item". F1 POINT, F2 CIRCLE, F3 ARG, F4 BISECT switch template and keep entries where fields match. F6 ADD (or SAVE when editing). EXIT cancels. Rows change with the template:

- POINT: `z:`, `Line from 0:` (left and right toggles yes/no).
- CIRCLE: `Sign:` (left and right cycles), `a:`, `r:`.
- ARG: `Sign:`, `a:`, and `θ:` for one-sided, or `α:` and `β:` for the range signs. Sign cycles: `=`, `<`, `≤`, `>`, `≥`, `α<..<β`, `α≤..<β`, `α<..≤β`, `α≤..≤β`.
- BISECT: `Sign:`, `a:`, `b:`.

A hint row explains the current field, such as "a+bi, or r,θ e.g. 2,π/3". The preview row sits above the F-key bar. EXE moves to the next row, and on the last row does the same as F6. Errors use the Binomial pattern: an error screen, then return with the cursor on the offending field.

### Plot screen

No header. A one-line strip across the top shows `grid = 2` on the left and a status notice on the right; the rest down to the F-key bar is the plot area. F1 AUTO, F2 IN, F3 OUT, F4 INFO, F6 BACK. Also `+` zooms in and `-` zooms out, arrows pan by 1/8 of the view, EXIT goes back. Opening the plot the first time, and after any list change, auto-fits; otherwise the view stays.

- Grid lines in light grey at a nice step (1, 2 or 5 × 10^k) with spacing at least 24 px; axes in dark; ticks labelled with their values, skipped when they would collide; `Re` and `Im` axis names. When an axis is off-screen, tick labels stay at the plot edge. Labels use E-notation or similar if large or small, keeping them short.
- Equal scale always: world units per pixel is the same in x and y.
- Auto-fit: includes the origin, each point, each circle's full extent, each arg vertex, each bisector's a, b and midpoint, then adds about 12% margin. If that has zero size, view is about -5 to 5 across the height. Rays and lines continue to the plot edge at any view.
- Zoom doubles or halves about the plot centre. Clamp to 1e-6 to 1e9 units per pixel, with a notice at the limit. Pan and zoom never overflow.
- Drawing order: white, region tints blended in list order, grid, axes, boundaries and loci, lines from 0, points, labels. Region tints must not hide the grid or axes. Text labels get no background unless needed for legibility.
- Region tint: per-pixel RGB565 alpha blend of about 35% in the item's palette colour, so overlaps visibly mix.
- Palette: 8 clearly distinct colours, readable as lines on white, that blend without muddying to one another. The swatch in the list matches.
- Points: filled radius 3 dot plus `zN` label, nudged so that it stays inside the plot. Off-screen points aren't drawn.

### Info screen

Scrollable, F6 BACK or EXIT returns to where it was opened from. For each item, its number and colour swatch, then:

- Point: `z1 = 3+2i`; `|z1| = √13 = 3.605551275`; `arg z1 = 0.5880026035`, or `arg z1 = π/3 = 1.047197551`. Decimal repeats are omitted if the exact text is itself that decimal.
- Circle: preview; `Centre 1+2i, radius 3`; plus `Inside the circle` or `Outside the circle`, and `boundary included/excluded`.
- Arg: preview; `Half-line from 1, angle π/3`, or `Wedge from 1, angles ... to ...`; and note `Vertex excluded`.
- Bisector: preview; `Perpendicular bisector of a and b`; `Midpoint ...`; Cartesian form when all parts are rational, e.g. `y = 2x - 1` or `x = 3`, otherwise decimal to 6 significant figures; for inequalities, `Side containing a` or `Side containing b`.

## 7. Device constraints

- Internal name `-n internal:ARGAND` (6 letters; mkg3a adds `@`), `-n basic:Argand`, `-V 01.00.0000`. Icon: 92x64, 24-bit, matching the Binomial style, showing axes, a circle and a point. The Binomial icon draws the name inside the image; the user has seen it on the device with no complaint, so follow it.
- Do not use main memory (MCS) or storage (Bfile). No malloc. No recursion. `.data + .bss` under 48 KB. Call-chain stack under 64 KB.
- Big-endian, 32-bit int and long; `char` signedness must not matter; no type punning; no unaligned 16-bit access.
- **Speed matters.** Doubles are soft-float. A full plot redraw must feel immediate. Do NOT test each pixel in floating point. Compute region spans per row: at most a few double operations per row and per shape, then integer pixel fills. Target at most about 150,000 double operations per worst-case redraw (8 regions plus grid); provide a cost test that counts them on the host. Blending must be integer only. Precompute a 32-entry per-channel table or similar if that helps.
- Redraw only on a key that changes the picture, but always after any GetKey return, as Binomial does.

## 8. Project layout

```
src/bigint.[ch] rational.[ch] mathx.[ch] cplx.[ch] items.[ch] plot.[ch]   no device headers in these
src/gfx.[ch] font9x15.h ui.[ch] main.c                                    device-facing
assets/selected.bmp unselected.bmp
tools/gen_font.py gen_icons.py
tests/engine_test.c oracle.py cost_test.c
tests/mock/...
Makefile build.ps1 build.bat README.md
```

`plot` draws to a caller-supplied RGB565 buffer pointer with width and height, so that tests can verify its output.
