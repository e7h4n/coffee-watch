// SPDX-License-Identifier: MIT
#include "timemore_bm2.h"
#include <string.h>
static char lower(char c) {return c>='A'&&c<='Z'?(char)(c-'A'+'a'):c;}
static bool contains_ci(const char *haystack, size_t length, const char *needle) {
    size_t n = strlen(needle);
    if (!haystack || !n || length < n) return false;
    for (size_t i = 0; i <= length - n; i++) {
        size_t j = 0;
        while (j < n && lower(haystack[i + j]) == needle[j]) j++;
        if (j == n) return true;
    }
    return false;
}
bool timemore_bm2_name(const char *name, size_t length) {
    return name && (contains_ci(name, length, "timemore scale") || contains_ci(name, length, "black mirror"));
}
static int32_t le32s(const uint8_t *p) {
    uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    return (int32_t)u;
}
bool timemore_bm2_decode(const uint8_t *frame, size_t length, int32_t *ch0_cg, int32_t *ch1_cg) {
    if (!frame || length < TIMEMORE_BM2_FRAME_MIN || !ch0_cg || !ch1_cg) return false;
    if ((frame[0] & TIMEMORE_BM2_FLAG_DUAL) == 0) return false;
    int32_t raw0 = le32s(frame + 1), raw1 = le32s(frame + 5);
    if (raw0 < -TIMEMORE_BM2_MAX_TENTHS || raw0 > TIMEMORE_BM2_MAX_TENTHS) return false;
    if (raw1 < -TIMEMORE_BM2_MAX_TENTHS || raw1 > TIMEMORE_BM2_MAX_TENTHS) return false;
    *ch0_cg = raw0 * 10;
    *ch1_cg = raw1 * 10;
    return true;
}
