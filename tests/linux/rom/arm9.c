/* The ARM9 half of the test program. It checks the processor, the memory
 * system and the arithmetic units, and draws on both screens: tiled and affine
 * backgrounds, sprites and textured 3D cubes. */
#include "mix.h"
#include "shared.h"

#define REG8(a) (*(volatile uint8_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define REG64(a) (*(volatile uint64_t *)(a))
#define SHARED ((volatile shared_t *)SHARED_ADDRESS)

#define DTCM 0x027E0000u
#define ITCM 0x01000000u
#define IRQ_VBLANK 1u
#define RGB(r, g, b) ((uint16_t)((r) | (g) << 5 | (b) << 10))

uint32_t bios_divide(int32_t numerator, int32_t denominator);
uint32_t bios_square_root(uint32_t value);
uint32_t bios_crc16(uint32_t start, const void *data, uint32_t bytes);
void wait_vblank(void);
void block_copy(uint32_t *to, const uint32_t *from);
void dsp(uint32_t *results, uint32_t a, uint32_t b);
void code_written(void);

static const uint8_t crc_text[12] __attribute__((aligned(4))) = "123456789";
static uint32_t copy_from[64], copy_to[64];
static uint32_t code[4];
static uint16_t wave[193] __attribute__((aligned(4)));
static uint32_t cube_list[2][160] __attribute__((aligned(32)));
static uint32_t cube_words[2];

static void interrupt(void)
{
    uint32_t flags = REG32(0x04000210) & REG32(0x04000214);
    REG32(0x04000214) = flags;
    REG32(DTCM + 0x3FF8) |= flags;
}

static void result(uint32_t check, uint32_t value, int good)
{
    SHARED->values9[check] = value;
    if (good)
        SHARED->passed9 |= 1u << check;
    else
        SHARED->failed9 |= 1u << check;
}

static __attribute__((noipa, target("arm"))) uint32_t mix_arm(uint32_t seed, uint32_t rounds)
{
    return mix(seed, rounds);
}

static __attribute__((noipa, target("thumb"))) uint32_t mix_thumb(uint32_t seed, uint32_t rounds)
{
    return mix(seed, rounds);
}

static void check_processor(void)
{
    uint32_t arm = mix_arm(MIX_SEED, MIX_ROUNDS);
    uint32_t thumb = mix_thumb(MIX_SEED, MIX_ROUNDS);
    uint32_t bad = 0;

    SHARED->mix_arm9 = arm;
    result(CHECK9_ARM, arm, 1);
    SHARED->mix_thumb9 = thumb;
    result(CHECK9_THUMB, thumb, thumb == arm);

    /* The ARM version again from the instruction TCM. The function is
     * position independent apart from its literal pool, which follows it. */
    const volatile uint32_t *source = (const volatile uint32_t *)(uintptr_t)mix_arm;
    for (uint32_t i = 0; i < 256; i++)
        REG32(ITCM + i * 4) = source[i];
    code_written();
    uint32_t itcm = ((uint32_t (*)(uint32_t, uint32_t))(uintptr_t)ITCM)(MIX_SEED, MIX_ROUNDS);
    SHARED->mix_itcm = itcm;
    result(CHECK9_ITCM, itcm, itcm == arm);

    for (uint32_t i = 0; i < 15; i++)
        ((volatile uint32_t *)copy_from)[i] = 0x11111111u * (i + 1) ^ i;
    block_copy(copy_to, copy_from);
    for (uint32_t i = 0; i < 15; i++)
        bad += ((volatile uint32_t *)copy_to)[i] != (0x11111111u * (i + 1) ^ i);
    result(CHECK9_BLOCK_TRANSFER, bad, bad == 0);

    /* clz, smulbt, smlawb and smultb, by the definitions in the ARM manual; the
     * value has a bit for each wrong one. The recompiler leaves out QADD, QSUB,
     * QDADD, QDSUB and SMLALxy on every platform, so they are not tested. */
    static const uint32_t wanted[4] = { 0x00000001, 0x014B5A90, 0xC14C5175, 0x014B5A90 };
    uint32_t results[4];
    dsp(results, 0x7FFF1234u, 0x12348001u);
    bad = 0;
    for (uint32_t i = 0; i < 4; i++) {
        SHARED->dsp[i] = ((volatile uint32_t *)results)[i];
        bad |= (uint32_t)(((volatile uint32_t *)results)[i] != wanted[i]) << i;
    }
    result(CHECK9_DSP, bad, bad == 0);

    /* Code that is written, run and written again. */
    bad = 0;
    for (uint32_t i = 1; i <= 16; i++) {
        ((volatile uint32_t *)code)[0] = 0xE3A00000u | i;       /* mov r0, #i */
        ((volatile uint32_t *)code)[1] = 0xE2800000u | i * 2;   /* add r0, r0, #2i */
        ((volatile uint32_t *)code)[2] = 0xE12FFF1Eu;           /* bx lr */
        code_written();
        bad += ((uint32_t (*)(void))(uintptr_t)code)() != i * 3;
    }
    result(CHECK9_REWRITTEN_CODE, bad, bad == 0);
}

