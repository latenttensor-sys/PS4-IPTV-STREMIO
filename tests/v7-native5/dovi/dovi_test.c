// NATIVE5: see check_dovi.sh
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct sh_stream { int id; };
#include "dovi_block.h"

static int fails;
#define REQUIRE(x) do { if (!(x)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

// an RPU NAL unit (type 62, header 7c 01) with rpu_type 2, rpu_format 18, the given vdr_rpu_profile and level 0, then
// payload bytes; `hard`: bytes that need emulation prevention right after the header
static size_t rpu(uint8_t *out, unsigned profile, bool hard) {
    uint8_t raw[16];
    size_t n = 0;
    raw[n++] = 0x19;
    // rpu_type (6) = 2, rpu_format (11) = 18, vdr_rpu_profile (4), vdr_rpu_level (4) = 0, then flags
    uint32_t bits = (2u << 26) | (18u << 15) | (profile << 11) | (0u << 7) | (1u << 6) | (1u << 1);
    raw[n++] = (uint8_t) (bits >> 24), raw[n++] = (uint8_t) (bits >> 16), raw[n++] = (uint8_t) (bits >> 8), raw[n++] = (uint8_t) bits;
    raw[n++] = 0, raw[n++] = 0, raw[n++] = 1, raw[n++] = 0x40;
    size_t m = 0;
    out[m++] = 62 << 1, out[m++] = 1;
    int zeros = 0;
    for (size_t i = 0; i < n; i++) {
        if (zeros >= 2 && raw[i] <= 3) {   // emulation prevention, as an encoder writes it
            out[m++] = 3;
            zeros = 0;
        }
        out[m++] = raw[i];
        zeros = raw[i] == 0 ? zeros + 1 : 0;
    }
    if (hard) {   // a first payload byte of zero pairs: 00 00 03 00 inside the header bits' reach is covered above
        out[m++] = 0;
    }
    return m;
}

static size_t slice(uint8_t *out) {   // an ordinary slice NAL (type 1)
    const uint8_t s[] = {0x02, 0x01, 0xd0, 0x11, 0x22, 0x00, 0x00, 0x03, 0x01, 0x55};
    memcpy(out, s, sizeof(s));
    return sizeof(s);
}

static size_t prefixed(uint8_t *pkt, const uint8_t *nal, size_t len, size_t at) {
    pkt[at] = (uint8_t) (len >> 24), pkt[at + 1] = (uint8_t) (len >> 16), pkt[at + 2] = (uint8_t) (len >> 8), pkt[at + 3] = (uint8_t) len;
    memcpy(pkt + at + 4, nal, len);
    return at + 4 + len;
}

static size_t annexb(uint8_t *pkt, const uint8_t *nal, size_t len, size_t at) {
    pkt[at] = 0, pkt[at + 1] = 0, pkt[at + 2] = 0, pkt[at + 3] = 1;
    memcpy(pkt + at + 4, nal, len);
    return at + 4 + len;
}

int main(void) {
    struct sh_stream video = {1}, other = {2};
    uint8_t nal[64], s[64], pkt[256];
    for (int layout = 0; layout < 2; layout++) {
        size_t (*put)(uint8_t *, const uint8_t *, size_t, size_t) = layout ? annexb : prefixed;
        for (unsigned profile = 0; profile < 2; profile++) {
            v7_dovi_reset();
            REQUIRE(v7_dovi_state() == -1);
            const size_t sl = slice(s), rl = rpu(nal, profile, profile == 1);
            size_t n = put(pkt, s, sl, 0);
            v7_dovi_scan(&video, pkt, n);   // a slice alone: nothing yet
            REQUIRE(v7_dovi_state() == -1);
            n = put(pkt, nal, rl, put(pkt, s, sl, 0));   // slice + RPU (the RPU comes last in an access unit)
            v7_dovi_scan(&other, pkt, n);   // another stream's packet does not count
            REQUIRE(v7_dovi_state() == -1);
            v7_dovi_scan(&video, pkt, n);
            REQUIRE(v7_dovi_state() == (profile == 0 ? 1 : 2));
        }
        // no RPU in the first packets: "none" after them, and stays none
        v7_dovi_reset();
        const size_t sl = slice(s);
        const size_t n = put(pkt, s, sl, put(pkt, s, sl, 0));
        for (int i = 0; i < V7_DOVI_PACKETS - 1; i++) v7_dovi_scan(&video, pkt, n);
        REQUIRE(v7_dovi_state() == -1);
        v7_dovi_scan(&video, pkt, n);
        REQUIRE(v7_dovi_state() == 0);
        const size_t rl = rpu(nal, 0, false);
        const size_t m = put(pkt, nal, rl, 0);
        v7_dovi_scan(&video, pkt, m);   // an RPU after the window: not looked for any more
        REQUIRE(v7_dovi_state() == 0);
    }
    // an RPU of another header (rpu_type 0): told apart, never taken for a profile
    v7_dovi_reset();
    uint8_t odd[] = {62 << 1, 1, 0x19, 0x00, 0x12, 0x34, 0x56};
    size_t n = prefixed(pkt, odd, sizeof(odd), 0);
    v7_dovi_scan(&video, pkt, n);
    REQUIRE(v7_dovi_state() == 3);
    // garbage never reads outside the packet (ASan): short packets, a length past the end
    v7_dovi_reset();
    const uint8_t junk[] = {0, 0, 1, 0x7c, 0, 0, 0, 0x40, 0xff};
    for (size_t len = 0; len <= sizeof(junk); len++) v7_dovi_scan(&video, junk, len);
    REQUIRE(v7_dovi_state() == -1 || v7_dovi_state() == 3);
    printf("%s: Dolby Vision RPU recognition\n", fails ? "FAIL" : "ok");
    return fails != 0;
}
