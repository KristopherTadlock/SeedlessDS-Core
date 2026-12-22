/* The frame pacer against clocks that jump: sleep of the device, a clock that
 * is set, and a process that was stopped for a while. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "core/nds_state.h"
#include "core_internals.h"

#define FRAME_CYCLES (263u * 4260u)
#define FRAME_US 16666
#define WORK_US 2000

/* The core's clocks and sleep, in place of the C library's. */
static uint64_t monotonic = UINT64_C(5000000000), wall = UINT64_C(1000000000000000);
static uint64_t slept, longest;

int clock_gettime(clockid_t clock, struct timespec *time)
{
    uint64_t now = clock == CLOCK_REALTIME ? wall : monotonic;
    time->tv_sec = (time_t)(now / 1000000);
    time->tv_nsec = (long)(now % 1000000) * 1000;
    return 0;
}

int gettimeofday(struct timeval *time, void *zone)
{
    (void)zone;
    time->tv_sec = (time_t)(wall / 1000000);
    time->tv_usec = (suseconds_t)(wall % 1000000);
    return 0;
}

int usleep(useconds_t time)
{
    monotonic += time;
    wall += time;
    slept += time;
    if (time > longest)
        longest = time;
    return 0;
}

static nds_t *machine;
static int failures;

/* How long 60 frames take that need 2 ms each. */
static void check_second(const char *when)
{
    uint64_t began = monotonic;
    longest = 0;
    for (int frame = 0; frame < 60; frame++) {
        monotonic += WORK_US;
        wall += WORK_US;
        machine->sched.frame++;
        machine->sched.cycles += FRAME_CYCLES;
        pacer_run((uint8_t *)machine);
    }
    uint64_t took = monotonic - began;
    if (took < 60 * FRAME_US - 2 * FRAME_US || took > 60 * FRAME_US + 2 * FRAME_US || longest > FRAME_US + 100) {
        failures++;
        fprintf(stderr, "FAILED: %s: 60 frames took %llu us, the longest sleep was %llu us\n", when,
                (unsigned long long)took, (unsigned long long)longest);
    }
}

int main(void)
{
    machine = calloc(1, sizeof *machine);
    if (machine == NULL)
        return 2;
    pacer_init((unsigned char *)machine);
    check_second("from the start");
    check_second("a second later");

    wall += UINT64_C(780) * 1000000; /* the monotonic clock stands still in a sleep */
    check_second("after 13 minutes of sleep");
    wall -= UINT64_C(300) * 1000000;
    check_second("after the clock was set back");

    monotonic += UINT64_C(780) * 1000000;
    check_second("after the process was stopped for 13 minutes");
    monotonic += UINT64_C(20) * 1000000;
    check_second("after the process was stopped for 20 seconds");
    monotonic -= UINT64_C(300) * 1000000;
    check_second("after a clock that went back");

    if (slept == 0) {
        failures++;
        fprintf(stderr, "FAILED: the pacer does not sleep\n");
    }
    if (failures == 0)
        printf("pacer_test: all checks passed\n");
    return failures != 0;
}
