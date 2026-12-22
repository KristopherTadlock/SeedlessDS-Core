#include <jni.h>
#include <stdint.h>
#include <string.h>
#include "hires_runtime.h"
#include "blob_symbols.h"
#include "frontend/frontend.h"
#include "platform/audio.h"
#include "core_internals.h"
#include "mem_access.h"

typedef const struct SLInterfaceID_ *SLInterfaceID;

extern const SLInterfaceID SL_IID_ANDROIDSIMPLEBUFFERQUEUE;
extern const SLInterfaceID SL_IID_BUFFERQUEUE;
extern const SLInterfaceID SL_IID_ENGINE;
extern const SLInterfaceID SL_IID_PLAY;
extern const SLInterfaceID SL_IID_RECORD;
extern const SLInterfaceID SL_IID_VOLUME;

#define STATE_STOPPED 1u
#define STATE_RUNNING 3u

JNIEXPORT void JNICALL
Java_com_seedlessds_core_SeedlessCore_retryMicrophonePermission(JNIEnv *env, jclass cls)
{
    (void)env;
    (void)cls;
    atomic_store(&platform_audio_mic_waiting, 0);
}

int platform_audio_mic_permitted(void)
{
    JavaVM *vm = FRONTEND->jni.vm;
    JNIEnv *env;
    if (vm == NULL || (*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK) return 0;
    jclass owner = (*env)->FindClass(env, "com/seedlessds/app/emu/DeviceMicrophonePermission");
    jboolean allowed = JNI_FALSE;
    if (owner != NULL) {
        jmethodID check = (*env)->GetStaticMethodID(env, owner, "allowDeviceCapture", "()Z");
        if (check != NULL) allowed = (*env)->CallStaticBooleanMethod(env, owner, check);
    }
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionDescribe(env);
        (*env)->ExceptionClear(env);
        allowed = JNI_FALSE;
    }
    if (owner != NULL) (*env)->DeleteLocalRef(env, owner);
    return allowed == JNI_TRUE;
}

static void *method(void *obj, int shift) {
    unsigned char **table = *(unsigned char ***)obj;
    return *(void **)((unsigned char *)table + shift);
}

void platform_audio_open(platform_audio_t *g)
{
    ((void (*)(void *, uint32_t, void *, uint32_t, void *, void *))sym_libc_slCreateEngine)(
        &g->engine, 0, 0, 0, 0, 0);

    void *engine = g->engine;
    ((void (*)(void *, uint32_t))method(engine, 0))(engine, 0);

    engine = g->engine;
    ((void (*)(void *, SLInterfaceID, void *))method(engine, 24))(
        engine, SL_IID_ENGINE, &g->engine_itf);

    void *im = g->engine_itf;
    ((void (*)(void *, void *, uint32_t, void *, void *))method(im, 56))(
        im, &g->output_mix, 0, 0, 0);

    void *mix = g->output_mix;
    ((void (*)(void *, uint32_t))method(mix, 0))(mix, 0);

    unsigned char m[128];
    static const uint32_t pcm_format_head[4] = { 2u, 2u, 44100000u, 16u };
    static const uint32_t pcm_format_tail[4] = { 16u, 16u, 3u, 2u };
    __builtin_memcpy(m + 64, pcm_format_head, 16);
    __builtin_memcpy(m + 76, pcm_format_tail, 16);
    *(uint32_t *)(m + 32) = 4;
    *(void **)(m + 48) = m + 96;
    *(void **)(m + 56) = m + 64;
    *(void **)(m + 16) = m + 32;
    *(uint64_t *)(m + 24) = 0;
    *(void **)(m + 40) = g->output_mix;
    *(uint32_t *)(m + 96) = 0x800007bdu;
    *(uint32_t *)(m + 100) = g->buffer_count;
    *(uint64_t *)(m + 8) = 0x100000001ull;

    SLInterfaceID id_tail = SL_IID_BUFFERQUEUE;
    SLInterfaceID id_vol  = SL_IID_VOLUME;
    *(SLInterfaceID *)(m + 104) = id_tail;
    *(SLInterfaceID *)(m + 112) = id_vol;

    im = g->engine_itf;
    ((void (*)(void *, void *, void *, void *, uint32_t, void *, void *))
        method(im, 16))(im, &g->player, m + 48, m + 16, 2, m + 104, m + 8);

    void *rep = g->player;
    ((void (*)(void *, uint32_t))method(rep, 0))(rep, 0);

    rep = g->player;
    ((void (*)(void *, SLInterfaceID, void *))method(rep, 24))(
        rep, SL_IID_PLAY, &g->play_itf);

    rep = g->player;
    ((void (*)(void *, SLInterfaceID, void *))method(rep, 24))(rep, id_tail, &g->player_queue);

    void *queue = g->player_queue;
    ((void (*)(void *, void *, void *))method(queue, 24))(
        queue, (void *)audio_out_queue_callback, 0);

    rep = g->player;
    ((void (*)(void *, SLInterfaceID, void *))method(rep, 24))(rep, id_vol, &g->volume_itf);

    void *play = g->play_itf;
    ((void (*)(void *, uint32_t))method(play, 0))(play, 3);
}

static void set_state(void *itf, uint32_t state)
{
    ((void (*)(void *, uint32_t))method(itf, 0))(itf, state);
}

static void queue_clear(void *queue)
{
    ((void (*)(void *))method(queue, 8))(queue);
}

