#include <stdint.h>
#include <string.h>
#include "hires_runtime.h"
#include "blob_symbols.h"
#include "core/nds_state.h"
#include "platform/audio.h"
#include "seedlessds/platform.h"
#include "frontend/audio_out.h"
#include "frontend/mic_default_sample.h"
#include "frontend/audio_out_silence.h"
#include "core_internals.h"
#include "mem_access.h"

void audio_out_unmute_and_resume(spu_t *spu);

int32_t audio_out_mode = 2;
uint32_t audio_out_enabled = 1;
float audio_out_volume = 4.0f;
platform_audio_t platform_audio_state;
atomic_int platform_audio_mic_waiting;


void audio_out_queue_callback(void *caller, void *context) {
    unsigned int flag;
    unsigned int increment;
    uint64_t accumulator;
    unsigned int counter;

    (void)caller;
    (void)context;

    flag = PLATFORM_AUDIO->closed;
    if (flag != 0) {
        return;
    }

    increment = PLATFORM_AUDIO->buffer_samples;
    accumulator = PLATFORM_AUDIO->accumulated;
    accumulator = accumulator + (uint64_t)increment;
    PLATFORM_AUDIO->accumulated = accumulator;

    counter = PLATFORM_AUDIO->queued;

    if ((int)counter > 0) {
        PLATFORM_AUDIO->queued = counter - 1;
        return;
    }

    platform_audio_enqueue(PLATFORM_AUDIO, audio_out_silence, increment << 1);
}

void audio_out_set_mode_word(uint32_t a0) {
    audio_out_mode = (int32_t)a0;
}

void audio_out_set_runtime_flag(uint32_t a0) {
    PLATFORM_AUDIO->mic_enabled = a0;
}

void audio_out_set_enabled_flag(uint32_t a0) {
    audio_out_enabled = a0;
}

void audio_out_set_volume_level(int32_t level) {

    int32_t v = (level < 3) ? level : 3;
    v = v & ~(v >> 31);

    static const uint8_t volume_levels[4] = { 0x02, 0x04, 0x08, 0x10 };
    uint8_t raw = volume_levels[(uint32_t)v];
    audio_out_volume = (float)raw;
}

long audio_out_set_runtime_word(long a0) {
    PLATFORM_AUDIO->sound_disabled = (uint32_t)a0;
    return a0;
}

int audio_out_start(unsigned char *machine) {

    platform_audio_t *g = PLATFORM_AUDIO;
    unsigned char *out = (unsigned char *)&((spu_t *)machine)->mixer.output_capacity;

    ((void *(*)(void *, int, unsigned long))sym_libc_memset)(g, 0, 0x1e038);

    static const uint32_t audio_out_buffer_count[4]   = { 4u, 4u, 3u, 4u };
    static const uint32_t audio_out_buffer_samples[4] = { 1470u, 2940u, 5880u, 5880u };

    int32_t which = audio_out_mode;
    uint32_t a, b;
    if ((uint32_t)which > 3) {
        a = 3; b = 0x16f8;
    } else {
        a = audio_out_buffer_count[which];
        b = audio_out_buffer_samples[which];
    }
    g->buffer_count = a;
    g->buffer_samples = b;
    g->mic_started = 0;

    platform_audio_open(g);

    ((void *(*)(void *, int, unsigned long))sym_libc_memset)(g->buffers, 0, sizeof g->buffers);

    uint32_t n = g->buffer_count;
    if (n != 0) {
        unsigned char *value = g->buffers;
        for (uint64_t i = 0; i < n; i++) {
            g->buffer_fill[i] = 0;
            platform_audio_enqueue(g, value, g->buffer_samples << 1);
            n = g->buffer_count;
            value += 0x2df0;
        }
    }

    uint32_t v = g->buffer_samples;
    g->buffer_index = 0;
    *(uint16_t *)(out + 13) = 0x100;
    *(uint32_t *)out = v;
    *(uint8_t *)(out + 15) = 1;
    *(uint8_t *)(out + 11) = 0;
    g->active = 1;
    g->accumulated = 0;
    g->queued = 0;
    g->mic_samples = (void *)mic_default_sample;
    g->mic_sample_index = 0;
    return 0;
}

