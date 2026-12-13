# Product behavior

## Hardware and flow

M5Stack StopWatch (468×466 framebuffer), Timemore Black Mirror 2 (TES008)
dual-sensor scale, the bed probe, and DiFluid RS v002-005. Brewers: V60, Switch,
AeroPress, and Hoop.

0. Home: **Connect scale** with Wi-Fi / Dropbox setup at the bottom. Connecting
   the Black Mirror 2 opens the brewer carousel automatically. Holding both keys
   900 ms ends the current brew session from any page and returns to the brewer
   carousel (or Connect scale if disconnected).
1. Connect the Black Mirror 2 and select a brewer. RS is not needed yet.
2. Confirming a brewer enters **Ready** directly with dual-sensor pour detection
   armed and no commands sent to the scale.
   - Ready displays the watch's current dry coffee dose (restored from NVS,
     default 15.0 g) and the live bed-probe temperature.
   - While Ready, adjust the dose in **0.5 g** steps (1.0–100.0 g) using the
     split `-0.5g` / `+0.5g` bottom bar, **Next** (`-0.5g`) / **Select**
     (`+0.5g`), or left/right swipe.
   - There is no Start button: just pour. The brew starts when the bed probe
     rises ≥3.0 °C above its 3 s median and either channel rises ≥0.5 g within
     1.5 s—or, when no valid bed reading has arrived for at least 2 s, on
     sustained in-band flow (`0.3–40.0 g/s`, ≥4 rising frames over ≥0.5 s,
     ≥1.5 g cumulative gain) on either channel against both channels' pre-pour
     plateaus, with brew time backdated to the first ≥0.3 g rise.
   - When pouring starts (`Ready → Brew`), the dose is frozen for the brew and
     persisted to NVS.
3. While brewing, the watch shows added water (ml) largest, then Ratio, live
   bed-probe temperature, and Out flow (g/s), a dual-channel chart (water steps,
   beverage band, temperature curve, and Open marker for Switch/AeroPress), and
   elapsed brew time. There is no Stop button: lifting the dripper or lifting
   the server (once ≥15 g beverage has drained) ends the brew, freezes the
   settled water/beverage/time immediately, and transitions straight to
   **Waiting TDS**. Back during brewing discards a false start and re-arms
   Ready immediately.
4. Connect DiFluid RS and accept a fresh normal measurement to produce the
   numerical report and Golden Cup chart.
5. Result pages: Waiting TDS shows its summary and the brew curve; the report
   shows the numerical report, the Golden Cup chart and the brew curve. Pages
   advance every 5 seconds and wrap; a swipe or short Next turns the page and
   restarts that interval. Page turns are display-only and never count as
   activity for idle shutdown.

## Precision and calculation

Mass and volume displays and calculation inputs use one decimal place, rounded
half away from zero. TDS retains sensor precision and is displayed to two
decimals. Water ml uses the total sensor's gram gain.

- Brew ratio = added water / dry dose.
- Extraction percent, V60/Hoop = TDS percent × beverage mass / dry dose.
- Extraction percent, Switch/AeroPress = TDS percent / (100 - TDS percent) ×
  added water / dry dose × 100. Switch is defined as a valve-closed steep
  followed by a full drain; AeroPress as an inverted or outlet-closed steep
  followed by one full press, without bypass dilution. Retained brew in the
  grounds is at cup strength and counts as extracted.
- Retention g/g = (added water - beverage mass) / dry dose.

No assumed retention, manual TDS, or offline measurement path.

## Events and continuity

Business transitions follow validated notifications from the active scale
connection and the bed probe. UI rendering and elapsed timers never complete an
operation. Disconnect interrupts active brewing; explicit Home begins a new
session; reconnection alone never resumes an interrupted brew. The pour start
freezes its own dose snapshot and persists it; later dose changes cannot alter
an active or settled brew. Only a fresh, valid RS result after entering Waiting
TDS creates a report.

## Input and appearance

Pure black AMOLED background (`#000000`), green accent, large values and
restrained labels; silent operation with audio alerts removed and codec/speaker
power off. Swipe or short Next cycles the brewer carousel smoothly (~60 FPS);
bottom name or short Select confirms. The carousel starts at the last confirmed
brewer (persisted in NVS). On Ready, `-0.5g` / `+0.5g` touch targets, short Next
/ Select, and left/right swipe adjust the dose by 0.5 g. Hold Next 650 ms for
Back; hold both keys 900 ms for Home, consuming short actions. Back from Ready
returns to the brewer carousel; Back from Brew discards the brew and re-arms
Ready; Back from Waiting TDS returns to Brew (or Home if the scale is off).
Result pages turn by swipe or short Next.

## Power management and idle shutdown

Display brightness dims after 45 seconds of inactivity, except during active
brewing and carousel transitions where it stays at full active brightness. Wi-Fi
stays off during normal brewing and turns on only on demand for uploads, setup,
or standalone firmware updates. On every screen, 10 minutes without touch/button
interaction or a state change powers off StopWatch through M5PM1. Page/session,
brew phase, dose change, connection and interruption transitions restart the
interval. Weight notifications, timer display updates, rendering and diagnostic
status reads do not keep the device awake.

## Scale power-off after settlement

Once dripper lift has advanced to Waiting TDS, the scale is no longer required.
Its disconnection preserves the settled dose, water, time and beverage and does
not interrupt RS measurement or the final report/chart. Earlier scale loss still
interrupts an active brew.

## Wi-Fi settings

Only the idle Connect scale screen offers a Wi-Fi / Dropbox setup bottom
action. Settings are a modal screen with a six-digit Bluetooth pairing code,
network status and Close action. Chrome's static setup page writes credentials
over authenticated BLE. Detailed behavior and protocol are specified in
`wifi.md` and `dropbox.md`.
