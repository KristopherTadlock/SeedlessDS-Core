#include <stdio.h>
#include "seedlessds/platform.h"
#include "platform/linux/linux_platform.h"

void linux_log(void *user, int level, const char *message)
{
    static const char *const names[4] = { "debug", "info", "warning", "error" };
    (void)user;
    if (level < NDS_LOG_DEBUG) level = NDS_LOG_DEBUG;
    if (level > NDS_LOG_ERROR) level = NDS_LOG_ERROR;
    fprintf(stderr, "seedlessds: %s: %s\n", names[level], message);
}