int audio_out_stop_and_mute(spu_t *spu) {
    platform_audio_t *bl = PLATFORM_AUDIO;

    if (bl->active != 0) {
        bl->closed = 1;

        platform_audio_clear(bl);
        platform_audio_play(bl, 0);

        ((void *(*)(void *, int, unsigned long))sym_libc_memset)(
            bl->buffers, 0, sizeof bl->buffers);

        if (bl->mic_started != 0) {
            if (platform_audio_mic_ready(bl)) {
                platform_audio_mic_record(bl, 0);
                platform_audio_mic_clear(bl);
            }
        }
    }

    spu->mixer.muted = 1;
    return 0;
}

void audio_out_resume_after_stop(spu_t *spu, uint32_t stop_result)
{

    if (stop_result != 0)
        return;

    audio_out_unmute_and_resume(spu);
}

typedef void *(*fn_memset)(void *, int, size_t);

void audio_out_flush_queues(void)
{

    if (PLATFORM_AUDIO->active == 0)
        return;

    PLATFORM_AUDIO->closed = 1;

    platform_audio_clear(PLATFORM_AUDIO);
    platform_audio_play(PLATFORM_AUDIO, 0);

    ((fn_memset)sym_libc_memset)(PLATFORM_AUDIO->buffers, 0,
                                       sizeof PLATFORM_AUDIO->buffers);

    if (PLATFORM_AUDIO->mic_started == 0)
        return;

    if (!platform_audio_mic_ready(PLATFORM_AUDIO))
        return;

    platform_audio_mic_record(PLATFORM_AUDIO, 0);
    platform_audio_mic_clear(PLATFORM_AUDIO);
}

void audio_out_set_volume_db(uint32_t vol) {

    uint16_t *dst = &PLATFORM_AUDIO->volume_millibel;

    uint32_t v = (vol < 100) ? vol : 100u;
    if (v == 0) { *dst = 0x8000; return; }

    union { uint32_t u; float f; } hundred;   hundred.u = 0x42c80000u;
    union { uint64_t u; double d; } twothousand; twothousand.u = 0x409f400000000000ull;

    float s = (float)v / hundred.f;
    double d = ((double (*)(double))sym_libc_log10)((double)s);
    d *= twothousand.d;
    *dst = (uint16_t)(int32_t)(float)d;
}

void audio_out_channel_recalc(spu_t *spu, spu_channel_t *c) {

    uint8_t flags = c->recalc_flags;

    if (flags & 2) {
        uint32_t v = c->regs->cnt;
        uint32_t master = spu->regs->soundcnt & 0x7f;
        uint32_t vol = v & 0x7f;
        uint32_t div = (v >> 8) & 3;
        uint32_t sh = 4 - div;
        if (div == 3) sh = 0;
        if (vol == 0x7f) vol = 0x80;
        if (master == 0x7f) master = 0x80;
        uint32_t pan = (v >> 16) & 0x7f;
        uint32_t p = (master * vol) << sh;
        c->volume_left = (uint16_t)((p * (pan ^ 0x7f)) >> 13);
        c->volume_right = (uint16_t)((p * pan) >> 13);
    }

    if (flags & 1) {
        uint32_t freq = spu->mixer.sample_rate;
        uint32_t t = 0x10000u - c->regs->tmr;
        uint32_t divisor = t * freq;
        uint64_t step = divisor ? (0x01006f4300000000ull / (uint64_t)divisor) : 0;
        c->step = step;

        uint8_t slot = c->capture_slot;
        if (slot != 0xff)
            spu->capture[slot].step = step;
    }

    c->recalc_flags = 0;
}

