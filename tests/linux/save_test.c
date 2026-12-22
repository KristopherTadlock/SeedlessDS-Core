/* What must never happen to a player's save: a shorter save file read as a
 * blank one, a save dropped or left with holes because the card was full, and a
 * save state replaced by one that is not on the card. */
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "blob_symbols.h"
#include "core_internals.h"
#include "seedlessds/platform.h"
#include "spi/spi.h"

#define SAVE_BYTES 0x2000u
#define OLD_BYTES 0x200u

/* what state_write_finish() takes: the folder, the name in it, the file and
 * the block to write */
#define STATE_NAME 0x400
#define STATE_FILE 0x808
#define STATE_START 0x820
#define STATE_END 0x828
#define STATE_BLOCK 0x830
#define STATE_COMPRESSED 0x838
#define STATE_PENDING 0x83c
#define STATE_BYTES 0x900

void *state_write_finish(void *arg);

static unsigned failures;
static char root[] = "/tmp/seedless-save-XXXXXX";

#define CHECK(condition, ...) do { \
    if (!(condition)) { \
        failures++; \
        fprintf(stderr, "FAILED: "); \
        fprintf(stderr, __VA_ARGS__); \
        fputc('\n', stderr); \
    } \
} while (0)

static atomic_int syncs, sync_fails;
static int errors_logged;

/* in place of the C library's */
int fsync(int fd)
{
    atomic_fetch_add(&syncs, 1);
    if (atomic_load(&sync_fails)) {
        errno = EIO;
        return -1;
    }
    return (int)syscall(SYS_fsync, fd);
}

static void log_message(void *user, int level, const char *message)
{
    (void)user;
    errors_logged += level >= NDS_LOG_ERROR;
    fprintf(stderr, "%s\n", message);
}

static void host(char *path, const char *name)
{
    snprintf(path, PATH_MAX, "%s/user/%s", root, name);
}

static void put(const char *name, const void *data, size_t size)
{
    char path[PATH_MAX];
    host(path, name);
    FILE *file = fopen(path, "wb");
    if (file == NULL || fwrite(data, 1, size, file) != size || fclose(file) != 0)
        abort();
}

static size_t get(const char *name, void *data, size_t size)
{
    char path[PATH_MAX];
    host(path, name);
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return 0;
    size = fread(data, 1, size, file);
    fclose(file);
    return size;
}

static void check_backup(size_t old_bytes)
{
    static spi_memory_t memory;
    static uint8_t buffer[SAVE_BYTES], old[SAVE_BYTES], file[SAVE_BYTES * 2];
    unsigned kept = 0, blank = 0;

    memset(&memory, 0, sizeof memory);
    for (size_t i = 0; i < old_bytes; i++)
        old[i] = (uint8_t)(i * 7 + 1);
    put("backup/short.sav", old, old_bytes);
    spi_memory_mount(&memory, 2, buffer, SAVE_BYTES, "User/backup/short.sav", 0, 0);
    for (size_t i = 0; i < SAVE_BYTES; i++) {
        if (i < old_bytes)
            kept += buffer[i] == old[i];
        else
            blank += buffer[i] == 0xff;
    }
    CHECK(kept == old_bytes, "a save of %zu bytes: %u bytes read", old_bytes, kept);
    CHECK(blank == SAVE_BYTES - old_bytes, "a save of %zu bytes: %u blank bytes behind it", old_bytes, blank);
    CHECK(memory.file != NULL, "a save of %zu bytes: no file open", old_bytes);

    spi_memory_save_file(&memory);
    spi_memory_close_file(&memory);
    size_t size = get("backup/short.sav", file, sizeof file);
    CHECK(size == SAVE_BYTES, "a save of %zu bytes is %zu bytes long after saving", old_bytes, size);
    CHECK(memcmp(file, old, old_bytes) == 0, "a save of %zu bytes changed", old_bytes);
}

/* A card that is full for a while. */
static void check_full_card(void)
{
    static spi_memory_t memory;
    static uint8_t buffer[SAVE_BYTES], file[SAVE_BYTES * 2];

    memset(&memory, 0, sizeof memory);
    spi_memory_mount(&memory, 2, buffer, SAVE_BYTES, "User/backup/full.dsv", 0, 1);
    void *room = memory.file;
    memory.file = fopen("/dev/full", "rb+");
    if (room == NULL || memory.file == NULL)
        abort();
    for (size_t i = 0; i < SAVE_BYTES; i++)
        buffer[i] = (uint8_t)(i * 7 + (i >> 8) + 1);
    errors_logged = 0;
    CHECK(spi_memory_save_file(&memory) != 0, "a full card: no error");
    CHECK(memory.save_countdown != 0, "a full card: the save is not tried again");
    CHECK(errors_logged == 1, "a full card: %d errors in the log", errors_logged);
    spi_memory_save_file(&memory);
    CHECK(errors_logged == 1, "a full card: every try is in the log");

    /* There is room again, and the game has changed one byte since. */
    fclose(memory.file);
    memory.file = room;
    buffer[0x1234] ^= 0xff;
    memory.dirty_sectors[0] |= 1u << (0x1234 >> 9);
    atomic_store(&syncs, 0);
    memory.save_countdown = 1;
    spi_memory_save_tick(&memory);
    CHECK(memory.save_countdown == 0, "the save is still not written");
    size_t size = get("backup/full.dsv", file, sizeof file);
    CHECK(size == SAVE_BYTES + 122, "the save is %zu bytes long", size);
    CHECK(memcmp(file, buffer, SAVE_BYTES) == 0, "the save has holes");
    for (int turns = 0; atomic_load(&syncs) == 0 && turns < 500; turns++)
        usleep(10000);
    CHECK(atomic_load(&syncs) != 0, "the save stays in memory");
    spi_memory_close_file(&memory);
}

