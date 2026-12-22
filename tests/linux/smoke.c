/* Runs the test program in the core without a window and checks what came out:
 * the processor's own results, both screens, sound, save memory, save states,
 * input, the OpenGL ES output and a clean end. */
#define EGL_EGLEXT_PROTOTYPES
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <fcntl.h>
#include <getopt.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#include "rom/mix.h"
#include "rom/shared.h"
#include "seedlessds/control.h"
#include "seedlessds/nds.h"
#include "seedlessds/platform.h"

#define WIDTH 256
#define HEIGHT 192
#define PIXELS (WIDTH * HEIGHT)
#define RECORD_BYTES (12 + PIXELS * 3)
#define FRAME_BYTES (RECORD_BYTES * 2)
#define WAIT_SECONDS 90
#define STATE_FRAMES 30
#define SETTLE_FRAMES 20
#define KEY_START (1u << 10)     /* the frontend's bit */
#define DS_START (1u << 3)       /* the console's bit */
#define KEY_SELECT (1u << 11)
#define FIXED_CLOCK 1000000000   /* September 2001 */

#define CONFIG_FRAMESKIP_OFF (UINT64_C(1) << 5)
#define CONFIG_THREADED_3D (UINT64_C(1) << 28)
#define CONFIG_SOUND (UINT64_C(1) << 31)
#define CONFIG_HIRES_3D (UINT64_C(1) << 41)

static const char *rom_path;
static const char *capture_path;
static const char *root_path;
static uint64_t frame_count = 300;
static uint64_t config_bits = CONFIG_FRAMESKIP_OFF | CONFIG_SOUND;
static unsigned compose_threads;
static int use_gl;
static int failures;

#define CHECK(condition, ...) do { \
    if (!(condition)) { \
        failures++; \
        fprintf(stderr, "FAILED: "); \
        fprintf(stderr, __VA_ARGS__); \
        fputc('\n', stderr); \
    } \
} while (0)

static void die(const char *what)
{
    nds_control_status_t status;
    nds_control_status(&status);
    fprintf(stderr, "FAILED: %s (frames %llu, output %llu, target %llu, paused %u, error %d)\n", what,
            (unsigned long long)status.frames, (unsigned long long)status.output_frames,
            (unsigned long long)status.target, status.paused, status.error);
    abort();
}

/* --- platform callbacks --- */

static pthread_t audio_thread;
static atomic_int audio_running;
static atomic_int audio_peak;
static atomic_ulong audio_frames;
static atomic_int audio_opens, audio_closes, log_lines, log_errors;
static nds_audio_fill_fn audio_fill;
static void *audio_fill_user;

static void *audio_main(void *arg)
{
    int16_t samples[441 * 2];
    const struct timespec period = { 0, 10000000 };
    (void)arg;
    while (atomic_load(&audio_running)) {
        audio_fill(audio_fill_user, samples, 441);
        for (size_t i = 0; i < 441 * 2; i++) {
            int level = abs(samples[i]);
            if (level > atomic_load(&audio_peak))
                atomic_store(&audio_peak, level);
        }
        atomic_fetch_add(&audio_frames, 441);
        nanosleep(&period, NULL);
    }
    return NULL;
}

static int audio_open(void *user, unsigned rate, unsigned channels, nds_audio_fill_fn fill, void *fill_user)
{
    CHECK(user == &failures, "audio.open got another user pointer");
    CHECK(rate == 44100 && channels == 2, "audio.open asks for %u Hz, %u channels", rate, channels);
    audio_fill = fill;
    audio_fill_user = fill_user;
    atomic_store(&audio_running, 1);
    atomic_fetch_add(&audio_opens, 1);
    return pthread_create(&audio_thread, NULL, audio_main, NULL);
}

static void audio_close(void *user)
{
    (void)user;
    atomic_store(&audio_running, 0);
    pthread_join(audio_thread, NULL);
    atomic_fetch_add(&audio_closes, 1);
}