static void check_units(void)
{
    uint32_t bad = 0, value;

    REG16(0x04000280) = 1;                      /* 64 / 32 bits */
    REG64(0x04000290) = 0x123456789ABCDEFull;
    REG64(0x04000298) = 1000003;
    while (REG16(0x04000280) & 0x8000)
        ;
    result(CHECK9_DIVIDER, REG32(0x040002A0),
           REG64(0x040002A0) == 0x123456789ABCDEFull / 1000003 &&
           REG64(0x040002A8) == 0x123456789ABCDEFull % 1000003);

    REG16(0x040002B0) = 1;                      /* 64 bits */
    REG64(0x040002B8) = 1000000007ull * 1000000007ull + 5;
    while (REG16(0x040002B0) & 0x8000)
        ;
    value = REG32(0x040002B4);
    result(CHECK9_SQUARE_ROOT, value, value == 1000000007u);

    for (uint32_t i = 0; i < 64; i++)
        ((volatile uint32_t *)copy_from)[i] = i * 0x01020304u;
    REG32(0x040000D4) = (uint32_t)(uintptr_t)copy_from;
    REG32(0x040000D8) = (uint32_t)(uintptr_t)copy_to;
    REG32(0x040000DC) = 0x84000000u | 64u;
    while (REG32(0x040000DC) & 0x80000000u)
        ;
    for (uint32_t i = 0; i < 64; i++)
        bad += ((volatile uint32_t *)copy_to)[i] != i * 0x01020304u;
    result(CHECK9_DMA, bad, bad == 0);

    /* One frame is 560190 bus cycles, 8753 steps of a timer that counts every
     * 64; the second timer counts the overflows of the first. */
    wait_vblank();
    REG16(0x04000100) = 0xFF00;
    REG16(0x04000104) = 0;
    REG16(0x04000106) = 0x0084;
    REG16(0x04000102) = 0x0081;
    wait_vblank();
    REG16(0x04000102) = 0;
    value = REG16(0x04000104) * 256u + REG16(0x04000100) - 0xFF00u;
    REG16(0x04000106) = 0;
    result(CHECK9_TIMER, value, value > 8700 && value < 8800);

    value = bios_divide(100003, 97);
    result(CHECK9_BIOS_DIVIDE, value, value == 1030u + (93u << 16));
    value = bios_square_root(1000000);
    result(CHECK9_BIOS_SQUARE_ROOT, value, value == 1000);
    value = bios_crc16(0xFFFF, crc_text, 8);
    result(CHECK9_BIOS_CRC16, value, value == 0x37DD);
}

/* A cube is a command list that DMA sends to the geometry engine: one command
 * to a word, followed by its parameters. */
static uint32_t *vertex(uint32_t *list, uint32_t s, uint32_t t, int x, int y, int z)
{
    *list++ = 0x22;
    *list++ = (s << 4) | (t << 4) << 16;
    *list++ = 0x24;
    *list++ = ((uint32_t)x & 1023) | ((uint32_t)y & 1023) << 10 | ((uint32_t)z & 1023) << 20;
    return list;
}