/* The temporary file and the slot can be on two cards. */
static void check_two_cards(void)
{
    char from[] = "/dev/shm/seedless-save-XXXXXX", to[PATH_MAX], data[32] = "";
    struct stat one, other;
    int fd = mkstemp(from);

    put("savestates/moved.dss", "old", 3);
    host(to, "savestates/moved.dss");
    if (fd < 0 || write(fd, "new state", 9) != 9 || close(fd) != 0 || stat(from, &one) != 0 || stat(to, &other) != 0)
        abort();
    CHECK(one.st_dev != other.st_dev, "/dev/shm and /tmp are one file system, so this shows nothing");
    CHECK(files_jni_env_invoke_and_release(from, to) == 0, "a state cannot move to another card");
    CHECK(get("savestates/moved.dss", data, sizeof data) == 9 && memcmp(data, "new state", 9) == 0,
          "the state on the other card is \"%s\"", data);
    CHECK(access(from, F_OK) != 0, "the state is still on the first card");
    unlink(from);
}

static void check_no_folder(void)
{
    static spi_memory_t memory;
    static uint8_t buffer[SAVE_BYTES];
    memset(&memory, 0, sizeof memory);
    spi_memory_mount(&memory, 2, buffer, SAVE_BYTES, "/proc/no such folder/save.sav", 0, 0);
    CHECK(memory.file == NULL, "a save file in a folder that cannot be made");
    CHECK(buffer[0] == 0xff && buffer[SAVE_BYTES - 1] == 0xff, "the save memory is not blank");
    spi_memory_save_file(&memory);
}

enum { GOOD, FULL, FAILING };

static void check_state(int card, int compressed)
{
    const int full = card == FULL;
    static uint8_t job[STATE_BYTES];
    static const char old[] = "the older save state";
    const size_t size = 0x4000;
    char path[PATH_MAX];
    uint8_t *block = malloc(size), *after = malloc(size * 2), *end = block + size;
    FILE *file;
    uint32_t value;

    put("savestates/game_8.dss", old, sizeof old);
    host(path, "savestates/_savestate_temp.dss");
    file = fopen(path, "wb");
    if (full) {
        /* the name stays, the data goes where nothing fits */
        if (file != NULL)
            fclose(file);
        file = fopen("/dev/full", "wb");
    }
    if (file == NULL || block == NULL || after == NULL)
        abort();
    memset(block, 0x5a, size);
    memset(job, 0, sizeof job);
    strcpy((char *)job, "User/savestates");
    strcpy((char *)job + STATE_NAME, "game_8.dss");
    memcpy(job + STATE_FILE, &file, sizeof file);
    memcpy(job + STATE_START, &block, sizeof block);
    memcpy(job + STATE_END, &end, sizeof end);
    memcpy(job + STATE_BLOCK, &block, sizeof block);
    job[STATE_COMPRESSED] = (uint8_t)compressed;
    value = 1;
    memcpy(job + STATE_PENDING, &value, sizeof value);
    atomic_store(&sync_fails, card == FAILING);
    state_write_finish(job);
    atomic_store(&sync_fails, 0);

    memcpy(&value, job + STATE_PENDING, sizeof value);
    CHECK(value == 0, "the state writer is still busy");
    size_t got = get("savestates/game_8.dss", after, size * 2);
    if (card != GOOD)
        CHECK(got == sizeof old && memcmp(after, old, sizeof old) == 0,
              "a %s card: the older save state is gone (%zu bytes)", full ? "full" : "failing", got);
    else
        CHECK(got > 0x40 && after[0] == 0x5a && (compressed || got == size),
              "the save state was not written (%zu bytes)", got);
    CHECK(access(path, F_OK) != 0, "the temporary save state is left");
    free(after);
}

int main(void)
{
    const nds_platform_t platform = { .name = "test", .log = log_message };
    char path[PATH_MAX];
    if (mkdtemp(root) == NULL)
        return 2;
    setenv("SEEDLESS_ROOT", root, 1);
    platform_configure(&platform);
    snprintf(path, sizeof path, "%s/user", root);
    mkdir(path, 0755);
    host(path, "backup");
    mkdir(path, 0755);
    host(path, "savestates");
    mkdir(path, 0755);

    check_backup(OLD_BYTES);
    check_backup(SAVE_BYTES);
    check_backup(0);
    check_no_folder();
    check_full_card();
    check_two_cards();
    for (int compressed = 0; compressed <= 1; compressed++) {
        check_state(GOOD, compressed);
        check_state(FULL, compressed);
        check_state(FAILING, compressed);
    }

    if (failures == 0)
        printf("save_test: all checks passed\n");
    return failures != 0;
}