int audio_out_load_wav(spu_t *spu, const char *path) {
    void *(*open_fn)(const char *, const char *) = platform_file_open;
    int    (*find)(void *, long, int)                 = (int (*)(void *, long, int))sym_libc_fseek;
    long   (*where)(void *)                             = (long (*)(void *))sym_libc_ftell;
    uint64_t (*read_fn)(void *, uint64_t, uint64_t, void *) =
        (uint64_t (*)(void *, uint64_t, uint64_t, void *))sym_libc_fread;
    void  *(*reserve)(uint64_t)                        = (void *(*)(uint64_t))sym_libc_malloc;
    void   (*release)(void *)                            = (void (*)(void *))sym_libc_free;
    int    (*close_fn)(void *)                            = (int (*)(void *))sym_libc_fclose;

    void *f = open_fn(path, "rb");
    if (f == 0)
        return -1;

    uint32_t hdr[3];
    uint32_t chunk[2];
    uint32_t format[4];

    find(f, 0, 2);
    long size = where(f);
    find(f, 0, 0);

    if (read_fn(hdr, 4, 3, f) != 3)                     goto fail;
    if (hdr[0] != 0x46464952u)                       goto fail;
    if (hdr[1] != (uint32_t)size - 8)                 goto fail;
    if (hdr[2] != 0x45564157u)                       goto fail;

    {
        unsigned char *dest = (unsigned char *)&spu->recording.data;
        int64_t limit = (int64_t)(uint32_t)size;

        for (;;) {
            if (read_fn(chunk, 4, 2, f) != 2)           goto fail;

            if (chunk[0] == 0x20746d66u) {
                if (chunk[1] != 16)                  goto fail;
                if (read_fn(format, 4, 4, f) != 4)     goto fail;
                if (format[0] != 0x10001u)          goto fail;
                uint16_t bits = *(uint16_t *)((unsigned char *)format + 14);
                if ((uint32_t)bits << 16 != 0x100000u) goto fail;
            } else if (chunk[0] == 0x61746164u) {
                uint32_t bytes = chunk[1];
                void *data = reserve(bytes);
                *(void **)dest = data;
                if (read_fn(data, bytes, 1, f) != 1) {
                    release(*(void **)dest);
                    *(void **)dest = 0;
                    goto fail;
                }
                *(uint32_t *)(dest + 8)  = format[1];
                *(uint32_t *)(dest + 12) = bytes >> 1;
                return 0;
            } else {
                find(f, (long)(uint32_t)chunk[1], 1);
            }

            if (where(f) >= limit)                  goto fail;
        }
    }

fail:
    close_fn(f);
    return -1;
}

