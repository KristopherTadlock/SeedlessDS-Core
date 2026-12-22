#ifndef SEEDLESS_TEST_MIX_H
#define SEEDLESS_TEST_MIX_H

#include <stdint.h>

/* One calculation, compiled as ARM and THUMB code for both processors and for
 * the host: every result has to be the same. It only uses operations that C
 * defines completely. */
static inline __attribute__((always_inline)) uint32_t mix(uint32_t seed, uint32_t rounds)
{
    uint8_t bytes[16];
    uint32_t a = seed, b = ~seed, c = 0x9E3779B9u;
    uint64_t wide = seed;

    for (uint32_t i = 0; i < 16; i++)
        bytes[i] = (uint8_t)(seed >> (i & 7u));
    for (uint32_t i = 0; i < rounds; i++) {
        uint32_t shift = (b & 15u) + 1u;
        a += (b << shift) ^ (c >> (shift + 3u));
        b = (a >> shift) | (a << (32u - shift));
        c ^= (uint32_t)((int32_t)a >> (shift & 7u));
        wide = wide * 6364136223846793005ull + b;
        c += (uint32_t)(wide >> 33);
        bytes[i & 15u] = (uint8_t)(bytes[i & 15u] + a);
        a ^= (uint32_t)(int32_t)(int8_t)bytes[(i + 5u) & 15u];
        b += (uint32_t)(int32_t)(int16_t)(uint16_t)(c ^ a);
        if (a > b)
            c -= a * 3u;
        else if ((int32_t)a < (int32_t)c)
            b ^= c * 7u;
        if ((i & 3u) == 2u)
            a = (a & 0x00FF00FFu) << 8 | (a & 0xFF00FF00u) >> 8;
    }
    return a ^ b ^ c ^ (uint32_t)wide ^ (uint32_t)(wide >> 32);
}

#endif