static void build_cube(uint32_t which, uint32_t texture, uint32_t palette, uint32_t attributes)
{
    static const int8_t faces[6][4][3] = {
        { { -1, 1, 1 }, { -1, -1, 1 }, { 1, -1, 1 }, { 1, 1, 1 } },
        { { 1, 1, -1 }, { 1, -1, -1 }, { -1, -1, -1 }, { -1, 1, -1 } },
        { { -1, 1, -1 }, { -1, -1, -1 }, { -1, -1, 1 }, { -1, 1, 1 } },
        { { 1, 1, 1 }, { 1, -1, 1 }, { 1, -1, -1 }, { 1, 1, -1 } },
        { { -1, 1, -1 }, { -1, 1, 1 }, { 1, 1, 1 }, { 1, 1, -1 } },
        { { -1, -1, 1 }, { -1, -1, -1 }, { 1, -1, -1 }, { 1, -1, 1 } },
    };
    static const uint16_t colours[6] = {
        RGB(31, 31, 31), RGB(31, 12, 12), RGB(12, 31, 12),
        RGB(12, 16, 31), RGB(31, 31, 8), RGB(8, 31, 31),
    };
    uint32_t *list = cube_list[which];

    *list++ = 0x29; *list++ = attributes;
    *list++ = 0x2A; *list++ = texture;
    *list++ = 0x2B; *list++ = palette;
    *list++ = 0x40; *list++ = 1;                /* quads */
    for (uint32_t face = 0; face < 6; face++) {
        *list++ = 0x20; *list++ = colours[face];
        for (uint32_t corner = 0; corner < 4; corner++)
            list = vertex(list, corner >= 2 ? 16 : 0, corner == 1 || corner == 2 ? 16 : 0,
                          faces[face][corner][0] * 24, faces[face][corner][1] * 24,
                          faces[face][corner][2] * 24);
    }
    *list++ = 0x41;
    cube_words[which] = (uint32_t)(list - cube_list[which]);
}

static void fill16(uint32_t address, uint32_t count, uint16_t value)
{
    while (count--) {
        REG16(address) = value;
        address += 2;
    }
}

static void check_vram(void)
{
    uint32_t bad = 0;
    REG8(0x04000240) = 0x80;                    /* bank A for the processor */
    for (uint32_t i = 0; i < 0x20000; i += 508)
        REG32(0x06800000 + i) = i ^ 0x5A5A5A5Au;
    for (uint32_t i = 0; i < 0x20000; i += 508)
        bad += REG32(0x06800000 + i) != (i ^ 0x5A5A5A5Au);
    result(CHECK9_VRAM, bad, bad == 0);
}

