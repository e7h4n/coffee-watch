// SPDX-License-Identifier: MIT
#include "timemore_bm2.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void put_le32(uint8_t *p, int32_t v) {
    uint32_t u = (uint32_t)v;
    p[0] = (uint8_t)(u & 0xff);
    p[1] = (uint8_t)((u >> 8) & 0xff);
    p[2] = (uint8_t)((u >> 16) & 0xff);
    p[3] = (uint8_t)((u >> 24) & 0xff);
}
int main(void) {
    assert(timemore_bm2_name("Timemore Scale", 14));
    assert(timemore_bm2_name("TIMEMORE SCALE 2", 16));
    assert(timemore_bm2_name("Timemore Black Mirror 2", 23));
    assert(timemore_bm2_name("black mirror", 12));
    assert(!timemore_bm2_name("TIMEMORE DOT", 12));
    assert(!timemore_bm2_name("LEFU-CK811", 10));
    assert(!timemore_bm2_name("BOOKOO_SC", 9));
    assert(!timemore_bm2_name("", 0));
    assert(!timemore_bm2_name(NULL, 14));

    int32_t ch0 = 0, ch1 = 0;
    // Example 9-byte packet from esp-arduino-ble-scales: 216.8 g on both channels.
    const uint8_t sample[] = {0x10, 0x78, 0x08, 0x00, 0x00, 0x78, 0x08, 0x00, 0x00};
    assert(timemore_bm2_decode(sample, sizeof sample, &ch0, &ch1));
    assert(ch0 == 21680 && ch1 == 21680);

    // Asymmetric dual reading: total = 245.3 g, cup = 182.7 g.
    uint8_t frame[9] = {0x10};
    put_le32(frame + 1, 2453);
    put_le32(frame + 5, 1827);
    assert(timemore_bm2_decode(frame, sizeof frame, &ch0, &ch1));
    assert(ch0 == 24530 && ch1 == 18270);

    // Negative signed 32-bit LE readings (e.g. lifted dripper / tared offset).
    put_le32(frame + 1, -125);
    put_le32(frame + 5, -3);
    assert(timemore_bm2_decode(frame, sizeof frame, &ch0, &ch1));
    assert(ch0 == -1250 && ch1 == -30);

    // Extra trailing bytes are tolerated when dual flag is set.
    uint8_t extended[12] = {0x11};
    put_le32(extended + 1, 0);
    put_le32(extended + 5, 100);
    assert(timemore_bm2_decode(extended, sizeof extended, &ch0, &ch1));
    assert(ch0 == 0 && ch1 == 1000);

    // Reject single-sensor flag, short frames, out-of-range values, and NULL arguments.
    uint8_t single[9] = {0x00};
    put_le32(single + 1, 1000);
    put_le32(single + 5, 1000);
    assert(!timemore_bm2_decode(single, sizeof single, &ch0, &ch1));
    assert(!timemore_bm2_decode(sample, 8, &ch0, &ch1));
    assert(!timemore_bm2_decode(sample, 0, &ch0, &ch1));
    assert(!timemore_bm2_decode(NULL, sizeof sample, &ch0, &ch1));
    assert(!timemore_bm2_decode(sample, sizeof sample, NULL, &ch1));
    assert(!timemore_bm2_decode(sample, sizeof sample, &ch0, NULL));

    uint8_t huge[9] = {0x10};
    put_le32(huge + 1, TIMEMORE_BM2_MAX_TENTHS + 1);
    put_le32(huge + 5, 0);
    assert(!timemore_bm2_decode(huge, sizeof huge, &ch0, &ch1));
    put_le32(huge + 1, 0);
    put_le32(huge + 5, -TIMEMORE_BM2_MAX_TENTHS - 1);
    assert(!timemore_bm2_decode(huge, sizeof huge, &ch0, &ch1));

    puts("timemore_bm2 tests passed");
    return 0;
}