static void log_message(void *user, int level, const char *message)
{
    (void)user;
    atomic_fetch_add(&log_lines, 1);
    if (level >= NDS_LOG_ERROR)
        atomic_fetch_add(&log_errors, 1);
    fprintf(stderr, "core[%d]: %s\n", level, message);
}

/* --- running the core --- */

static nds_t *core;
static atomic_int load_result;

static void *load_main(void *arg)
{
    const nds_rom_open_t open = {
        .path = rom_path,
        .config_bits = config_bits,
        .run_limit_us = UINT64_MAX,
        .state_slot = -1,
    };
    (void)arg;
    atomic_store(&load_result, nds_load_rom(core, &open));
    return NULL;
}

static void wait_paused(const char *what)
{
    const struct timespec pause = { 0, 2000000 };
    nds_control_status_t status;
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (;;) {
        nds_control_status(&status);
        if (status.paused && !status.state_busy)
            return;
        clock_gettime(CLOCK_MONOTONIC, &now);
        if (now.tv_sec - start.tv_sec > WAIT_SECONDS)
            die(what);
        nanosleep(&pause, NULL);
    }
}

static void step(uint64_t frames, const char *what)
{
    if (!nds_control_step(frames))
        die(what);
    wait_paused(what);
}

static void state(unsigned slot, int load)
{
    nds_control_status_t status;
    uint64_t ticket = nds_control_request_state(slot, load);
    if (ticket == 0)
        die("save state request refused");
    for (int turns = 0;; turns++) {
        const struct timespec pause = { 0, 2000000 };
        nds_control_status(&status);
        if (status.state_completed >= ticket)
            break;
        if (turns > WAIT_SECONDS * 500)
            die("save state request not served");
        nanosleep(&pause, NULL);
    }
    CHECK(status.state_result == 0, "save state %s returned %d", load ? "load" : "save", status.state_result);
    wait_paused("save state");
}

static const volatile shared_t *shared(void)
{
    return (const volatile shared_t *)(const void *)((const uint8_t *)nds_main_ram(core) + SHARED_OFFSET);
}

static uint8_t *read_file(const char *path, size_t *size)
{
    struct stat info;
    int fd = open(path, O_RDONLY);
    uint8_t *data;
    size_t used = 0;
    *size = 0;
    if (fd < 0)
        return NULL;
    if (fstat(fd, &info) != 0 || (data = malloc((size_t)info.st_size + 1)) == NULL) {
        close(fd);
        return NULL;
    }
    while (used < (size_t)info.st_size) {
        ssize_t got = read(fd, data + used, (size_t)info.st_size - used);
        if (got <= 0)
            break;
        used += (size_t)got;
    }
    close(fd);
    *size = used;
    return data;
}

/* of the pixels, without the frame numbers */
static uint64_t hash(const uint8_t *data, size_t frames)
{
    uint64_t value = UINT64_C(0xCBF29CE484222325);
    for (size_t record = 0; record < frames * 2; record++)
        for (size_t i = 12; i < RECORD_BYTES; i++)
            value = (value ^ data[record * RECORD_BYTES + i]) * UINT64_C(0x100000001B3);
    return value;
}

static unsigned colours(const uint8_t *rgb)
{
    static uint8_t seen[1 << 15];
    unsigned count = 0;
    memset(seen, 0, sizeof seen);
    for (size_t i = 0; i < PIXELS; i++) {
        unsigned key = (unsigned)(rgb[i * 3] >> 3) << 10 | (unsigned)(rgb[i * 3 + 1] >> 3) << 5 | rgb[i * 3 + 2] >> 3;
        count += !seen[key];
        seen[key] = 1;
    }
    return count;
}

static void capture_start(const char *path)
{
    nds_control_status_t status;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        die("cannot create the capture file");
    nds_control_status(&status);
    if (!nds_control_capture(fd, status.output_frames + 1, UINT32_MAX, 0))
        die("capture refused");
    close(fd);
}