void platform_audio_output_feed_frame(spu_t *spu)
{

    static void *(*s_memcpy)(void*, const void*, size_t);
    static void *(*s_memset)(void*, int, size_t);
    if (!s_memcpy) s_memcpy = (void *(*)(void*, const void*, size_t))sym_libc_memcpy;
    if (!s_memset) s_memset = (void *(*)(void*, int, size_t))sym_libc_memset;

    unsigned char *ctx = (unsigned char *)spu;
    if (spu->mixer.muted != 0)      goto L_5;
    if (PLATFORM_AUDIO->closed != 0)          goto L_5;

    int requested = spu->mixer.mic_enabled && spu->mixer.mic_init_pending;
    int use_device = audio_out_enabled && !PLATFORM_AUDIO->sound_disabled && !spu->recording.active;
    spu->mixer.mic_init_pending = 0;
    if (!use_device && PLATFORM_AUDIO->mic_started)
        nds_subsystem_notify_shutdown_pair(ctx);
    if (!requested || !use_device) {
        if (atomic_load_explicit(&platform_audio_mic_waiting, memory_order_relaxed))
            atomic_store(&platform_audio_mic_waiting, 0);
    }
    if (requested && !use_device && !spu->mixer.mic_loaded)
        mic_init_recorder((long)(uintptr_t)ctx, 0);
    if (requested && use_device && !PLATFORM_AUDIO->mic_started && !spu->mixer.mic_init_failed &&
        !atomic_load_explicit(&platform_audio_mic_waiting, memory_order_relaxed)) {
        atomic_store(&platform_audio_mic_waiting, 1);
        if (platform_audio_mic_permitted()) {
            if (mic_init_recorder((long)(uintptr_t)ctx, 1) < 0) spu->mixer.mic_init_failed = 1;
            atomic_store(&platform_audio_mic_waiting, 0);
        }
    }

    {
        uint32_t count = spu->output_written;
        platform_audio_t *au = PLATFORM_AUDIO;
        nds_capture_audio(ctx, count & 0x7fffffffu);

        if (spu->mixer.mic_loaded != 0) {

            if (PLATFORM_AUDIO->sound_disabled == 0) goto L_conv;
            {
                uint32_t n = count & 0x7fffffffu;
                if (n != 0) {
                    unsigned char *table = (unsigned char *)PLATFORM_AUDIO->mic_samples;
                    uint32_t idx   = PLATFORM_AUDIO->mic_sample_index;
                    uint32_t half = MIC_DEFAULT_SAMPLE_BYTES >> 1;
                    unsigned char *dst = spu->mic_buffer;
                    for (uint32_t i = 0; i < n; i++) {
                        int16_t sample = rd16s(table + (size_t)idx * 2);
                        uint32_t nidx = idx + 1;
                        idx = (nidx >= half) ? 0u : nidx;

                        int32_t v  = sample;
                        int32_t r1 = v >> 2;
                        int32_t r2 = v << 1;
                        int32_t av = (v < 0) ? -v : v;
                        int32_t sel = (av < 0x2000) ? r1 : r2;
                        if (sel > 32767)  sel = 32767;
                        if (sel < -32767) sel = -32767;

                        PLATFORM_AUDIO->mic_sample_index = idx;
                        wr16(dst, (int16_t)sel);
                        dst += 2;
                    }
                }
            }

        }

    L_1:

        if (PLATFORM_AUDIO->mic_enabled != 0) goto L_4;

    L_2:

        {
            uint32_t w9 = PLATFORM_AUDIO->queued;
            uint32_t w8 = PLATFORM_AUDIO->buffer_count;
            if (w9 >= w8) goto L_4;
        }

        {
            uint32_t idx = au->buffer_index;
            uint32_t table_val = au->buffer_fill[idx];
            unsigned char *channel = au->buffers + (size_t)idx * PLATFORM_AUDIO_BUFFER_BYTES;
            unsigned char *dst   = channel + (size_t)table_val * 2;

            s_memcpy(dst, ctx, (size_t)count << 1);

            uint32_t table_val2 = au->buffer_fill[idx];
            uint32_t updated = table_val2 + PLATFORM_AUDIO_SAMPLES_PER_FRAME;
            au->buffer_fill[idx] = updated;

            uint32_t cap = au->buffer_samples;
            if (updated < cap) goto L_4;

            platform_audio_enqueue(au, channel, cap << 1);
            {
                uint32_t idx2 = au->buffer_index;
                au->buffer_fill[idx2] = 0;
                uint32_t cap2 = au->buffer_count;
                uint32_t gen  = au->queued;
                uint32_t nw   = idx2 + 1;
                uint32_t q    = nw / cap2;
                uint32_t r    = nw - q * cap2;
                au->buffer_index = r;
                au->queued = gen + 1;
            }
            goto L_4;
        }

    L_conv:

        {
            if (!platform_audio_mic_ready(PLATFORM_AUDIO) || !PLATFORM_AUDIO->mic_started) goto L_3;

            uint32_t n = count & 0x7fffffffu;
            if (n != 0) {

                float gain = audio_out_volume;
                unsigned char *source  = (unsigned char *)au->mix;
                unsigned char *dest = spu->mic_buffer;
                for (uint32_t i = 0; i < n; i++) {
                    int16_t sample = rd16s(source + (size_t)i * 2);
                    float normalized = (float)sample * (1.0f / 32768.0f);
                    float mag = normalized * (gain * normalized);
                    float with_sign = (sample < 0) ? -(mag * 32768.0f) : (mag * 32768.0f);
                    int32_t v = (int32_t)with_sign;
                    if (v > 32767)  v = 32767;
                    if (v < -32767) v = -32767;
                    wr16(dest + (size_t)i * 2, (int16_t)v);
                }
            }

            if (audio_out_enabled != 0) {
                uint32_t slot = au->mic_slot;
                unsigned char *src = au->mic_buffers[slot];
                unsigned char *dst = (unsigned char *)au->mix;
                s_memcpy(dst, src, 0x1000);

                uint32_t total = au->mic_total;
                if (total <= 4) {
                    uint32_t updated_slot = ((slot + 1u) & 0xffu) % PLATFORM_AUDIO_MIC_QUEUE_DEPTH;
                    au->mic_slot = (uint8_t)updated_slot;
                    au->mic_total = total + 1u;

                    platform_audio_mic_enqueue(au, au->mic_buffers[updated_slot], n);

                    if (PLATFORM_AUDIO->mic_enabled != 0) goto L_4;
                    goto L_2;
                }
            }
            goto L_1;
        }

    L_3:

        s_memset(spu->mic_buffer, 0, (size_t)count << 2);
        if (PLATFORM_AUDIO->mic_enabled == 0) goto L_2;
        goto L_4;

    L_4:

        {
            uint64_t g68 = PLATFORM_AUDIO->accumulated;
            g68 -= (uint64_t)(count & 0x7fffffffu);
            PLATFORM_AUDIO->accumulated = g68;
        }
        spu->output_written = 0;
        return;
    }

L_5:

    spu->output_written = 0;
    return;
}