static void set_up_screens(void)
{
    REG16(0x04000304) = 0x820F;                 /* all engines, main on top */
    REG8(0x04000240) = 0x81;                    /* A: main backgrounds */
    REG8(0x04000241) = 0x80;                    /* B: processor, for textures */
    REG8(0x04000242) = 0x84;                    /* C: sub backgrounds */
    REG8(0x04000243) = 0x84;                    /* D: sub sprites */
    REG8(0x04000244) = 0x82;                    /* E: main sprites */
    REG8(0x04000245) = 0x80;                    /* F: processor, for texture palettes */

    /* Textures: a 16x16 direct colour pattern, then a 16x16 one with 16
     * colours; its palette is in bank F. */
    for (uint32_t y = 0; y < 16; y++)
        for (uint32_t x = 0; x < 16; x++)
            REG16(0x06820000 + (y * 16 + x) * 2) =
                (uint16_t)(0x8000 | ((x ^ y) & 4 ? RGB(31, 31, 31) : RGB(8 + x, 8 + y, 20)));
    for (uint32_t i = 0; i < 64; i++)
        REG16(0x06820200 + i * 2) = (uint16_t)(0x3210u + 0x1111u * ((i >> 2) & 15u) * ((i & 3u) + 1u));
    for (uint32_t i = 0; i < 16; i++)
        REG16(0x06890000 + i * 2) = RGB(i * 2, 31 - i, 31 - i * 2);
    REG8(0x04000241) = 0x83;                    /* B: textures */
    REG8(0x04000245) = 0x83;                    /* F: texture palettes */

    /* Palettes: backdrop, tile colours, sprite colours */
    for (uint32_t engine = 0; engine < 2; engine++) {
        uint32_t base = 0x05000000 + engine * 0x400;
        for (uint32_t i = 0; i < 256; i++) {
            REG16(base + i * 2) = RGB((i * 7) & 31, (i * 3 + engine * 8) & 31, (31 - i) & 31);
            REG16(base + 0x200 + i * 2) = RGB(31 - (i & 15), (i * 5) & 31, 31);
        }
        REG16(base) = engine ? RGB(4, 10, 4) : RGB(2, 2, 10);
    }

    /* 16 tiles of 4 bits a pixel and a map that uses them, both engines */
    for (uint32_t engine = 0; engine < 2; engine++) {
        uint32_t base = 0x06000000 + engine * 0x00200000;
        fill16(base, 0x2000, 0);
        for (uint32_t tile = 0; tile < 16; tile++)
            for (uint32_t row = 0; row < 8; row++) {
                uint32_t pixels = 0;
                for (uint32_t x = 0; x < 8; x++)
                    if (((x + row) & 7) < 4 || x == tile / 2)
                        pixels |= ((tile + x) % 15u + 1u) << (x * 4);
                REG32(base + tile * 32 + row * 4) = pixels;
            }
        for (uint32_t i = 0; i < 1024; i++)
            REG16(base + 0x2000 + i * 2) = (uint16_t)(((i + (i >> 5)) & 15) | ((i >> 5) & 15) << 12 |
                                                      (i & 3) << 10);
    }

    /* An affine background with 256 colours on the sub screen: tiles at
     * 0x4000, a 32x32 map at 0x3000 */
    for (uint32_t tile = 0; tile < 4; tile++)
        for (uint32_t i = 0; i < 32; i++) {
            uint32_t x = (i & 3) * 2, y = i >> 2;
            uint32_t inside = (x < 6 && y > 1 && y < 7) || tile == 3;
            uint32_t colour = inside ? 32 + tile * 40 + y * 4 : 0;
            REG16(0x06204000 + tile * 64 + i * 2) = (uint16_t)(colour | (inside ? colour + 1 : 0) << 8);
        }
    for (uint32_t i = 0; i < 512; i++)
        REG16(0x06203000 + i * 2) = (uint16_t)((i & 3) | ((i + (i >> 4) + 1) & 3) << 8);

    /* 32x32 sprites */
    for (uint32_t engine = 0; engine < 2; engine++) {
        uint32_t base = 0x06400000 + engine * 0x00200000;
        for (uint32_t i = 0; i < 256; i++)
            REG16(base + i * 2) = (uint16_t)(0x1111u * (1 + (i >> 4) % 15u) ^ (i & 1 ? 0x0220 : 0));
        for (uint32_t i = 0; i < 128; i++)
            REG16(0x07000000 + engine * 0x400 + i * 8) = 0x0200;    /* hidden */
    }

    for (uint32_t i = 0; i < 193; i++) {
        uint32_t t = i & 63;
        wave[i] = (uint16_t)(t < 32 ? t : 64 - t);
    }

    REG16(0x0400000A) = 0x0401;                 /* main BG1: map 4, priority 1 */
    REG16(0x04001008) = 0x0402;                 /* sub BG0: map 4, priority 2 */
    REG16(0x0400100E) = 0x4685;                 /* sub BG3: affine, tiles 1, map 6 */
    REG16(0x04001050) = 0x2148;                 /* sub: BG3 blends with BG0 */
    REG16(0x04001052) = 0x080A;
    REG32(0x04000000) = 0x00011318;             /* mode 0: 3D, BG1, sprites */
    REG32(0x04001000) = 0x00011911;             /* mode 1: BG0, BG3, sprites */
}

static void matrix_perspective(void)
{
    static const int32_t projection[16] = {
        4608, 0, 0, 0,
        0, 6144, 0, 0,
        0, 0, -4642, -4096,
        0, 0, -4369, 0,
    };
    REG32(0x04000440) = 0;
    for (uint32_t i = 0; i < 16; i++)
        REG32(0x04000458) = (uint32_t)projection[i];
    REG32(0x04000440) = 2;
}

static void set_up_3d(void)
{
    REG16(0x04000060) = 0x0019;                 /* textures, antialiasing, blending */
    REG32(0x04000350) = 0x3F000000;             /* clear to transparent, ID 63 */
    REG16(0x04000354) = 0x7FFF;
    REG32(0x04000580) = 0xBFFF0000;             /* 256x192 */
    matrix_perspective();
    build_cube(0, 0x1C900000u | 0x00030000u, 0, 0x001F0080u);
    build_cube(1, 0x0C900000u | 0x00030000u | (0x200u >> 3), 0, 0x01120080u);
}