static size_t capture_stop(const char *path, uint8_t **data)
{
    nds_control_status_t status;
    size_t size;
    nds_control_status(&status);
    CHECK(status.error == 0, "capture error %d", status.error);
    nds_control_cancel_capture();
    *data = read_file(path, &size);
    CHECK(*data != NULL, "no capture in %s", path);
    /* a frame may be cut off between its two screens */
    return size / FRAME_BYTES;
}

/* --- checks --- */

static void check_results(void)
{
    static const char *const names9[CHECK9_COUNT] = {
        "ARM", "THUMB", "ITCM", "divider", "square root", "DMA", "timers", "BIOS divide",
        "BIOS square root", "BIOS CRC16", "block transfer", "DSP", "rewritten code", "VRAM",
    };
    static const char *const names7[CHECK7_COUNT] = {
        "ARM", "THUMB", "DMA", "BIOS divide", "BIOS CRC16", "save memory",
    };
    const volatile shared_t *results = shared();
    const uint32_t wanted = mix(MIX_SEED, MIX_ROUNDS);

    CHECK(results->magic9 == SHARED_MAGIC, "the ARM9 program did not start");
    CHECK(results->magic7 == SHARED_MAGIC, "the ARM7 program did not start");
    for (unsigned i = 0; i < CHECK9_COUNT; i++)
        CHECK((results->passed9 & ~results->failed9) >> i & 1, "ARM9 check \"%s\": 0x%08X (%s)", names9[i],
              results->values9[i], results->failed9 >> i & 1 ? "wrong" : "not reached");
    for (unsigned i = 0; i < CHECK7_COUNT; i++)
        CHECK((results->passed7 & ~results->failed7) >> i & 1, "ARM7 check \"%s\": 0x%08X (%s)", names7[i],
              results->values7[i], results->failed7 >> i & 1 ? "wrong" : "not reached");
    if (results->failed9 >> CHECK9_DSP & 1)
        for (unsigned i = 0; i < 4; i++)
            fprintf(stderr, "  dsp[%u] = 0x%08X\n", i, results->dsp[i]);
    CHECK(results->mix_arm9 == wanted, "ARM9 ARM code: 0x%08X, the host has 0x%08X", results->mix_arm9, wanted);
    CHECK(results->mix_thumb9 == wanted, "ARM9 THUMB code: 0x%08X, the host has 0x%08X", results->mix_thumb9, wanted);
    CHECK(results->mix_itcm == wanted, "ARM9 ITCM code: 0x%08X, the host has 0x%08X", results->mix_itcm, wanted);
    CHECK(results->mix_arm7 == wanted, "ARM7 ARM code: 0x%08X, the host has 0x%08X", results->mix_arm7, wanted);
    CHECK(results->mix_thumb7 == wanted, "ARM7 THUMB code: 0x%08X, the host has 0x%08X", results->mix_thumb7, wanted);
    printf("program: ARM9 %u frames, ARM7 %u frames, checks 0x%04X/0x%02X\n",
           results->frames9, results->frames7, results->passed9, results->passed7);
    CHECK(results->frames9 >= frame_count * 9 / 10 - 20, "the ARM9 program is slow: %u frames", results->frames9);
    CHECK(results->frames7 >= frame_count * 9 / 10 - 20, "the ARM7 program is slow: %u frames", results->frames7);
}

static void check_capture(const uint8_t *data, size_t frames)
{
    size_t changes[2] = { 0, 0 };
    CHECK(frames + 5 >= frame_count, "only %zu of %llu frames captured", frames, (unsigned long long)frame_count);
    if (frames < 2)
        return;
    for (unsigned screen = 0; screen < 2; screen++) {
        const uint8_t *last = data + (frames - 1) * FRAME_BYTES + screen * RECORD_BYTES + 12;
        unsigned count = colours(last);
        CHECK(count >= 32, "screen %u shows %u colours", screen, count);
        for (size_t i = 1; i < frames; i++)
            changes[screen] += memcmp(data + i * FRAME_BYTES + screen * RECORD_BYTES + 12,
                                      data + (i - 1) * FRAME_BYTES + screen * RECORD_BYTES + 12, PIXELS * 3) != 0;
        CHECK(changes[screen] >= frames * 3 / 4, "screen %u changed in %zu of %zu frames", screen,
              changes[screen], frames);
        printf("screen %u: %u colours, changed in %zu of %zu frames\n", screen, count, changes[screen], frames);
    }
}

