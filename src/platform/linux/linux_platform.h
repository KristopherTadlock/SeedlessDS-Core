#ifndef SEEDLESS_PLATFORM_LINUX_PLATFORM_H
#define SEEDLESS_PLATFORM_LINUX_PLATFORM_H

#include <stdint.h>

int linux_mutex_init(void *mutex);
int linux_mutex_destroy(void *mutex);
int linux_mutex_lock(void *mutex);
int linux_mutex_unlock(void *mutex);
int linux_cond_init(void *cond);
int linux_cond_destroy(void *cond);
int linux_cond_wait(void *cond, void *mutex);
int linux_cond_signal(void *cond);
int linux_cond_broadcast(void *cond);

int linux_file_remove(void *user, const char *path);
/* Puts what was written to the file on the card, without waiting for it. */
void linux_file_sync_later(int fd);
int linux_shared_memory_create(const char *name, uint32_t size);
void linux_log(void *user, int level, const char *message);

#endif
