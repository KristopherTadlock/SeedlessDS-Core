/* The ARM7 half of the test program: sound, save memory and the same
 * calculations as the ARM9. */
#include "mix.h"
#include "shared.h"

#define REG8(a) (*(volatile uint8_t *)(a))
#define REG16(a) (*(volatile uint16_t *)(a))
#define REG32(a) (*(volatile uint32_t *)(a))
#define SHARED ((volatile shared_t *)SHARED_ADDRESS)

#define IRQ_VBLANK 1u
#define KEY_SELECT 4u

uint32_t bios_divide(int32_t numerator, int32_t denominator);
uint32_t bios_crc16(uint32_t start, const void *data, uint32_t bytes);
void wait_vblank(void);

static const uint8_t crc_text[12] __attribute__((aligned(4))) = "123456789";
static int8_t wave[64] __attribute__((aligned(4)));
static uint8_t adpcm[4 + 256] __attribute__((aligned(4)));
static uint32_t copy_from[32], copy_to[32];

static void interrupt(void)
{
    uint32_t flags = REG32(0x04000210) & REG32(0x04000214);
    REG32(0x04000214) = flags;
    REG32(0x0380FFF8) |= flags;
}

static void result(uint32_t check, uint32_t value, int good)
{
    SHARED->values7[check] = value;
    if (good)
        SHARED->passed7 |= 1u << check;
    else
        SHARED->failed7 |= 1u << check;
}

static __attribute__((noipa, target("arm"))) uint32_t mix_arm(uint32_t seed, uint32_t rounds)
{
    return mix(seed, rounds);
}

static __attribute__((noipa, target("thumb"))) uint32_t mix_thumb(uint32_t seed, uint32_t rounds)
{
    return mix(seed, rounds);
}

static uint8_t backup_byte(uint8_t value, int last)
{
    REG16(0x040001A0) = last ? 0xA000 : 0xA040;
    REG16(0x040001A2) = value;
    while (REG16(0x040001A0) & 0x80)
        ;
    return (uint8_t)REG16(0x040001A2);
}

static void backup_command(uint8_t command, uint32_t address)
{
    backup_byte(command, 0);
    backup_byte((uint8_t)(address >> 16), 0);
    backup_byte((uint8_t)(address >> 8), 0);
    backup_byte((uint8_t)address, 0);
}

static void backup_write(uint32_t address, const uint8_t *data, uint32_t bytes)
{
    backup_byte(0x06, 1);                       /* write enable */
    backup_command(0x0A, address);              /* page write */
    for (uint32_t i = 0; i < bytes; i++)
        backup_byte(data[i], i == bytes - 1);
    for (uint32_t i = 0; i < 100000; i++) {     /* wait until it is written */
        backup_byte(0x05, 0);
        if (!(backup_byte(0, 1) & 1))
            break;
    }
}

static void check_backup(void)
{
    uint8_t data[BACKUP_BYTES];
    uint32_t bad = 0;

    for (uint32_t i = 0; i < BACKUP_BYTES; i++)
        data[i] = BACKUP_BYTE(i);
    backup_write(BACKUP_ADDRESS, data, BACKUP_BYTES);
    backup_command(0x03, BACKUP_ADDRESS);
    for (uint32_t i = 0; i < BACKUP_BYTES; i++)
        bad += backup_byte(0, i == BACKUP_BYTES - 1) != BACKUP_BYTE(i);
    REG16(0x040001A0) = 0;
    result(CHECK7_BACKUP, bad, bad == 0);
}

static void start_channel(uint32_t channel, uint32_t control, const void *data,
                          uint32_t rate, uint32_t loop_words, uint32_t words)
{
    uint32_t base = 0x04000400 + channel * 16;
    REG32(base) = 0;
    REG32(base + 4) = (uint32_t)(uintptr_t)data;
    REG16(base + 8) = (uint16_t)(0u - 16756991u / rate);
    REG16(base + 10) = (uint16_t)loop_words;
    REG32(base + 12) = words;
    REG32(base) = control | 0x80000000u;
}

