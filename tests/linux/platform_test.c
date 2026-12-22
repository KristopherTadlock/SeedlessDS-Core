/* Checks of src/platform/linux on its own: locks, files, shared memory and the
 * sound queue. */
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core_internals.h"
#include "platform/audio.h"
#include "platform/linux/linux_platform.h"
#include "seedlessds/nds.h"
#include "seedlessds/platform.h"

static int failures;
static int checks;

#define CHECK(condition) do { \
    checks++; \
    if (!(condition)) { \
        failures++; \
        fprintf(stderr, "FAILED: %s:%d: %s\n", __FILE__, __LINE__, #condition); \
    } \
} while (0)

/* --- locks: a queue between threads, in fields that are only 4-byte aligned
 * and as large as the core's --- */

#define ITEMS 200000
#define WORKERS 4

static struct {
    uint32_t pad;
    uint8_t guard0[4];
    uint8_t mutex[40] __attribute__((aligned(4)));
    uint8_t guard1[4];
    uint8_t filled[48] __attribute__((aligned(4)));
    uint8_t guard2[4];
    uint8_t drained[48] __attribute__((aligned(4)));
    uint8_t guard3[4];
    int queued;
    int done;
    long taken;
} shared_queue;

static void *consumer(void *arg)
{
    const nds_platform_threads_t *t = &nds_platform_default()->threads;
    (void)arg;
    for (;;) {
        t->mutex_lock(shared_queue.mutex);
        while (shared_queue.queued == 0 && !shared_queue.done)
            t->cond_wait(shared_queue.filled, shared_queue.mutex);
        if (shared_queue.queued == 0) {
            t->mutex_unlock(shared_queue.mutex);
            return NULL;
        }
        shared_queue.queued--;
        shared_queue.taken++;
        t->cond_signal(shared_queue.drained);
        t->mutex_unlock(shared_queue.mutex);
    }
}

static void test_locks(void)
{
    const nds_platform_threads_t *t = &nds_platform_default()->threads;
    pthread_t workers[WORKERS];

    memset(&shared_queue, 0xA5, sizeof shared_queue);
    shared_queue.queued = shared_queue.done = 0;
    shared_queue.taken = 0;
    CHECK(t->mutex_init(shared_queue.mutex) == 0);
    CHECK(t->cond_init(shared_queue.filled) == 0);
    CHECK(t->cond_init(shared_queue.drained) == 0);
    for (int i = 0; i < WORKERS; i++)
        CHECK(pthread_create(&workers[i], NULL, consumer, NULL) == 0);
    for (int i = 0; i < ITEMS; i++) {
        t->mutex_lock(shared_queue.mutex);
        while (shared_queue.queued == 3)
            t->cond_wait(shared_queue.drained, shared_queue.mutex);
        shared_queue.queued++;
        t->cond_signal(shared_queue.filled);
        t->mutex_unlock(shared_queue.mutex);
    }
    t->mutex_lock(shared_queue.mutex);
    shared_queue.done = 1;
    t->cond_broadcast(shared_queue.filled);
    t->mutex_unlock(shared_queue.mutex);
    for (int i = 0; i < WORKERS; i++)
        pthread_join(workers[i], NULL);
    CHECK(shared_queue.taken == ITEMS);
    CHECK(memcmp(shared_queue.guard0, "\xA5\xA5\xA5\xA5", 4) == 0);
    CHECK(memcmp(shared_queue.guard1, "\xA5\xA5\xA5\xA5", 4) == 0);
    CHECK(memcmp(shared_queue.guard2, "\xA5\xA5\xA5\xA5", 4) == 0);
    CHECK(memcmp(shared_queue.guard3, "\xA5\xA5\xA5\xA5", 4) == 0);
}

/* --- files --- */

static char root[] = "/tmp/seedless-platform-XXXXXX";

static int resolve(void *user, const char *name, char *path, size_t size)
{
    if (user != root || strcmp(name, "User/elsewhere.bin") != 0)
        return -1;
    return snprintf(path, size, "%s/chosen/by-frontend.bin", root) < (int)size ? 0 : -1;
}

static int exists(const char *name)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", root, name);
    return access(path, F_OK) == 0;
}

static void write_text(const char *name, const char *text)
{
    FILE *file = platform_file_open(name, "wb");
    CHECK(file != NULL);
    if (file == NULL)
        return;
    CHECK(fputs(text, file) >= 0);
    CHECK(fclose(file) == 0);
}

