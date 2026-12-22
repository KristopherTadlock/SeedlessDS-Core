#include <stdint.h>
#include <sys/mman.h>
#include <unistd.h>
#include "platform/linux/linux_platform.h"

int linux_shared_memory_create(const char *name, uint32_t size)
{
    int fd = memfd_create(name, MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    if (ftruncate(fd, (off_t)size) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}
