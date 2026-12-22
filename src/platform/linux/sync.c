#include <errno.h>
#include <limits.h>
#include <linux/futex.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "platform/linux/linux_platform.h"

/* The core keeps mutexes in 40-byte and condition variables in 48-byte fields,
 * bionic's sizes, and some of those fields are only 4-byte aligned. glibc's
 * mutex is 48 bytes long on AArch64 and its condition variable needs 8-byte
 * alignment, so the pthread types cannot live there. The core also sets the
 * same fields up again for every game while worker threads of the last one may
 * still wait on them, which glibc's condition variables do not survive. These
 * use a futex on the first words of the field instead. */

typedef struct {
    uint32_t state;
} linux_mutex_t;

typedef struct {
    uint32_t sequence;
    uint32_t waiters;
} linux_cond_t;

_Static_assert(sizeof(linux_mutex_t) <= 40 && sizeof(linux_cond_t) <= 48, "field sizes in raster.h");

enum { MUTEX_FREE, MUTEX_LOCKED, MUTEX_CONTENDED };

static void futex_wait(uint32_t *word, uint32_t expected)
{
    int saved = errno;
    syscall(SYS_futex, word, FUTEX_WAIT_PRIVATE, expected, NULL, NULL, 0);
    errno = saved;
}

static void futex_wake(uint32_t *word, int count)
{
    int saved = errno;
    syscall(SYS_futex, word, FUTEX_WAKE_PRIVATE, count, NULL, NULL, 0);
    errno = saved;
}

int linux_mutex_init(void *mutex)
{
    linux_mutex_t *m = mutex;
    __atomic_store_n(&m->state, MUTEX_FREE, __ATOMIC_RELEASE);
    return 0;
}

int linux_mutex_destroy(void *mutex)
{
    (void)mutex;
    return 0;
}

int linux_mutex_lock(void *mutex)
{
    linux_mutex_t *m = mutex;
    uint32_t expected = MUTEX_FREE;
    if (__atomic_compare_exchange_n(&m->state, &expected, MUTEX_LOCKED, 0,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return 0;
    while (__atomic_exchange_n(&m->state, MUTEX_CONTENDED, __ATOMIC_ACQUIRE) != MUTEX_FREE)
        futex_wait(&m->state, MUTEX_CONTENDED);
    return 0;
}

int linux_mutex_unlock(void *mutex)
{
    linux_mutex_t *m = mutex;
    if (__atomic_exchange_n(&m->state, MUTEX_FREE, __ATOMIC_RELEASE) == MUTEX_CONTENDED)
        futex_wake(&m->state, 1);
    return 0;
}

int linux_cond_init(void *cond)
{
    linux_cond_t *c = cond;
    __atomic_store_n(&c->waiters, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&c->sequence, 0, __ATOMIC_RELEASE);
    return 0;
}

int linux_cond_destroy(void *cond)
{
    (void)cond;
    return 0;
}

int linux_cond_wait(void *cond, void *mutex)
{
    linux_cond_t *c = cond;
    uint32_t sequence = __atomic_load_n(&c->sequence, __ATOMIC_RELAXED);
    __atomic_add_fetch(&c->waiters, 1, __ATOMIC_SEQ_CST);
    linux_mutex_unlock(mutex);
    futex_wait(&c->sequence, sequence);
    __atomic_sub_fetch(&c->waiters, 1, __ATOMIC_SEQ_CST);
    return linux_mutex_lock(mutex);
}

static int cond_wake(linux_cond_t *c, int count)
{
    __atomic_add_fetch(&c->sequence, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&c->waiters, __ATOMIC_SEQ_CST) != 0)
        futex_wake(&c->sequence, count);
    return 0;
}

int linux_cond_signal(void *cond)
{
    return cond_wake(cond, 1);
}

int linux_cond_broadcast(void *cond)
{
    return cond_wake(cond, INT_MAX);
}
