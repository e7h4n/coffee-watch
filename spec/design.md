# Visual system

## Surface and layout

Use the 468 x 466 RGB565 framebuffer with a centered round 466px viewing area.
Main content is centered at (234,233). Keep text clear of the round edge. The
bottom action starts at y=354 and retains the same hit area on every page.
Do not move hit targets during entry animations. Connect scale is vertically
centered at screen y=233. Bottom actions occupy y=354..465, with label center
y=410. Both use visible glyph bounds for vertical centering, excluding font
ascent/descent padding; these positions are shared tokens, not page offsets.

Colors and typography live in `firmware/demo/main/design.h`. Background #000000
(pure black for AMOLED power savings), foreground #e9eee8, secondary #8d9e93,
accent #c9f27b, divider #334038, button #26352a. Accent identifies primary
actions, results and relevant activity. Display brightness runs at 160 while
active and dims to 24 after 45 seconds of inactivity, remaining at full active
brightness during active brewing and carousel transitions.

## Typography

Fonts are OFL-licensed Noto Sans Medium, rendered as grayscale-antialiased VLW
assets at native pixel sizes. No fractional scaling or magnification of monochrome
bitmaps is used. `tools/make_fonts.py` reproduces the assets from the bundled font.
Use native sizes 18, 20, 22, 26, 32, 34, 40, 46, 60, 64 and 90. Select the largest
available size not exceeding the role size; step down whole font sizes to fit
hero values (260px) and report columns (100px). Sizes 60/64/90 contain only the
Ready/time/number glyph subsets used by their respective roles.

Hero numbers use 90; Ready 60; report time 64; TDS/extraction 46; primary status
40; labels 22; captions 26; actions 34. Mass and volume remain at one decimal;
animation never interpolates a measurement.

## Battery telemetry

Every page displays a battery outline and percentage at the top center, y=31.
Reserve y=20..44; progress is displayed below the main number.
Sample M5PM1 battery voltage once per second. Map 3300..4100 mV linearly to
0..100%, clamped, and show --% if the reading fails. The solid fill and number
track that estimate. With VIN above 4 V and PMG2 (CHG_STAT) low, light the
remaining space from left to right in blocks every 320 ms. After the last block,
clear the sweep and repeat. Full, unplugged, and unknown readings stay static.
Battery updates do not change
business state or reset the 10-minute idle timer. No other device is queried.

## Components

- `text` / `fmt`: consistent font selection, alignment and entry treatment.
- `field`: label and value pair for TDS and reports.
- `bottom`: shared press treatment, enabled state and fixed action region.
- `highlights`: identical TDS/extraction pair on numerical and chart reports.
- Stability bar: 216×12px capsule at (126,306), gray #4b5350 track and green
  elapsed portion. Both ends use analytic antialiasing at native resolution.
  Its progress comes exclusively from the notification-driven business window.
- Connection, initialization and TDS waits use their text status without spinners.
- Ready: static accent text; no outline, breathing animation, fabricated progress
  or countdown. It arms itself, so `Pour to start` (26) sits above it at y=124,
  Ready (60) at y=190, and Dose / Bed labels (22) at y=266 with 40px values at
  y=300. Ready only redraws on state, dose, battery, or displayed 0.1 °C probe
  changes.
- Brew page (the scale display no longer shows added water, so the watch does):
  water as the 90px hero at (222,124) with `ml` (26) after it; Ratio and Bed
  labels (22) at y=194 over 40px values at y=228, the ratio in accent and the bed
  temperature with a drawn degree ring (fonts are ASCII); a compact live chart at
  (88,264)-(380,334); the brew clock (64) at y=396 in the free bottom of the round
  screen, below the battery-only top. The chart band keeps the fixed 60-100 °C
  grid, minute grid, added-water steps (#223028 with a #55685c edge, scaled to
  max(300 ml, 1.15 × water)), a 3px accent curve and its end dot, with no axis,
  ml or time labels. Water changes with every notification while pouring, so it
  never value-flashes. While actively brewing, the display refreshes at ~60 FPS
  with display-only exponential smoothing on the displayed water and outflow
  numbers between scale packets (settled and recorded values always use exact
  unsmoothed measurements), and there is no bottom action while brewing.
- Stopped brew (revisited after the dripper lift): the same water and ratio,
  Dose instead of Bed, the frozen brew time in accent at y=296, and Continue as the
  bottom action; no chart.
- Brew curve result page: the same chart drawn from the frozen trace at
  (88,118), 304×200px, without the end dot, with 70/80/90/100 and minute labels and
  the water labeled in ml; the accent time label marks the end of the brew. No
  title or hint text. Both charts span 2:30, then 4:00, 6:00 and further two-minute
  steps; the curve compresses rather than scrolls. Readings below 60 °C enter from
  the bottom edge; missing readings break the line.
- Home: `Connect scale or color sensor` (26) at y=118 over two 320×72 tiles
  (radius 18) at y=160 and y=248, Brew and Roast color (32) with their device state
  (18). A connected device's tile is filled with the button color and an accent
  label (accent fill while pressed); otherwise it is an outline with muted text.
  Wi-Fi setup is the bottom action.
- Two-scale brewing: `2 scales` (18) at y=66 on Ready and Brewing; Ratio, Bed and
  Out labels at x=120/234/348 with 34px values (Out in the beverage colour #78a39b);
  the beverage band (#29423f, edge #78a39b) sits in front of the water steps; a
  dashed beverage-colour line marks the drain start, labelled `Open` on the curve page.
- Brewer carousel: cyclic positioning, scaling and easing with queued input.
- Roast color pages: caption (26) at y=124, the index as the 90px hero at y=214
  (live in foreground while measuring, accent once recorded), the group's readings
  (26) at y=286 from the second reading on, the stability bar at its usual place,
  and one status line (20) at y=332: calibration state, `Reading n of 3`, or the
  SD, in accent when it asks for a retest. The warm-up countdown uses the hero
  font. Calibration pages show `Place on baking soda` or `Hold still` (34) with
  the bar following the placement window, then the steps; the bottom action is
  Calibrate, Cancel or Done. The current group's Dropbox state (18) sits at y=66
  under the battery, accent once saved.

## Motion

Rendering targets ~60 FPS (`16 ms` frame budget) during active brewing, brewer
carousel transitions, and page entries; idle screens only redraw on actual
state, temperature, or 1 Hz battery changes. Animations request redraws only
while active; all clocks are display-only.

| Motion | Duration | Behavior |
| --- | --- | --- |
| Page entry | 240ms | Cubic ease-out, text fades in and rises 12px |
| Value change | 180ms | Brief accent tint; exact number changes immediately |
| Carousel | 340ms | Cubic ease-out movement and scaling at ~60 FPS |
| Active brew | ~60 FPS | Smooth live chart/clock and display-only visual smoothing between scale packets |

No animation delays commands, completes operations, creates measurements, or
changes the idle timer. Stability windows use real notifications only. An
unknown wait never presents a percentage. Missing events stay pending until an
explicit action or the global idle power-off policy.