static int has_text(const char *name, const char *text)
{
    char data[64] = "";
    FILE *file = platform_file_open(name, "rb");
    if (file == NULL)
        return 0;
    size_t size = fread(data, 1, sizeof data - 1, file);
    fclose(file);
    return size == strlen(text) && memcmp(data, text, size) == 0;
}

static void test_files(void)
{
    const nds_platform_t platform = { .user = root, .files = { .resolve = resolve } };
    char host[512];
    struct stat info;

    CHECK(mkdtemp(root) != NULL);
    setenv("SEEDLESS_ROOT", root, 1);
    platform_configure(&platform);

    /* data files in the root, saves in user/, missing directories made */
    write_text("SeedlessDS/config/a.cfg", "data");
    CHECK(exists("config/a.cfg"));
    write_text("User/backup/a.dsv", "save");
    CHECK(exists("user/backup/a.dsv"));
    CHECK(has_text("User/backup/a.dsv", "save"));
    CHECK(platform_file_open("User/backup/missing.dsv", "rb") == NULL);
    CHECK(!exists("user/backup/missing.dsv"));

    /* a host path is used as it is */
    snprintf(host, sizeof host, "%s/plain.bin", root);
    write_text(host, "plain");
    CHECK(exists("plain.bin"));
    CHECK(platform_file_stat(host, &info) == 0 && info.st_size == 5);

    /* writing again replaces the contents, appending keeps them */
    write_text("User/backup/a.dsv", "new");
    CHECK(has_text("User/backup/a.dsv", "new"));
    FILE *file = platform_file_open("User/backup/a.dsv", "ab");
    CHECK(file != NULL);
    if (file != NULL) {
        fputs("er", file);
        fclose(file);
    }
    CHECK(has_text("User/backup/a.dsv", "newer"));

    /* rename over an existing file, as the save state writer does */
    write_text("User/savestates/temp.dss", "state");
    write_text("User/savestates/game_0.dss", "old");
    CHECK(files_jni_env_invoke_and_release("User/savestates/temp.dss", "User/savestates/game_0.dss") == 0);
    CHECK(!exists("user/savestates/temp.dss"));
    CHECK(has_text("User/savestates/game_0.dss", "state"));
    CHECK(files_jni_env_invoke_and_release("User/none", "User/other") != 0);

    CHECK(nds_platform_default()->files.remove(NULL, "User/savestates/game_0.dss") == 0);
    CHECK(!exists("user/savestates/game_0.dss"));
    CHECK(nds_platform_default()->files.remove(NULL, "User/savestates/game_0.dss") != 0);

    /* the frontend's own place for a file; others keep the default one */
    write_text("User/elsewhere.bin", "chosen");
    CHECK(exists("chosen/by-frontend.bin"));
    CHECK(!exists("user/elsewhere.bin"));
    write_text("User/here.bin", "default");
    CHECK(exists("user/here.bin"));

    /* a path that does not fit is refused, not cut off */
    char *long_name = malloc(9000);
    CHECK(long_name != NULL);
    if (long_name != NULL) {
        memset(long_name, 'a', 8999);
        long_name[8999] = 0;
        CHECK(files_jni_call_static_method_build_result(long_name, "wb") == NULL);
        free(long_name);
    }
}

static void test_shared_memory(void)
{
    const size_t size = 1u << 16;
    int fd = linux_shared_memory_create("seedless-test", (uint32_t)size);
    CHECK(fd >= 0);
    if (fd < 0)
        return;
    uint8_t *one = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    uint8_t *two = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    CHECK(one != MAP_FAILED && two != MAP_FAILED);
    if (one != MAP_FAILED && two != MAP_FAILED) {
        CHECK(two[size - 1] == 0);
        one[size - 1] = 42;
        CHECK(two[size - 1] == 42);
        munmap(one, size);
        munmap(two, size);
    }
    close(fd);
}

/* --- sound --- */

static nds_audio_fill_fn fill;
static int device_open, microphone_open, microphone_frames;
static int device_result;

static int device_start(void *user, unsigned rate, unsigned channels, nds_audio_fill_fn callback, void *context)
{
    (void)user;
    (void)context;
    CHECK(rate == 44100 && channels == 2);
    fill = callback;
    if (device_result == 0)
        device_open++;
    return device_result;
}