static void check_states(const char *path)
{
    uint8_t *before, *after;
    size_t frames_before, frames_after, frames;
    uint32_t saved;
    char file[PATH_MAX];
    struct stat info;

    state(1, 0);
    saved = shared()->frames9;
    snprintf(file, sizeof file, "%s/user/savestates/smoke_1.dss", root_path);
    CHECK(stat(file, &info) == 0 && info.st_size > 0, "no save state at %s", file);

    capture_start(path);
    step(STATE_FRAMES + 4, "frames after the save state");
    frames_before = capture_stop(path, &before);
    CHECK(shared()->frames9 > saved, "the program stands still after a save state");

    state(1, 1);
    CHECK(shared()->frames9 == saved, "the save state brought back frame %u, not %u", shared()->frames9, saved);
    capture_start(path);
    step(STATE_FRAMES + 4, "frames after loading the state");
    frames_after = capture_stop(path, &after);

    frames = frames_before < frames_after ? frames_before : frames_after;
    CHECK(frames >= STATE_FRAMES - 2, "only %zu frames after the state", frames);
    /* Loading leaves one more old frame on its way to the screen. Behind that
     * the program has to draw the same as after saving. */
    size_t different = 0;
    for (size_t i = 5; i + 1 < frames; i++)
        for (unsigned screen = 0; screen < 2; screen++)
            different += memcmp(before + i * FRAME_BYTES + screen * RECORD_BYTES + 12,
                                after + (i + 1) * FRAME_BYTES + screen * RECORD_BYTES + 12, PIXELS * 3) != 0;
    CHECK(different == 0, "%zu of %zu screens differ after loading the state", different, (frames - 6) * 2);
    printf("save state: %zu frames after loading it, %zu screens differ\n", frames, different);
    unlink(path);
    free(before);
    free(after);
}

/* the core's (state.c); the machine is only passed on */
int32_t state_save_slot(uint8_t *machine, uint32_t slot, void *top, void *bottom);
uint32_t state_write_pending(void);
extern uint8_t machine[] __asm__("nds_machine");

static atomic_int slow_card;

int fsync(int fd)
{
    if (atomic_load(&slow_card))
        usleep(300000);
    return (int)syscall(SYS_fsync, fd);
}

/* A second state while the card still takes the first. */
static void check_two_states(void)
{
    char file[PATH_MAX];
    struct stat info;

    atomic_store(&slow_card, 1);
    CHECK(state_save_slot(machine, 2, NULL, NULL) == 0, "the first of two states");
    CHECK(state_save_slot(machine, 3, NULL, NULL) == 0, "the second of two states");
    for (int turns = 0; state_write_pending(); turns++) {
        if (turns > WAIT_SECONDS * 100)
            die("the states are not written");
        usleep(10000);
    }
    atomic_store(&slow_card, 0);
    for (unsigned slot = 2; slot <= 3; slot++) {
        snprintf(file, sizeof file, "%s/user/savestates/smoke_%u.dss", root_path, slot);
        if (stat(file, &info) != 0 || info.st_size == 0)
            CHECK(0, "no save state at %s", file);
        else
            state(slot, 1);
    }
    snprintf(file, sizeof file, "%s/user/savestates/_savestate_temp.dss", root_path);
    CHECK(access(file, F_OK) != 0, "%s is left", file);
}

static void check_input(void)
{
    nds_input_t input = { .keys = KEY_START };
    CHECK(shared()->keys == 0, "keys 0x%03X before any was pressed", shared()->keys);
    nds_input_set(core, &input);
    step(4, "frames with a key");
    CHECK(shared()->keys == DS_START, "Start gives keys 0x%03X", shared()->keys);
    input.keys = 0;
    nds_input_set(core, &input);
    step(4, "frames without a key");
    CHECK(shared()->keys == 0, "keys 0x%03X after release", shared()->keys);
}

