/* Starts one game file and ends it again:
 *
 *   load_game FILE ROOT BITS
 *
 * prints "loaded" or "refused". A file that ends the program instead is a bug;
 * damaged_games.py makes such files. BITS are more of the core's config bits. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include "seedlessds/nds.h"
#include "seedlessds/platform.h"

#define CONFIG_FRAMESKIP_OFF (UINT64_C(1) << 5)

static nds_t *core;
static nds_rom_open_t game;
static atomic_int result, done;

static void *load_main(void *argument)
{
    (void)argument;
    atomic_store(&result, nds_load_rom(core, &game));
    atomic_store(&done, 1);
    return NULL;
}

int main(int argc, char **argv)
{
    const nds_platform_t platform = { .name = "test" };
    pthread_t loader;

    if (argc != 4)
        return 2;
    setenv("SEEDLESS_ROOT", argv[2], 1);
    core = nds_create(&platform, 0, 0);
    if (core == NULL)
        return 2;
    game.path = argv[1];
    game.config_bits = CONFIG_FRAMESKIP_OFF | strtoull(argv[3], NULL, 0);
    game.run_limit_us = UINT64_MAX;
    game.state_slot = -1;
    nds_apply_config(core, game.config_bits);
    if (pthread_create(&loader, NULL, load_main, NULL) != 0)
        return 2;
    /* A game that loads gets a second to run. */
    for (int turn = 0; !atomic_load(&done); turn++) {
        usleep(100000);
        if (turn >= 10)
            nds_quit(core);
    }
    pthread_join(loader, NULL);
    puts(atomic_load(&result) == 1 ? "loaded" : "refused");
    return 0;
}