static void device_stop(void *user)
{
    (void)user;
    device_open--;
}

static int microphone_start(void *user, unsigned rate)
{
    (void)user;
    CHECK(rate == 44100);
    microphone_open++;
    return 0;
}

static int64_t microphone_read(void *user, void *samples, int64_t frames)
{
    (void)user;
    if (frames > microphone_frames)
        frames = microphone_frames;
    for (int64_t i = 0; i < frames; i++)
        ((int16_t *)samples)[i] = 7;
    return frames;
}

static void microphone_stop(void *user)
{
    (void)user;
    microphone_open--;
}

static void test_sound(void)
{
    nds_platform_t platform = {
        .audio = { device_start, device_stop, microphone_start, microphone_read, microphone_stop },
    };
    static platform_audio_t audio;
    int16_t first[8], second[4], third[4], heard[16];

    platform_configure(&platform);
    memset(&audio, 0, sizeof audio);
    audio.buffer_count = 2;
    for (int i = 0; i < 8; i++)
        first[i] = (int16_t)(100 + i);
    for (int i = 0; i < 4; i++) {
        second[i] = (int16_t)(200 + i);
        third[i] = 300;
    }

    platform_audio_open(&audio);
    CHECK(device_open == 1);
    fill(NULL, heard, 2);
    CHECK(heard[0] == 0 && heard[3] == 0);

    /* buffers in order over several calls, silence after the last; a full
     * queue takes no more */
    platform_audio_enqueue(&audio, first, sizeof first);
    platform_audio_enqueue(&audio, second, sizeof second);
    platform_audio_enqueue(&audio, third, sizeof third);
    fill(NULL, heard, 3);
    CHECK(heard[0] == 100 && heard[5] == 105);
    fill(NULL, heard, 8);
    CHECK(heard[0] == 106 && heard[1] == 107 && heard[2] == 200 && heard[5] == 203);
    CHECK(heard[6] == 0 && heard[15] == 0);

    /* pausing keeps the queue, clearing empties it */
    platform_audio_enqueue(&audio, first, 0);
    platform_audio_enqueue(&audio, first, sizeof first);
    platform_audio_play(&audio, 0);
    fill(NULL, heard, 2);
    CHECK(heard[0] == 0);
    platform_audio_play(&audio, 1);
    fill(NULL, heard, 2);
    CHECK(heard[0] == 100);
    platform_audio_clear(&audio);
    fill(NULL, heard, 2);
    CHECK(heard[0] == 0);

    /* volume in hundredths of a decibel, -32768 is silence */
    third[0] = 10000;
    platform_audio_volume(&audio, (uint32_t)(uint16_t)-600);
    platform_audio_enqueue(&audio, third, sizeof third);
    fill(NULL, heard, 2);
    CHECK(heard[0] > 4950 && heard[0] < 5070);
    platform_audio_volume(&audio, 0x8000u);
    platform_audio_enqueue(&audio, third, sizeof third);
    fill(NULL, heard, 2);
    CHECK(heard[0] == 0);

    /* the microphone gives what it has, the rest is silence */
    CHECK(platform_audio_mic_open(&audio) == 0 && microphone_open == 1);
    CHECK(platform_audio_mic_ready(&audio));
    microphone_frames = 3;
    platform_audio_mic_enqueue(&audio, heard, 8);
    CHECK(heard[0] == 0);
    platform_audio_mic_record(&audio, 1);
    platform_audio_mic_enqueue(&audio, heard, 8);
    CHECK(heard[0] == 7 && heard[2] == 7 && heard[3] == 0);

    platform_audio_close(&audio);
    CHECK(device_open == 0 && microphone_open == 0);
    CHECK(!platform_audio_mic_ready(&audio));

    /* no device, no microphone: silent, not fatal */
    device_result = -1;
    platform.audio.mic_open = NULL;
    platform_configure(&platform);
    platform_audio_open(&audio);
    CHECK(device_open == 0);
    platform_audio_enqueue(&audio, first, sizeof first);
    CHECK(platform_audio_mic_open(&audio) != 0);
    platform_audio_close(&audio);
}

int main(void)
{
    CHECK(strcmp(nds_platform_default()->name, "linux") == 0);
    test_locks();
    test_files();
    test_shared_memory();
    test_sound();
    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
