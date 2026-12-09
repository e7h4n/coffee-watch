# Dual-sensor brewing (Timemore Black Mirror 2)

Coffee Watch supports one scale mode: the **Timemore Black Mirror 2 (TES008)**
dual-sensor coffee scale. A brew needs no empty server, no tare, and no scale
button presses: the watch reads both channels from the scale, identifies total
vs. cup automatically, starts at the pour, and ends only when the dripper is
removed. Slow dripping produces advisory sounds, never an automatic end.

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
| Start without a bed reading | If the probe has never reported a valid temperature or its last valid reading is at least 2 s old, both channels must have stable zeros. An actual weight rising at least 0.3 g above its zero, then another 0.3 g or more on the same channel within 1.5 s, starts the timer at the first rise. The cup channel can stay still throughout a closed-valve pour |
| Roles | The channel that rose is the total channel. Its gain is never smaller than the cup channel's in a dual-sensor stand, so a cup-channel gain 2 g larger for 2 s swaps the roles automatically |
| Values | Water = total gain, beverage = cup gain, in the dripper = water − beverage. Out flow = beverage change over the last 2 s. For Switch and AeroPress the drain start (valve open, press) is the first sample 0.3 g up in the first 2 s window reaching 1 g/s |
| End | Only a total-channel drop ≥30 g, confirmed at a lower plateau for 1 s within 0.2 g, ends the brew. The timestamp is the first observed drop, not the confirmation or last old plateau. If beverage also falls ≥5 g relative to its pre-lift reading, the candidate is latched as server handling until total mass recovers; returning the server cup-first cannot end the brew. Quiet, steeping and slow dripping never end it |
| Slow-drip sound | While brewing, after ≥5 g of beverage: a new 0.1–0.2 g high-water step on the cup channel, ≥1 s after the previous rise, with total mass within 0.5 g over 2 s, requests one quiet 30 ms chirp. Silence, fast flow, adding water and duplicate readings do not chirp. This is a mass-step hint, not an exact physical drop count |
| After the end | Straight to Waiting TDS with the cup channel's beverage. Until TDS arrives late drips raise the beverage, a 5 g drop (server lifted) freezes it, and 3 g more water for 0.5 s resumes the brew with the same clock |

## Display

- Ready: `Pour to start`, breathing `Ready`, Dose (g) and Bed (°C), and the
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
