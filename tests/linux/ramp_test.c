/* The two ramps of the 3D rasteriser against the plain formula. They are loops
 * over several accumulators, which GCC 14 has vectorised wrongly. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core_internals.h"
#include "hires_runtime.h"

#define ROWS 22 /* an array of the tables is 0x58 bytes, four for each row */
#define GUARD 0xa5a5a5a5u

static unsigned failures;

static uint32_t next_random(void)
{
    static uint32_t state = 1;

    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return state;
}

static void put16(unsigned char *tables, unsigned array, unsigned row, uint16_t value)
{
    memcpy(tables + array * RECON_3D_ROW_ARRAY + row * 4, &value, sizeof(value));
}

static void put32(unsigned char *tables, unsigned array, unsigned row, uint32_t value)
{
    memcpy(tables + array * RECON_3D_ROW_ARRAY + row * 4, &value, sizeof(value));
}

int main(void)
{
    static uint32_t steps30[257], steps31[257];
    static uint32_t out32[ROWS * 256 + 8], want32[ROWS * 256 + 8];
    static uint16_t out16[ROWS * 256 + 8], want16[ROWS * 256 + 8];
    unsigned char *tables = calloc(16, RECON_3D_ROW_ARRAY);

    for (unsigned i = 1; i <= 256; i++) {
        steps30[i] = 0x40000000u / i;
        steps31[i] = 0x80000000u / i;
    }
    for (unsigned round = 0; round < 1000; round++) {
        size_t pixels = 0;

        memset(out32, 0xa5, sizeof(out32));
        memset(out16, 0xa5, sizeof(out16));
        for (unsigned row = 0; row < ROWS; row++) {
            unsigned width = round < 4 ? row + 1 : next_random() % 256 + 1;
            uint32_t start = next_random() >> 8;
            int32_t change = (int32_t)(next_random() >> 8) - (int32_t)start;
            uint64_t step = (change < 0 ? 0x3fffffffu : 0u) +
                            (uint64_t)((int64_t)change * (int64_t)steps30[width]);

            put16(tables, 9, row, (uint16_t)width);
            put32(tables, 3, row, (uint32_t)change);
            put32(tables, 2, row, start);
            for (unsigned x = 0; x < width; x++, pixels++) {
                want32[pixels] = (uint32_t)((((uint64_t)start << 30) + x * step) >> 30);
                want16[pixels] = (uint16_t)((x * steps31[width]) >> 16);
            }
        }
        gpu2d_compose_gen_row_ramp_q30(out32, tables, ROWS, (const int32_t *)steps30);
        gpu2d_compose_gen_row_ramp_halfword(out16, tables, ROWS, steps31);
        if (memcmp(out32, want32, pixels * sizeof(*out32)) != 0) {
            printf("FAILED: the 32 bit ramp, round %u\n", round);
            failures++;
        }
        if (memcmp(out16, want16, pixels * sizeof(*out16)) != 0) {
            printf("FAILED: the 16 bit ramp, round %u\n", round);
            failures++;
        }
        if (out32[pixels + 4] != GUARD) {
            printf("FAILED: the 32 bit ramp wrote too far, round %u\n", round);
            failures++;
        }
    }
    free(tables);
    printf("ramps: %u failures\n", failures);
    return failures != 0;
}
