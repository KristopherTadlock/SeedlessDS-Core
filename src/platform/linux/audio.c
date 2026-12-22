#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include "seedlessds/platform.h"
#include "platform/audio.h"
#include "core_internals.h"

#define OUTPUT_RATE 44100u
#define OUTPUT_CHANNELS 2u
#define GAIN_ONE 32768

/* A buffer queue in front of the frontend's audio callback. It behaves like the
 * OpenSL ES queue the core was written for: buffers play in order, the queue
 * holds buffer_count of them and refuses more, and audio_out_queue_callback()
 * runs after each finished buffer, without the lock held. */
typedef struct {
    const uint8_t *samples;
    uint32_t bytes;
} output_buffer_t;

static pthread_mutex_t output_mutex = PTHREAD_MUTEX_INITIALIZER;
static output_buffer_t output_queue[PLATFORM_AUDIO_BUFFERS];
static uint32_t output_head;
static uint32_t output_count;
static uint32_t output_capacity;
static uint32_t output_offset;
static int output_playing;
static int output_gain = GAIN_ONE;
static int output_open;

static int microphone_open;
static int microphone_recording;

static void copy_samples(int16_t *destination, const uint8_t *source, size_t bytes, int gain)
{
    if (gain == GAIN_ONE) {
        memcpy(destination, source, bytes);
        return;
    }
    for (size_t i = 0; i < bytes / sizeof(int16_t); i++) {
        int16_t sample;
        memcpy(&sample, source + i * sizeof sample, sizeof sample);
        destination[i] = (int16_t)((sample * gain) / GAIN_ONE);
    }
}

static void output_fill(void *user, void *samples, size_t frames)
{
    uint8_t *destination = samples;
    size_t left = frames * OUTPUT_CHANNELS * sizeof(int16_t);
    (void)user;

    pthread_mutex_lock(&output_mutex);
    while (left != 0 && output_playing && output_count != 0) {
        output_buffer_t *buffer = &output_queue[output_head];
        size_t bytes = buffer->bytes - output_offset;
        if (bytes > left)
            bytes = left;
        copy_samples((int16_t *)(void *)destination, buffer->samples + output_offset, bytes, output_gain);
        destination += bytes;
        left -= bytes;
        output_offset += (uint32_t)bytes;
        if (output_offset < buffer->bytes)
            break;
        output_offset = 0;
        output_head = (output_head + 1u) % PLATFORM_AUDIO_BUFFERS;
        output_count--;
        pthread_mutex_unlock(&output_mutex);
        audio_out_queue_callback(NULL, NULL);
        pthread_mutex_lock(&output_mutex);
    }
    pthread_mutex_unlock(&output_mutex);
    memset(destination, 0, left);
}

void platform_audio_open(platform_audio_t *audio)
{
    const nds_platform_t *platform = nds_platform_default();

    platform_audio_close(audio);
    pthread_mutex_lock(&output_mutex);
    output_head = output_count = output_offset = 0;
    output_capacity = audio->buffer_count < PLATFORM_AUDIO_BUFFERS
        ? audio->buffer_count : PLATFORM_AUDIO_BUFFERS;
    output_gain = GAIN_ONE;
    output_playing = 1;
    pthread_mutex_unlock(&output_mutex);

    if (platform->audio.open == NULL)
        return;
    if (platform->audio.open(platform->user, OUTPUT_RATE, OUTPUT_CHANNELS, output_fill, NULL) == 0)
        output_open = 1;
    else
        platform_log(NDS_LOG_WARN, "No audio output device; the game runs without sound");
}

void platform_audio_close(platform_audio_t *audio)
{
    const nds_platform_t *platform = nds_platform_default();

    if (microphone_open) {
        platform_audio_mic_record(audio, 0);
        if (platform->audio.mic_close != NULL)
            platform->audio.mic_close(platform->user);
        microphone_open = 0;
    }
    if (output_open) {
        if (platform->audio.close != NULL)
            platform->audio.close(platform->user);
        output_open = 0;
    }
}

void platform_audio_play(platform_audio_t *audio, int playing)
{
    (void)audio;
    pthread_mutex_lock(&output_mutex);
    output_playing = playing;
    pthread_mutex_unlock(&output_mutex);
}

void platform_audio_clear(platform_audio_t *audio)
{
    (void)audio;
    pthread_mutex_lock(&output_mutex);
    output_head = output_count = output_offset = 0;
    pthread_mutex_unlock(&output_mutex);
}

void platform_audio_enqueue(platform_audio_t *audio, const void *samples, uint32_t bytes)
{
    (void)audio;
    if (bytes == 0)
        return;
    pthread_mutex_lock(&output_mutex);
    if (output_count < output_capacity) {
        output_buffer_t *buffer = &output_queue[(output_head + output_count) % PLATFORM_AUDIO_BUFFERS];
        buffer->samples = samples;
        buffer->bytes = bytes;
        output_count++;
    }
    pthread_mutex_unlock(&output_mutex);
}

void platform_audio_volume(platform_audio_t *audio, uint32_t millibel)
{
    int level = (int16_t)(uint16_t)millibel;
    int gain = GAIN_ONE;
    (void)audio;
    if (level == INT16_MIN)
        gain = 0;
    else if (level < 0)
        gain = (int)lrint(pow(10.0, level / 2000.0) * GAIN_ONE);
    pthread_mutex_lock(&output_mutex);
    output_gain = gain;
    pthread_mutex_unlock(&output_mutex);
}

int platform_audio_mic_permitted(void)
{
    return 1;
}

int platform_audio_mic_open(platform_audio_t *audio)
{
    const nds_platform_t *platform = nds_platform_default();
    (void)audio;
    if (microphone_open)
        return 0;
    if (platform->audio.mic_open == NULL || platform->audio.mic_read == NULL
        || platform->audio.mic_open(platform->user, OUTPUT_RATE) != 0)
        return -1;
    microphone_open = 1;
    return 0;
}

int platform_audio_mic_ready(const platform_audio_t *audio)
{
    (void)audio;
    return microphone_open;
}

void platform_audio_mic_record(platform_audio_t *audio, int recording)
{
    (void)audio;
    __atomic_store_n(&microphone_recording, recording, __ATOMIC_RELEASE);
}

void platform_audio_mic_clear(platform_audio_t *audio)
{
    (void)audio;
}

/* The frontend's microphone is read, not called back: the buffer is filled at
 * once and counts as finished, which is what mic_capture_queue_callback() does
 * for a buffer of the Android recorder. */
void platform_audio_mic_enqueue(platform_audio_t *audio, void *samples, uint32_t bytes)
{
    const nds_platform_t *platform = nds_platform_default();
    int64_t frames = (int64_t)(bytes / sizeof(int16_t));
    int64_t filled = 0;

    if (__atomic_load_n(&microphone_recording, __ATOMIC_ACQUIRE) && platform->audio.mic_read != NULL) {
        filled = platform->audio.mic_read(platform->user, samples, frames);
        if (filled < 0)
            filled = 0;
        if (filled > frames)
            filled = frames;
    }
    memset((int16_t *)samples + filled, 0, (size_t)(frames - filled) * sizeof(int16_t));
    if (audio->mic_total > 1u)
        audio->mic_total--;
}