static void draw_cubes(int32_t sine, int32_t cosine)
{
    for (int32_t i = 0; i < 12; i++) {
        const int32_t column = i % 4, row = i / 4;
        const int32_t s = i & 1 ? -sine : sine;
        const int32_t turn[9] = {
            cosine, (s * s) >> 12, (s * cosine) >> 12,
            0, cosine, -s,
            -s, (cosine * s) >> 12, (cosine * cosine) >> 12,
        };
        REG32(0x04000454) = 0;                  /* identity */
        REG32(0x04000470) = (uint32_t)(column * 4096 - 6144);
        REG32(0x04000470) = (uint32_t)(4096 - row * 4096);
        REG32(0x04000470) = (uint32_t)(-3 * 4096 - i * 200);
        for (uint32_t n = 0; n < 9; n++)
            REG32(0x04000468) = (uint32_t)turn[n];
        REG32(0x040000B0) = (uint32_t)(uintptr_t)cube_list[i & 1];
        REG32(0x040000B4) = 0x04000400;
        REG32(0x040000B8) = 0xBC400000u | cube_words[i & 1];
        while (REG32(0x040000B8) & 0x80000000u)
            ;
    }
    REG32(0x04000540) = 0;                      /* swap buffers */
}

static void draw_sprites(uint32_t frame)
{
    for (uint32_t engine = 0; engine < 2; engine++) {
        uint32_t base = 0x07000000 + engine * 0x400;
        for (uint32_t i = 0; i < 16; i++) {
            uint32_t x = (frame * (1 + (i & 3)) + i * 37) & 255;
            uint32_t y = (frame * (1 + (i & 1)) / 2 + i * 23) % 160;
            /* the odd ones rotate */
            REG16(base + i * 8) = (uint16_t)(y | (i & 1 ? 0x0100 : 0));
            REG16(base + i * 8 + 2) = (uint16_t)(x | 0x8000 | (i & 1 ? 0 : (i & 2) << 11));
            REG16(base + i * 8 + 4) = (uint16_t)((i & 15) << 12 | (i & 1) << 10);
        }
    }
}

int main(void)
{
    int32_t sine = 0, cosine = 4096;
    uint32_t frame = 0;

    for (uint32_t i = 0; i < sizeof(shared_t) / 4; i++)
        REG32(SHARED_ADDRESS + i * 4) = 0;
    REG16(0x04000204) |= 0x0880;                /* cartridge slots to the ARM7 */

    REG32(DTCM + 0x3FFC) = (uint32_t)(uintptr_t)interrupt;
    REG32(DTCM + 0x3FF8) = 0;
    REG16(0x04000004) = 8;                      /* VBlank interrupt */
    REG32(0x04000214) = 0xFFFFFFFFu;
    REG32(0x04000210) = IRQ_VBLANK;
    REG32(0x04000208) = 1;
    SHARED->magic9 = SHARED_MAGIC;

    check_processor();
    check_units();
    check_vram();
    set_up_screens();
    set_up_3d();

    for (;;) {
        draw_cubes(sine, cosine);
        wait_vblank();

        /* a wave on BG1 by HBlank DMA, two bytes for each line */
        REG32(0x040000BC + 8) = 0;
        REG32(0x040000BC) = (uint32_t)(uintptr_t)&wave[1];
        REG32(0x040000BC + 4) = 0x04000014;
        REG32(0x040000BC + 8) = 0x92400001u;
        REG16(0x04000014) = wave[0];
        REG16(0x04000016) = (uint16_t)frame;
        REG16(0x04001010) = (uint16_t)(frame / 2);
        REG16(0x04001030) = (uint16_t)(cosine >> 4);
        REG16(0x04001032) = (uint16_t)(sine >> 4);
        REG16(0x04001034) = (uint16_t)(-sine >> 4);
        REG16(0x04001036) = (uint16_t)(cosine >> 4);
        REG32(0x04001038) = (uint32_t)((128 << 8) - (cosine >> 4) * 128 - (sine >> 4) * 96);
        REG32(0x0400103C) = (uint32_t)((128 << 8) + (sine >> 4) * 128 - (cosine >> 4) * 96);
        for (uint32_t engine = 0; engine < 2; engine++) {
            uint32_t base = 0x07000000 + engine * 0x400;
            REG16(base + 6) = (uint16_t)(cosine >> 4);
            REG16(base + 14) = (uint16_t)(-sine >> 4);
            REG16(base + 22) = (uint16_t)(sine >> 4);
            REG16(base + 30) = (uint16_t)(cosine >> 4);
        }
        draw_sprites(frame);

        sine += cosine >> 5;                    /* a turn in about 200 frames */
        cosine -= sine >> 5;
        frame++;
        SHARED->keys = ~REG16(0x04000130) & 0x3FF;
        SHARED->frames9 = frame;
        if ((frame & 31) == 0 && mix_thumb(frame, 64) != mix_arm(frame, 64))
            result(CHECK9_THUMB, frame, 0);
    }
}
