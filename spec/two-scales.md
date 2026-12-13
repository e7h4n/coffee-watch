# Dual-sensor brewing (Timemore Black Mirror 2)

Coffee Watch supports one scale mode: the **Timemore Black Mirror 2 (TES008)**
dual-sensor coffee scale. A brew needs no empty server, no tare, and no scale
button presses: the watch reads both channels from the scale, identifies total
vs. cup automatically, starts at the pour, and ends only when the dripper is
removed. Operation is silent (audio alerts are removed).

## Setup and dose

- The watch scans for the Black Mirror 2 by advertised name (case-insensitive
  `Timemore Scale` or `Black Mirror`), subscribes to `0x181D` / `0x2A9D`, and
  reconnects automatically if it returns. No GATT writes are sent to the scale.
- Confirming a brewer enters **Ready** immediately.
- Dry coffee dose is watch-owned (default 15.0 g, clamped to 1.0–100.0 g).
  While on **Ready**, tap **-0.5g** / **+0.5g** on the split bottom bar, press
  **Next** / **Select**, or swipe left/right to adjust in 0.5 g steps.
- When pouring starts (`Ready → Brew`), the active dose is frozen for the brew
  and persisted to NVS (`cw_ui/dose_cg`) so the next boot starts at that dose.
- Losing the scale before the pour returns to Home; losing it during a brew
  interrupts; after the dripper lift (`Waiting TDS` / `Report`), scale power-off
  does not interrupt.

## Brewing

| Step | Rule |
| --- | --- |
| Start with a bed reading | Bed probe 3.0 °C above its 3 s median and, within 1.5 s, either channel 0.5 g above its own zero. Each channel's zero is its latest plateau (≥1 s within 0.2 g) in the 5 s before the trigger. Brew time starts at the first 0.3 g rise |
| Start without a bed reading | If the probe has never reported a valid temperature or its last valid reading is at least 2 s old, both channels must have stable zeros. Using a BOOKOO-style dual-boundary flow bandpass (`0.3–40.0 g/s` per rising step, blocking drift and placement/bump spikes), the same channel must sustain ≥4 in-band rising frames over ≥0.5 s and reach ≥1.5 g above its zero (flat ≥0.3 s or any out-of-band step resets the candidate). Brew time still backdates to the first ≥0.3 g rise. The cup channel can stay still throughout a closed-valve pour |
| Roles | The channel that rose is the total channel. Its gain is never smaller than the cup channel's in a dual-sensor stand, so a cup-channel gain 2 g larger for 2 s swaps the roles automatically |
| Values | Water = total gain, beverage = cup gain, in the dripper = water − beverage. Out flow = beverage change over the last 2 s. For Switch and AeroPress the drain start (valve open, press) is the first sample 0.3 g up in the first 2 s window reaching 1 g/s |
| End | Either lifting the dripper or lifting the server ends the brew: (A) Dripper lift: total drops ≥30 g and settles at a lower plateau for 1 s within 0.2 g while the cup stays on the scale (`end_water` = pre-lift steady water plateau, `end_out` = cup reading). (B) Server lift (or lifting the whole setup): once beverage ≥15 g, cup drops ≥30 g and stays low for ≥1.2 s (empty-pan flatness not required); `end_water` uses the last steady water plateau (upward >40 g/s impulses such as pressing a Switch lever require 3 s flat so they cannot pollute `level_cg`), and `end_out` walks backward from the lift along the cup curve to strip grab-press/vibration spikes without a fixed time offset. Quiet, steeping and slow dripping never end it |
| After the end | Straight to Waiting TDS with `end_water`, `end_out`, and `end_us` immediately frozen (no post-end drip tracking or auto-resume; Back returns to Brew if needed) |

## Display

- Ready: `Pour to start`, static accent `Ready`, Dose (g) and Bed (°C), and the
  split `-0.5g` / `+0.5g` bottom bar.
- Brewing: water (ml) as the hero, then Ratio, Bed and **Out** (g/s, in the
  beverage colour) at 34px; the chart draws the beverage band in front of the
  water steps and, for Switch/AeroPress, a dashed line at the drain start.
- Curve page: water (ml) labelled at its top, beverage (g) at the bottom right
  and `Open` at the drain start.
- Report: unchanged; retention is measured directly from total water minus
  cup beverage.

## Records

Brew records remain `schema_version` 4 with `scales: 2`, `empty_server_g: 0.0`,
`drain_start_ms`, and `peak_out_flow_gps`. Trace CSVs always include `out_g`;
their `weight_g` is the added water.
