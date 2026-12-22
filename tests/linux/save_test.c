/* What must never happen to a player's save: a shorter save file read as a
 * blank one, and a save state replaced by one the card had no room for. */
#include <fcntl.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "blob_symbols.h"
#include "core_internals.h"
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

static void check_state(int full, int compressed)
{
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
    state_write_finish(job);

    memcpy(&value, job + STATE_PENDING, sizeof value);
    CHECK(value == 0, "the state writer is still busy");
    size_t got = get("savestates/game_8.dss", after, size * 2);
    if (full)
        CHECK(got == sizeof old && memcmp(after, old, sizeof old) == 0,
              "a full card: the older save state is gone (%zu bytes)", got);
    else
        CHECK(got > 0x40 && after[0] == 0x5a && (compressed || got == size),
              "the save state was not written (%zu bytes)", got);
    CHECK(access(path, F_OK) != 0, "the temporary save state is left");
    free(after);
}

int main(void)
{
    char path[PATH_MAX];
    if (mkdtemp(root) == NULL)
        return 2;
    setenv("SEEDLESS_ROOT", root, 1);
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
    check_state(0, 0);
    check_state(0, 1);
    check_state(1, 0);
    check_state(1, 1);

    if (failures == 0)
        printf("save_test: all checks passed\n");
    return failures != 0;
}
