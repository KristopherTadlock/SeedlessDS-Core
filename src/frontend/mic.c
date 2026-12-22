#include <stdint.h>
#include <string.h>
#include "hires_runtime.h"
#include "blob_symbols.h"
#include "core/nds_state.h"
#include "platform/audio.h"
#include "frontend/audio_out.h"
#include "mem_access.h"

void mic_capture_queue_callback(void *caller, void *context)
{
    (void)caller;
    (void)context;

    if (PLATFORM_AUDIO->closed != 0)
        return;

    uint32_t count = PLATFORM_AUDIO->mic_total;
    count = count - 1u;
    if (count != 0) {
        PLATFORM_AUDIO->mic_total = count;
        return;
    }

    platform_audio_mic_enqueue(PLATFORM_AUDIO, PLATFORM_AUDIO->mic_buffers[5], PLATFORM_AUDIO_MIC_BUFFER_BYTES);
}

int mic_init_recorder(long param_1, int use_device)
{

    unsigned char *ctx  = (unsigned char *)(unsigned long)param_1;

    {
        uint32_t rate = 44100;
        ((spu_t *)ctx)->mixer.mic_rate = rate;
    }
    {
        void *(*p_memset)(void *, int, unsigned long) =
            (void *(*)(void *, int, unsigned long))sym_libc_memset;
        p_memset(((spu_t *)ctx)->mic_buffer, 0, sizeof ((spu_t *)ctx)->mic_buffer);
    }

    if (use_device) {
        if (platform_audio_mic_open(PLATFORM_AUDIO) != 0)
            return -1;

        platform_audio_mic_record(PLATFORM_AUDIO, 0);
        platform_audio_mic_clear(PLATFORM_AUDIO);
        platform_audio_mic_enqueue(PLATFORM_AUDIO, PLATFORM_AUDIO->mic_buffers[0], PLATFORM_AUDIO_MIC_BUFFER_BYTES);
        platform_audio_mic_enqueue(PLATFORM_AUDIO, PLATFORM_AUDIO->mic_buffers[1], PLATFORM_AUDIO_MIC_BUFFER_BYTES);
        platform_audio_mic_record(PLATFORM_AUDIO, 1);

        *(volatile uint8_t  *)&PLATFORM_AUDIO->mic_started = 1;
        *(volatile uint8_t  *)&PLATFORM_AUDIO->mic_slot = 0;
        *(volatile uint32_t *)&PLATFORM_AUDIO->mic_total = 2;
    }

    ((spu_t *)ctx)->mixer.mic_sample_bytes = 1;
    ((spu_t *)ctx)->mixer.mic_loaded = 1;
    return 0;
}
