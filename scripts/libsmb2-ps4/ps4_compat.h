/* V7 Player: included before every libsmb2 source on the PS4 (scripts/build-libsmb2.sh). OpenOrbis' <endian.h> (musl)
 * does not declare glibc's __bswap_16/32/64, which libsmb2's portable-endian.h maps the byte swaps to on PS4_PLATFORM:
 * without these, the compiler would assume an int-returning function nobody defines (a failed link at best). */
#ifndef V7_LIBSMB2_PS4_COMPAT_H
#define V7_LIBSMB2_PS4_COMPAT_H
#include <stdint.h>
static inline uint16_t __bswap_16(uint16_t x) { return __builtin_bswap16(x); }
static inline uint32_t __bswap_32(uint32_t x) { return __builtin_bswap32(x); }
static inline uint64_t __bswap_64(uint64_t x) { return __builtin_bswap64(x); }
#endif
