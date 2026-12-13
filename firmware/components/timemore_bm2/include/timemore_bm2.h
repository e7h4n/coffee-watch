// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Timemore Black Mirror 2 (TES008) dual-sensor scale.
// GATT layout from community reverse engineering (Beanconqueror,
// esp-arduino-ble-scales, Timemore-Scale-BLE): standard Weight Scale service
// 0x181D, Weight Measurement notify/indicate characteristic 0x2A9D. Each 9-byte
// notification starts with flag 0x10 (bit 4 = dual-sensor) followed by two
// little-endian signed 32-bit readings in 0.1 g (total/stand and base/cup).
// Brewing computes deltas from pre-pour plateaus and identifies roles itself, so
// the watch never writes commands to the scale.
#define TIMEMORE_BM2_SERVICE 0x181d
#define TIMEMORE_BM2_WEIGHT  0x2a9d
#define TIMEMORE_BM2_FRAME_MIN 9
#define TIMEMORE_BM2_FLAG_DUAL 0x10
// Guard against signed overflow when converting tenths of a gram to centigrams.
#define TIMEMORE_BM2_MAX_TENTHS 1000000
// Case-insensitive match for advertised names containing "timemore scale" or "black mirror".
bool timemore_bm2_name(const char *name, size_t length);
// Decodes one 0x2A9D dual-sensor notification into centigrams for both channels.
// Returns false for short frames, missing dual-sensor flag, or out-of-range values.
bool timemore_bm2_decode(const uint8_t *frame, size_t length, int32_t *ch0_cg, int32_t *ch1_cg);
#ifdef __cplusplus
}
#endif
