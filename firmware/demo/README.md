# Coffee Watch hardware demo

Native ESP32-S3 firmware for the physical M5Stack StopWatch, Timemore Black
Mirror 2 (TES008) dual-sensor scale, the bed probe, and DiFluid RS v002-005.
There is no simulated measurement or offline mode in this firmware.

## Build and flash

```sh
python3 fetch_drivers.py
# Activate exactly ESP-IDF 5.5.2, then build (no device writes):
idf.py -DPROJECT_VER=dev build
```

The current target is schema-2 A/B OTA, **not the legacy factory layout**. Do
not run generic `idf.py flash` or an app-only write at a fixed address on an
existing watch. Read [firmware update and USB recovery](../../spec/firmware-update.md)
before any write. PR CI provides a versioned candidate ZIP; only `main`
publishes a public GitHub Release.

An ignored existing `sdkconfig` overrides `sdkconfig.defaults`. Build with a
clean configuration (or deliberately migrate all OTA, watchdog and memory
settings); packaging refuses incompatible settings.

The helper pins M5Stack M5GFX 0.2.19, M5IOE1 1.0.8 and M5PM1 1.0.6 by full
commit. IO expander address `4F`, PMIC address `6E` and touch address `15` have
been confirmed on the user's unit. The panel framebuffer is 468×466; the
physical viewing area is round.

The bed probe uses the back header: G8 is the NTC node (3V3 → 10 kΩ → G8 →
100 kΩ B3950 NTC → GND) and G9 is a 3V3/2 reference. Serial command `probe`
prints the current temperature, voltages and trace state.

Home (`app_mode` component) picks the product: a Black Mirror 2 link opens the
brew assistant, a MAX30101 roast-color sensor on G5 (SDA) / G6 (SCL) opens roast
color mode (`main/color_mode.cpp`, `main/color_sensor.c`); see
[Roast color mode](../../spec/colorimeter.md).

The Black Mirror 2 (`firmware/components/timemore_bm2`) is matched by advertised
name (`Timemore Scale` / `Black Mirror`) and reconnects automatically; DiFluid
RS targets the verified peer address in `transport.c`.

## Walkthrough

1. Power on the Black Mirror 2 and watch. The watch discovers service `0x181D`
   and subscribes to `0x2A9D` notifications, then opens the brewer carousel.
2. Swipe or short Next to choose V60 / Switch / AeroPress / Hoop. Confirm by
   releasing the bottom brewer name, or short Select.
3. The watch enters **Ready** immediately with the last persisted dose (default
   15.0 g). Adjust the dose in 0.5 g steps with the bottom `-0.5g` / `+0.5g`
   buttons, short Next / Select, or left/right swipe.
4. Just pour to start—there is no Start button and no commands are written to
   the scale. Pouring starts the brew automatically (via bed-probe heat + weight
   rise, or weight-only when the probe has no recent reading) and persists the
   dose to NVS (`cw_ui/dose_cg`).
5. Lift the dripper off the stand when done. A settled drop of ≥30.0 g on the
   total channel freezes water, beverage, dose and elapsed time and advances
   straight to **Waiting TDS**.
6. Only now the watch connects to DiFluid RS (`00FA` / `FF01`). Perform a fresh
   normal RS measurement to produce the numerical report, Golden Cup chart and
   dual-channel brew curve.

## Input

- Brewer carousel: Next / swipe cycles brewers; Select / bottom touch confirms.
- Ready: `-0.5g` / `+0.5g` bottom buttons, short Next / Select, or swipe adjust
  the dry coffee dose by 0.5 g.
- Hold Next 650 ms: Back (Ready → Brewer; Brew → discards and re-arms Ready;
  Waiting TDS → Brew, or Home if the scale is off).
- Hold both keys 900 ms on any page: Home (ends the brew session or leaves roast
  color). Chord consumes short actions.
- Result pages: advance every 5 seconds; swipe or short Next turns manually.

## Development console

`status`, `scales`, `probe`, `screen`, `home`, `next`, `select`,
`dose+`, `dose-`, `back`, `mode`, `open brew`, `open color`, `netstatus`,
`dropbox status`, `dropbox check`, `dropbox test`, `record status`,
`record backups`, and `update status`.

## Power management

The AMOLED background is pure black (`#000000`), display brightness dims after
45 seconds of inactivity (staying bright while actively brewing or animating),
audio hardware remains powered off, BLE scans in bounded 1.5 s bursts every
10 s when a peer is missing, and Wi-Fi stays off until needed for uploads,
setup, or standalone OTA. On every screen, 10 minutes without touch/button
interaction or a state change powers off StopWatch through M5PM1. Weight
notifications, timer display updates, rendering and diagnostic reads do not keep
the device awake.

## Shared visuals, fonts, battery and Wi-Fi

See [visual system](../../spec/design.md), [Wi-Fi setup](../../spec/wifi.md),
and [Dropbox setup](../../spec/dropbox.md).