static void queue_push(void *queue, const void *samples, uint32_t bytes)
{
    ((void (*)(void *, const void *, uint32_t))method(queue, 0))(queue, samples, bytes);
}

static void object_destroy(void *object)
{
    ((void (*)(void *))method(object, 48))(object);
}

void platform_audio_play(platform_audio_t *g, int playing)
{
    set_state(g->play_itf, playing ? STATE_RUNNING : STATE_STOPPED);
}

void platform_audio_clear(platform_audio_t *g)
{
    queue_clear(g->player_queue);
}

void platform_audio_enqueue(platform_audio_t *g, const void *samples, uint32_t bytes)
{
    queue_push(g->player_queue, samples, bytes);
}

void platform_audio_volume(platform_audio_t *g, uint32_t millibel)
{
    void *volume = g->volume_itf;
    ((void (*)(void *, uint32_t))method(volume, 0))(volume, millibel);
}

void platform_audio_close(platform_audio_t *g)
{
    if (g->player != NULL) {
        object_destroy(g->player);
        g->volume_itf = 0;
        g->play_itf = 0;
        g->player_queue = 0;
        g->player = 0;
    }

    if (g->recorder != NULL) {
        if (g->record_itf != NULL) {
            platform_audio_mic_record(g, 0);
            platform_audio_mic_clear(g);
        }
        object_destroy(g->recorder);
        g->recorder = 0;
        g->record_itf = 0;
        g->recorder_queue = 0;
    }

    if (g->output_mix != NULL) {
        object_destroy(g->output_mix);
        g->output_mix = 0;
    }

    if (g->engine == NULL)
        return;
    object_destroy(g->engine);
    g->engine = 0;
    g->engine_itf = 0;
}

int platform_audio_mic_ready(const platform_audio_t *g)
{
    return g->record_itf != NULL;
}

void platform_audio_mic_record(platform_audio_t *g, int recording)
{
    set_state(g->record_itf, recording ? STATE_RUNNING : STATE_STOPPED);
}

void platform_audio_mic_clear(platform_audio_t *g)
{
    queue_clear(g->recorder_queue);
}

void platform_audio_mic_enqueue(platform_audio_t *g, void *samples, uint32_t bytes)
{
    queue_push(g->recorder_queue, samples, bytes);
}

int platform_audio_mic_open(platform_audio_t *g)
{
    void *record_obj = g->recorder;

    if (record_obj == NULL) {

        static const uint32_t loc_io_init[6] = { 3u, 1u, 0xFFFFFFFFu, 0u, 0u, 0u };
        unsigned char loc_io[24];
        memcpy(loc_io, loc_io_init, sizeof(loc_io));
        struct { void *pLocator; void *pFormat; } audio_src = { loc_io, NULL };

        uint64_t loc_bq = 0x5800007bdULL;
        static const uint32_t fmt_pcm_init[7] = { 2u, 1u, 44100000u, 16u, 16u, 4u, 2u };
        unsigned char fmt_pcm[28];
        memcpy(fmt_pcm, fmt_pcm_init, sizeof(fmt_pcm));
        struct { void *pLocator; void *pFormat; } audio_snk = { &loc_bq, fmt_pcm };

        SLInterfaceID iid_asbq = SL_IID_ANDROIDSIMPLEBUFFERQUEUE;

        uint32_t required = 1;

        void *engine_obj;
        engine_obj = g->engine_itf;
        void *engine_vt;
        memcpy(&engine_vt, engine_obj, sizeof(void *));
        void *m_create;
        memcpy(&m_create, (unsigned char *)engine_vt + 0x18, sizeof(void *));

        int rc = ((int (*)(void *, void *, void *, void *, unsigned,
                            void *, void *))m_create)
                    (engine_obj, &g->recorder,
                     &audio_src, &audio_snk, required,
                     &iid_asbq, &required);

        if (rc == 0) {
            record_obj = g->recorder;
            void *vt;
            memcpy(&vt, record_obj, sizeof(void *));
            void *m_realize;
            memcpy(&m_realize, vt, sizeof(void *));
            rc = ((int (*)(void *, unsigned))m_realize)(record_obj, 0);
        }

        if (rc != 0) {
            if (g->recorder != NULL) {
                void *object = g->recorder;
                void **methods = rd_ptr(object);
                ((void (*)(void *))methods[6])(object);
                g->recorder = NULL;
            }
            return -1;
        }

        record_obj = g->recorder;
        {
            void *vt;
            memcpy(&vt, record_obj, sizeof(void *));
            void *m_getiface;
            memcpy(&m_getiface, (unsigned char *)vt + 0x18, sizeof(void *));

            SLInterfaceID iid_record = SL_IID_RECORD;

            ((int (*)(void *, SLInterfaceID, void *))m_getiface)
                (record_obj, iid_record, &g->record_itf);
            ((int (*)(void *, SLInterfaceID, void *))m_getiface)
                (record_obj, iid_asbq, &g->recorder_queue);
        }
        {
            void *bufq_itf;
            bufq_itf = g->recorder_queue;
            void *vt;
            memcpy(&vt, bufq_itf, sizeof(void *));
            void *m_regcb;
            memcpy(&m_regcb, (unsigned char *)vt + 0x18, sizeof(void *));
            void *callback = (void *)(mic_capture_queue_callback);
            ((int (*)(void *, void *, void *))m_regcb)(bufq_itf, callback, NULL);
        }
    }

    return 0;
}
