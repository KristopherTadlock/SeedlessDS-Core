#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "core/data_paths.h"
#include "seedlessds/platform.h"
#include "core_internals.h"
#include "platform/linux/linux_platform.h"

#define HOST_PATH_BYTES 4096

/* What files.c expects back: the host path, a descriptor that is already open
 * or -1, and the display name. */
typedef struct {
    char *path;
    uint32_t fd;
    char *name;
} opened_file_t;

_Static_assert(offsetof(opened_file_t, fd) == 8 && offsetof(opened_file_t, name) == 16,
               "files.c reads this layout");

/* Default place of the core's virtual paths, the layout the Android app uses:
 * data files in SEEDLESS_ROOT, saves in SEEDLESS_ROOT/user. */
static int default_path(const char *name, char *path, size_t size)
{
    static const char system_prefix[] = DATA_SYSTEM_DIR "/";
    static const char user_prefix[] = DATA_USER_DIR "/";
    const char *root = getenv("SEEDLESS_ROOT");
    int written;

    if (root == NULL || *root == 0)
        root = ".";
    if (strncmp(name, system_prefix, sizeof system_prefix - 1) == 0)
        written = snprintf(path, size, "%s/%s", root, name + sizeof system_prefix - 1);
    else if (strncmp(name, user_prefix, sizeof user_prefix - 1) == 0)
        written = snprintf(path, size, "%s/user/%s", root, name + sizeof user_prefix - 1);
    else
        written = snprintf(path, size, "%s", name);
    return written >= 0 && (size_t)written < size ? 0 : -1;
}

static int host_path(const char *name, char *path, size_t size)
{
    const nds_platform_t *platform = nds_platform_default();
    if (name == NULL)
        return -1;
    if (name[0] != '/' && platform->files.resolve != NULL
        && platform->files.resolve(platform->user, name, path, size) == 0)
        return 0;
    return default_path(name, path, size);
}

static void create_parents(const char *path)
{
    char parent[HOST_PATH_BYTES];
    size_t length = strlen(path);
    if (length >= sizeof parent)
        return;
    memcpy(parent, path, length + 1);
    for (char *cursor = parent + 1; *cursor; cursor++) {
        if (*cursor != '/')
            continue;
        *cursor = 0;
        mkdir(parent, 0755);
        *cursor = '/';
    }
}

void files_descriptor_free(void **obj)
{
    opened_file_t *file = (opened_file_t *)(void *)obj;
    free(file->path);
    free(file->name);
    free(file);
}

void *files_jni_call_static_method_build_result(const char *arg0, const char *arg1)
{
    char path[HOST_PATH_BYTES];
    if (host_path(arg0, path, sizeof path) != 0)
        return NULL;

    if (arg1 != NULL && strpbrk(arg1, "wa+") != NULL) {
        create_parents(path);
        if (strchr(arg1, 'x') == NULL) {
            int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
            if (fd >= 0)
                close(fd);
        }
    }

    opened_file_t *file = calloc(1, sizeof *file);
    if (file == NULL)
        return NULL;
    file->path = strdup(path);
    file->name = strdup(path);
    file->fd = (uint32_t)-1;
    if (file->path == NULL || file->name == NULL) {
        files_descriptor_free((void **)(void *)file);
        return NULL;
    }
    return file;
}

/* A folder can be on another card than the other one, and a file cannot be
 * renamed from one to the other. `to` is the old file or the whole new one. */
static int move_by_copy(const char *from, const char *to)
{
    char temporary[HOST_PATH_BYTES + 8];
    char block[65536];
    ssize_t got = -1;
    int result = -1;

    snprintf(temporary, sizeof temporary, "%s.new", to);
    int in = open(from, O_RDONLY | O_CLOEXEC);
    if (in < 0)
        return -1;
    int out = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (out >= 0) {
        while ((got = read(in, block, sizeof block)) > 0) {
            for (ssize_t done = 0, wrote; done < got; done += wrote) {
                wrote = write(out, block + done, (size_t)(got - done));
                if (wrote <= 0)
                    goto copied;
            }
        }
copied:
        if (got == 0 && fsync(out) == 0)
            result = 0;
        if (close(out) != 0)
            result = -1;
        if (result == 0)
            result = rename(temporary, to);
        int error = errno;
        if (result == 0)
            unlink(from);
        else
            unlink(temporary);
        errno = error;
    }
    close(in);
    return result;
}

uint32_t files_jni_env_invoke_and_release(const char *arg0, const char *arg1)
{
    char from[HOST_PATH_BYTES];
    char to[HOST_PATH_BYTES];
    if (host_path(arg0, from, sizeof from) != 0 || host_path(arg1, to, sizeof to) != 0)
        return 1;
    create_parents(to);
    if (rename(from, to) == 0 || (errno == EXDEV && move_by_copy(from, to) == 0))
        return 0;
    platform_log(NDS_LOG_ERROR, "Cannot rename %s to %s: %s", from, to, strerror(errno));
    return 1;
}

static void *sync_main(void *argument)
{
    int fd = (int)(intptr_t)argument;
    if (fsync(fd) != 0)
        platform_log(NDS_LOG_ERROR, "The save is not on the card: %s", strerror(errno));
    close(fd);
    return NULL;
}

void linux_file_sync_later(int fd)
{
    pthread_attr_t attributes;
    pthread_t thread;
    int copy = fcntl(fd, F_DUPFD_CLOEXEC, 0);

    if (copy < 0)
        return;
    pthread_attr_init(&attributes);
    pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
    /* A card can take a second for this, which would be seen in the game. */
    if (pthread_create(&thread, &attributes, sync_main, (void *)(intptr_t)copy) != 0)
        sync_main((void *)(intptr_t)copy);
    pthread_attr_destroy(&attributes);
}

uint32_t files_jni_env_invoke_alternate(void *arg)
{
    return linux_file_remove(NULL, arg) != 0;
}

int linux_file_remove(void *user, const char *path)
{
    char host[HOST_PATH_BYTES];
    (void)user;
    if (host_path(path, host, sizeof host) != 0)
        return -1;
    return remove(host);
}