static void start_sound(void)
{
    uint32_t seed = MIX_SEED;

    for (uint32_t i = 0; i < 64; i++)
        wave[i] = (int8_t)(i < 32 ? -96 + (int)i * 6 : 96 - (int)(i - 32) * 6);
    adpcm[0] = 0;                               /* first sample 0, step 40 */
    adpcm[1] = 0;
    adpcm[2] = 40;
    adpcm[3] = 0;
    for (uint32_t i = 4; i < sizeof adpcm; i++) {
        seed = seed * 1103515245u + 12345u;
        adpcm[i] = (uint8_t)((seed >> 16) & 0x77u) | (uint8_t)((i & 8u) ? 0x88u : 0u);
    }

    REG16(0x04000304) = 1;                      /* sound power */
    REG16(0x04000504) = 0x200;                  /* bias */
    REG16(0x04000500) = 0x807F;                 /* on, full volume */
    /* PCM8 triangle on the left, IMA-ADPCM on the right, a square wave in the
     * middle, noise underneath. */
    start_channel(0, 0x08000000u | 0x7Fu, wave, 28160, 0, 16);
    start_channel(1, 0x48000000u | 0x007F0000u | 0x60u, adpcm, 16000, 1, 64);
    start_channel(8, 0x63000000u | 0x00400000u | 0x30u, 0, 3520, 0, 0);
    start_channel(14, 0x60000000u | 0x00400000u | 0x10u, 0, 8000, 0, 0);
}

int main(void)
{
    const uint32_t wanted = mix_arm(MIX_SEED, MIX_ROUNDS);
    uint32_t frames = 0, held = 0;

    REG32(0x0380FFFC) = (uint32_t)(uintptr_t)interrupt;
    REG32(0x0380FFF8) = 0;
    REG16(0x04000004) = 8;                      /* VBlank interrupt */
    REG32(0x04000214) = 0xFFFFFFFFu;
    REG32(0x04000210) = IRQ_VBLANK;
    REG32(0x04000208) = 1;

    while (SHARED->magic9 != SHARED_MAGIC)
        wait_vblank();
    SHARED->magic7 = SHARED_MAGIC;

    SHARED->mix_arm7 = wanted;
    result(CHECK7_ARM, wanted, 1);
    {
        uint32_t thumb = mix_thumb(MIX_SEED, MIX_ROUNDS);
        SHARED->mix_thumb7 = thumb;
        result(CHECK7_THUMB, thumb, thumb == wanted);
    }
    {
        uint32_t bad = 0;
        for (uint32_t i = 0; i < 32; i++)
            ((volatile uint32_t *)copy_from)[i] = i * 0x01010101u;
        REG32(0x040000D4) = (uint32_t)(uintptr_t)copy_from;
        REG32(0x040000D8) = (uint32_t)(uintptr_t)copy_to;
        REG32(0x040000DC) = 0x84000000u | 32u;
        while (REG32(0x040000DC) & 0x80000000u)
            ;
        for (uint32_t i = 0; i < 32; i++)
            bad += ((volatile uint32_t *)copy_to)[i] != i * 0x01010101u;
        result(CHECK7_DMA, bad, bad == 0);
    }
    {
        uint32_t value = bios_divide(100003, 97);
        result(CHECK7_BIOS_DIVIDE, value, value == 1030u + (93u << 16));
    }
    {
        uint32_t value = bios_crc16(0xFFFF, crc_text, 8);
        result(CHECK7_BIOS_CRC16, value, value == 0x37DD);
    }
    check_backup();
    start_sound();

    for (;;) {
        wait_vblank();
        frames++;
        SHARED->frames7 = frames;
        {
            uint32_t keys = SHARED->keys;
            if (keys & ~held & KEY_SELECT) {
                const uint8_t data[4] = { (uint8_t)frames, (uint8_t)(frames >> 8), (uint8_t)(frames >> 16),
                                          (uint8_t)(frames >> 24) };
                backup_write(SAVED_ADDRESS, data, 4);
                REG16(0x040001A0) = 0;
                SHARED->saved = frames;
            }
            held = keys;
        }
        /* a slow siren on the square channel */
        REG16(0x04000488) = (uint16_t)(0u - (16756991u / 3520u) + ((frames & 63u) << 4));
        if ((frames & 31u) == 0 &&
            mix_thumb(frames, 64) != mix_arm(frames, 64))
            result(CHECK7_THUMB, frames, 0);
    }
}
