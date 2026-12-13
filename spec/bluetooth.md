# Bluetooth interfaces

Supported baseline: Timemore Black Mirror 2 (TES008) dual-sensor scale and
DiFluid RS v002-005. Transport is NimBLE central with two peers: the Black
Mirror 2 is matched by advertised name, and DiFluid RS targets the verified
address configured in `transport.c`. To conserve battery, scanning runs in
bounded 1.5 s bursts every 10 s (1.5 s active scan / 8.5 s idle, ~6% average
radio duty) only while a wanted peer is missing, with an immediate burst on
boot, entering Waiting TDS, or disconnect, and stops immediately once all
wanted peers are connected.

## Timemore Black Mirror 2 (TES008)

- Advertised name: case-insensitive substring match on `Timemore Scale` or
  `Black Mirror`.
- Service `0x181D` (Bluetooth SIG Weight Scale), characteristic `0x2A9D`
  (Weight Measurement). Subscribe to CCCD `0x2902` (`0x01 0x00` for notify,
  `0x02 0x00` if indicate-only).
- Read-only transport: no commands are written to the scale. Brew start, zero,
  water, beverage, flow, and dripper lift are derived entirely from the two
  weight channels.
- Frame layout (minimum 9 bytes):
  - Byte `0`: bit `0x10` must be set (dual-sensor flag).
  - Bytes `1..4`: signed 32-bit little-endian integer in `0.1 g` (channel 0).
  - Bytes `5..8`: signed 32-bit little-endian integer in `0.1 g` (channel 1).
- Values outside ±100 kg (±1,000,000 tenths of a gram) are rejected. Both
  channels are rounded to `0.1 g` and fed together into `coffee_flow` / `duo`,
  which auto-assigns total vs. cup regardless of channel order.

Protocol source: community reverse engineering (`Beanconqueror`,
`esp-arduino-ble-scales`, `Timemore-Scale-BLE`). Real-unit BLE verification on
hardware is still required after flashing.

## DiFluid RS

Service `00FA`, result characteristic `FF01`. This is RS, not the browser
prototype's R2 placeholder. Do not use `AA01` legacy R2 commands. Subscribe only
for a fresh measurement after dripper lift; no calibration, OTA or remote-start
commands.

Frames have `DA DA` / `0A 0A` boundaries and `FA` escaping for `DA`, `0A`, `FA`.
Unescaped body is ciphertext, level byte and sum8. Level low two bits must equal
1. AES-128-CBC key `7a3fe91c8b5d2a6e4c91f738b264d50a`, IV
`9e2b7c451f8a3d6be457920c8f3a6db1`, as used by CoffeeOS 1.1.25. Plaintext route
must be `01 03 12 00`, followed by LE16 payload length, payload and CRC16-LE
(initial `FFFF`, polynomial `A001`). Ignore padding outside declared length. The
first 30 payload bytes follow `<BffBfIfff`: error, Brix, averaged Brix, count,
temperature, error flags, refraction, glue, liquid. Extra payload bytes are not
interpreted. Nonzero error or flags produces an error, never a valid result.

The decoder supports fragmented and adjacent frames with bounded storage. A
connection change discards partial frames. CRC, sum, level and exact result
route must all validate before reporting. Native and Python tests retain
representative packet fixtures; no APK or decompiled client source is included.
