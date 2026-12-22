#ifndef SEEDLESS_TEST_SHARED_H
#define SEEDLESS_TEST_SHARED_H

#include <stdint.h>

/* The block in main RAM where the test program leaves its results. The host
 * reads it through nds_main_ram(). */
#define SHARED_ADDRESS 0x02300000u
#define SHARED_OFFSET 0x00300000u
#define SHARED_MAGIC 0x54455354u /* "TEST" */

#define MIX_SEED 0x12345678u
#define MIX_ROUNDS 512u

/* ARM9 checks */
enum {
    CHECK9_ARM,
    CHECK9_THUMB,
    CHECK9_ITCM,
    CHECK9_DIVIDER,
    CHECK9_SQUARE_ROOT,
    CHECK9_DMA,
    CHECK9_TIMER,
    CHECK9_BIOS_DIVIDE,
    CHECK9_BIOS_SQUARE_ROOT,
    CHECK9_BIOS_CRC16,
    CHECK9_BLOCK_TRANSFER,
    CHECK9_DSP,
    CHECK9_REWRITTEN_CODE,
    CHECK9_VRAM,
    CHECK9_COUNT
};

/* ARM7 checks */
enum {
    CHECK7_ARM,
    CHECK7_THUMB,
    CHECK7_DMA,
    CHECK7_BIOS_DIVIDE,
    CHECK7_BIOS_CRC16,
    CHECK7_BACKUP,
    CHECK7_COUNT
};

#define BACKUP_ADDRESS 0x000100u
#define BACKUP_BYTES 16u
#define BACKUP_BYTE(i) ((uint8_t)(0xA5u ^ ((i) * 17u)))

/* Select saves the ARM7's frame number here, four bytes. */
#define SAVED_ADDRESS 0x000200u

typedef struct {
    uint32_t magic9;
    uint32_t magic7;
    uint32_t frames9;
    uint32_t frames7;
    uint32_t passed9;
    uint32_t failed9;
    uint32_t passed7;
    uint32_t failed7;
    uint32_t keys;
    uint32_t mix_arm9;
    uint32_t mix_thumb9;
    uint32_t mix_itcm;
    uint32_t mix_arm7;
    uint32_t mix_thumb7;
    uint32_t dsp[4];
    uint32_t values9[CHECK9_COUNT];
    uint32_t values7[CHECK7_COUNT];
    uint32_t saved;             /* the frame number that was saved last */
} shared_t;

#endif
