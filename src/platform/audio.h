#ifndef SEEDLESSDS_PLATFORM_AUDIO_H
#define SEEDLESSDS_PLATFORM_AUDIO_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#define PLATFORM_AUDIO_BUFFERS 8
#define PLATFORM_AUDIO_BUFFER_BYTES 0x2df0u
#define PLATFORM_AUDIO_MIC_BUFFERS 6
#define PLATFORM_AUDIO_MIC_BUFFER_BYTES 0x1000u
#define PLATFORM_AUDIO_MIC_QUEUE_DEPTH 5u
#define PLATFORM_AUDIO_SAMPLES_PER_FRAME 0x5beu

typedef struct platform_audio {
    uint8_t restart_pending;
    uint8_t unmapped_0[7];
    struct nds *machine;
    void *engine;
    void *engine_itf;
    void *output_mix;
    void *player;
    void *play_itf;
    void *player_queue;
    void *recorder;
    void *record_itf;
    void *recorder_queue;
    void *volume_itf;
    uint32_t buffer_index;
    uint32_t unmapped_2;
    uint64_t accumulated;
    uint32_t queued;
    uint32_t closed;
    uint32_t active;
    uint32_t buffer_count;
    uint32_t buffer_samples;
    uint8_t buffers[PLATFORM_AUDIO_BUFFERS * PLATFORM_AUDIO_BUFFER_BYTES];
    uint8_t mic_buffers[PLATFORM_AUDIO_MIC_BUFFERS][PLATFORM_AUDIO_MIC_BUFFER_BYTES];
    uint8_t mic_slot;
    uint8_t unmapped_3;
    int16_t mix[PLATFORM_AUDIO_MIC_BUFFER_BYTES / 2];
    uint8_t unmapped_4[2];
    uint32_t buffer_fill[PLATFORM_AUDIO_BUFFERS];
    uint32_t mic_total;
    uint32_t unmapped_5;
    void *mic_samples;
    uint32_t mic_sample_index;
    uint32_t sound_disabled;
    uint8_t mic_started;
    uint8_t unmapped_6[7];
    uint32_t mic_enabled;
    uint16_t volume_millibel;
    uint8_t unmapped_7[2];
} platform_audio_t;

extern platform_audio_t platform_audio_state;

/* The audio device behind the core's buffer queue: OpenSL ES in
 * platform/android/audio.c, the nds_platform_audio_t callbacks in
 * platform/linux/audio.c. The device plays queued buffers in order and calls
 * audio_out_queue_callback() after each one. */
void platform_audio_open(platform_audio_t *audio);
void platform_audio_close(platform_audio_t *audio);
void platform_audio_play(platform_audio_t *audio, int playing);
void platform_audio_clear(platform_audio_t *audio);
void platform_audio_enqueue(platform_audio_t *audio, const void *samples, uint32_t bytes);
void platform_audio_volume(platform_audio_t *audio, uint32_t millibel);

int platform_audio_mic_open(platform_audio_t *audio);
int platform_audio_mic_ready(const platform_audio_t *audio);
int platform_audio_mic_permitted(void);
void platform_audio_mic_record(platform_audio_t *audio, int recording);
void platform_audio_mic_clear(platform_audio_t *audio);
void platform_audio_mic_enqueue(platform_audio_t *audio, void *samples, uint32_t bytes);

/* Set while a microphone request waits for the user's permission. */
extern atomic_int platform_audio_mic_waiting;

#define PLATFORM_AUDIO (&platform_audio_state)
#endif