static EGLDisplay display;

static void gl_open(void)
{
    static const EGLint config_wants[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE,
    };
    static const EGLint surface_wants[] = { EGL_WIDTH, WIDTH, EGL_HEIGHT, HEIGHT * 2, EGL_NONE };
    static const EGLint context_wants[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLConfig config;
    EGLint count = 0;

    display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL);
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, NULL, NULL))
        die("no EGL display");
    if (!eglChooseConfig(display, config_wants, &config, 1, &count) || count < 1)
        die("no EGL configuration");
    EGLSurface surface = eglCreatePbufferSurface(display, config, surface_wants);
    EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, context_wants);
    if (surface == EGL_NO_SURFACE || context == EGL_NO_CONTEXT || !eglMakeCurrent(display, surface, surface, context))
        die("no OpenGL ES 2 context");
    printf("OpenGL ES: %s, %s\n", (const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
}

static void check_gl(const char *shader, int exact)
{
    /* triangles for the upper half, the lower half and twice everything */
    static const GLfloat positions[24 * 2] = {
        -1, 1, -1, 0, 1, 0, -1, 1, 1, 0, 1, 1,
        -1, 0, -1, -1, 1, -1, -1, 0, 1, -1, 1, 0,
        -1, 1, -1, -1, 1, -1, -1, 1, 1, -1, 1, 1,
        -1, 1, -1, -1, 1, -1, -1, 1, 1, -1, 1, 1,
    };
    /* the same with the picture upright for the window; upside down for the
     * passes that draw into a texture */
    static const GLfloat coordinates[24 * 2] = {
        0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0,
        0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0,
        0, 0, 0, 1, 1, 1, 0, 0, 1, 1, 1, 0,
        0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 1, 1,
    };
    static uint8_t drawn[PIXELS * 2 * 4];
    const int scale = config_bits & CONFIG_HIRES_3D ? 2 : 1;
    char path[PATH_MAX];
    uint8_t *frames_data;
    GLuint buffer, textures[2];
    GLenum error;

    glGenBuffers(1, &buffer);
    glBindBuffer(GL_ARRAY_BUFFER, buffer);
    glBufferData(GL_ARRAY_BUFFER, 4416, NULL, GL_DYNAMIC_DRAW);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof positions, positions);
    glBufferSubData(GL_ARRAY_BUFFER, 2208, sizeof coordinates, coordinates);
    glGenTextures(2, textures);
    for (unsigned i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, textures[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, WIDTH * scale, HEIGHT * scale, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    int32_t loaded = nds_fx_load(core, shader, 0, 2208);
    CHECK(loaded == 0, "%s: nds_fx_load returned %d", shader, loaded);
    nds_fx_setup(core, WIDTH * scale, HEIGHT * scale, 0, 0, WIDTH, HEIGHT * 2);
    const nds_fx_frame_t frame = {
        .texture_top = textures[0], .texture_bottom = textures[1],
        .vertex_top = 0, .vertex_bottom = 6, .vertex_intermediate = 18,
        .top_width = WIDTH, .top_height = HEIGHT, .bottom_width = WIDTH, .bottom_height = HEIGHT,
    };
    nds_fx_render(core, &frame);
    glReadPixels(0, 0, WIDTH, HEIGHT * 2, GL_RGBA, GL_UNSIGNED_BYTE, drawn);
    /* nds_fx_render() ends with glActiveTexture(0), an invalid value */
    while ((error = glGetError()) != GL_NO_ERROR)
        CHECK(error == GL_INVALID_ENUM, "%s: OpenGL error 0x%04X", shader, error);

    /* The frame that was drawn is one of the next in a capture. */
    unsigned lit = 0, best = PIXELS * 2;
    for (size_t i = 0; i < PIXELS * 2; i++)
        lit += (drawn[i * 4] | drawn[i * 4 + 1] | drawn[i * 4 + 2]) != 0;
    snprintf(path, sizeof path, "%s.gl", capture_path);
    capture_start(path);
    step(6, "frames after drawing");
    size_t frames = capture_stop(path, &frames_data);
    for (size_t i = 0; i < frames; i++) {
        unsigned different = 0;
        for (unsigned y = 0; y < HEIGHT * 2; y++)
            for (unsigned x = 0; x < WIDTH; x++) {
                const uint8_t *is = drawn + ((HEIGHT * 2 - 1 - y) * WIDTH + x) * 4;
                const uint8_t *want = frames_data + i * FRAME_BYTES + (y / HEIGHT) * RECORD_BYTES + 12
                    + ((y % HEIGHT) * WIDTH + x) * 3;
                /* the capture has blue first */
                different += is[0] != want[2] || is[1] != want[1] || is[2] != want[0];
            }
        if (different < best)
            best = different;
    }
    unlink(path);
    free(frames_data);
    CHECK(lit > PIXELS / 2, "%s: only %u pixels drawn", shader, lit);
    if (exact)
        CHECK(best == 0, "%s: %u of %u pixels differ from the core's screens", shader, best, PIXELS * 2);
    printf("%s: %u pixels lit, %u differ from the core's screens\n", shader, lit, best);
    glDeleteTextures(2, textures);
    glDeleteBuffers(1, &buffer);
}

static void check_backup(void)
{
    char path[PATH_MAX];
    size_t size;
    uint8_t *data;
    unsigned bad = 0;
    snprintf(path, sizeof path, "%s/user/backup/smoke.dsv", root_path);
    data = read_file(path, &size);
    CHECK(data != NULL && size >= BACKUP_ADDRESS + BACKUP_BYTES, "no save file at %s", path);
    if (data != NULL && size >= BACKUP_ADDRESS + BACKUP_BYTES)
        for (unsigned i = 0; i < BACKUP_BYTES; i++)
            bad += data[BACKUP_ADDRESS + i] != BACKUP_BYTE(i);
    CHECK(bad == 0, "%u wrong bytes in the save file", bad);
    free(data);
}

static uint32_t saved_in_file(void)
{
    char path[PATH_MAX];
    size_t size;
    uint32_t value = 0;
    snprintf(path, sizeof path, "%s/user/backup/smoke.dsv", root_path);
    uint8_t *data = read_file(path, &size);
    if (data != NULL && size >= SAVED_ADDRESS + sizeof value)
        memcpy(&value, data + SAVED_ADDRESS, sizeof value);
    free(data);
    return value;
}

/* The game saves; the core writes the file a second later or when it ends. */
static uint32_t save_in_game(void)
{
    nds_input_t input = { .keys = KEY_SELECT };
    nds_input_set(core, &input);
    step(8, "frames with Select");
    uint32_t saved = shared()->saved;
    CHECK(saved != 0, "the program did not save");
    CHECK(saved_in_file() != saved, "the save is written at once, so this shows nothing");
    return saved;
}

/* one game from start to end; the core wants nds_create() before each */
static uint64_t session(const nds_platform_t *platform, unsigned number)
{
    char extra[PATH_MAX];
    pthread_t loader;
    uint8_t *data;
    size_t frames;
    uint64_t value = 0;
    uint32_t saved = 0;

    core = nds_create(platform, 0, 0);
    if (core == NULL)
        die("nds_create failed");
    nds_apply_config(core, config_bits);
    nds_control_begin(FIXED_CLOCK, 1, compose_threads);
    if (!nds_control_run_to(frame_count))
        die("cannot set the frame to run to");
    capture_start(capture_path);
    pthread_create(&loader, NULL, load_main, NULL);
    wait_paused("the first frames");

    frames = capture_stop(capture_path, &data);
    check_capture(data, frames);
    /* Leave out the first frames: a second start still has the picture of the
     * first in its buffers. */
    if (frames > frame_count - SETTLE_FRAMES)
        value = hash(data + (frames - (frame_count - SETTLE_FRAMES)) * FRAME_BYTES, frame_count - SETTLE_FRAMES);
    free(data);
    check_results();
    if (number == 0) {
        snprintf(extra, sizeof extra, "%s.state", capture_path);
        check_states(extra);
        check_input();
        if (use_gl) {
            check_gl("SeedlessDS/shaders/None.dfx", !(config_bits & CONFIG_HIRES_3D));
            check_gl("SeedlessDS/shaders/Scale2X.dfx", 0);
        }
        check_two_states();
    } else {
        saved = save_in_game();
    }

    nds_control_end();
    nds_quit(core);
    pthread_join(loader, NULL);
    CHECK(atomic_load(&load_result) == 1, "nds_load_rom returned %d", atomic_load(&load_result));
    check_backup();
    CHECK(saved == 0 || saved_in_file() == saved, "a save just before the end is lost: %u in the file, not %u",
          saved_in_file(), saved);
    return value;
}

int main(int argc, char **argv)
{
    static const struct option options[] = {
        { "rom", required_argument, NULL, 'r' },
        { "root", required_argument, NULL, 'd' },
        { "capture", required_argument, NULL, 'c' },
        { "frames", required_argument, NULL, 'f' },
        { "threads", required_argument, NULL, 't' },
        { "threaded-3d", no_argument, NULL, '3' },
        { "hires", no_argument, NULL, 'h' },
        { "gl", no_argument, NULL, 'g' },
        { NULL, 0, NULL, 0 },
    };
    const nds_platform_t platform = {
        .user = &failures,
        .name = "test",
        .audio = { .open = audio_open, .close = audio_close },
        .log = log_message,
    };
    char version[64];
    int option;

    while ((option = getopt_long(argc, argv, "", options, NULL)) != -1)
        switch (option) {
        case 'r': rom_path = optarg; break;
        case 'd': root_path = optarg; break;
        case 'c': capture_path = optarg; break;
        case 'f': frame_count = strtoull(optarg, NULL, 10); break;
        case 't':
            compose_threads = (unsigned)strtoul(optarg, NULL, 10);
            config_bits |= (uint64_t)(compose_threads & 15u) << 16;
            break;
        case '3': config_bits |= CONFIG_THREADED_3D; break;
        case 'h': config_bits |= CONFIG_HIRES_3D; break;
        case 'g': use_gl = 1; break;
        default: return 2;
        }
    if (rom_path == NULL || root_path == NULL || capture_path == NULL) {
        fprintf(stderr, "usage: %s --rom smoke.nds --root DIR --capture FILE"
                " [--frames N] [--threads N] [--threaded-3d] [--hires] [--gl]\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    setenv("SEEDLESS_ROOT", root_path, 1);
    setenv("TZ", "UTC", 1);
    snprintf(version, sizeof version, "%s", nds_version_string());
    printf("core %s\n", version);

    if (use_gl)
        gl_open();
    uint64_t first = session(&platform, 0);
    uint64_t second = session(&platform, 1);
    CHECK(first == second, "the second start drew other frames than the first");
    nds_destroy(core);

    CHECK(atomic_load(&audio_opens) > 0 && atomic_load(&audio_opens) == atomic_load(&audio_closes),
          "the audio device was opened %d times and closed %d times", atomic_load(&audio_opens),
          atomic_load(&audio_closes));
    CHECK(atomic_load(&audio_peak) > 1000, "sound peak %d", atomic_load(&audio_peak));
    CHECK(atomic_load(&log_errors) == 0, "%d errors in the log", atomic_load(&log_errors));
    printf("sound: peak %d in %lu samples\n", atomic_load(&audio_peak), atomic_load(&audio_frames));
    printf("frames: %016llx\n", (unsigned long long)first);
    if (failures)
        printf("%d checks FAILED\n", failures);
    else
        printf("all checks passed\n");
    return failures != 0;
}
