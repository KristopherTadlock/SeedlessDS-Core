#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>
#include <unistd.h>

/* A short report on stderr for a fatal signal; the signal then takes its
 * normal course, so a core dump or a debugger still sees it. Installed by the
 * frontend with recon_crash_install(), not by loading the library: the process
 * belongs to the frontend. */

#define ALTERNATE_STACK_BYTES 65536u

void recon_crash_install(void);
void recon_crash_rom(const char *name);
void recon_crash_stack_thread(void);
unsigned long nds_module_base(void);
unsigned long nds_output_frame_index(void);

static char crash_rom[256];
static unsigned long crash_base;
static int crash_installed;

static void put(char *line, size_t *used, size_t size, const char *text)
{
    while (*text && *used + 1 < size)
        line[(*used)++] = *text++;
}

static void put_number(char *line, size_t *used, size_t size, uint64_t value, unsigned base)
{
    char digits[24];
    size_t count = 0;
    do {
        digits[count++] = "0123456789abcdef"[value % base];
        value /= base;
    } while (value);
    while (count && *used + 1 < size)
        line[(*used)++] = digits[--count];
}

static void crash_handle(int number, siginfo_t *info, void *context)
{
    char line[1024];
    size_t used = 0;
    const ucontext_t *machine = context;

    put(line, &used, sizeof line, "seedlessds: CRASH signal ");
    put_number(line, &used, sizeof line, (uint64_t)number, 10);
    put(line, &used, sizeof line, " address 0x");
    put_number(line, &used, sizeof line, info ? (uint64_t)(uintptr_t)info->si_addr : 0, 16);
#if defined(__aarch64__)
    put(line, &used, sizeof line, " pc 0x");
    put_number(line, &used, sizeof line, machine->uc_mcontext.pc, 16);
    put(line, &used, sizeof line, " lr 0x");
    put_number(line, &used, sizeof line, machine->uc_mcontext.regs[30], 16);
    put(line, &used, sizeof line, " sp 0x");
    put_number(line, &used, sizeof line, machine->uc_mcontext.sp, 16);
#else
    (void)machine;
#endif
    put(line, &used, sizeof line, " base 0x");
    put_number(line, &used, sizeof line, crash_base, 16);
    put(line, &used, sizeof line, " frame ");
    put_number(line, &used, sizeof line, nds_output_frame_index(), 10);
    put(line, &used, sizeof line, " rom ");
    put(line, &used, sizeof line, crash_rom[0] ? crash_rom : "unknown");
    put(line, &used, sizeof line, "\n");
    ssize_t written = write(STDERR_FILENO, line, used);
    (void)written;
    /* SA_RESETHAND restored the default action. Returning runs a faulting
     * instruction again; a signal sent with kill() or abort() is raised here. */
    if (info == NULL || info->si_code <= 0)
        raise(number);
}

void recon_crash_rom(const char *name)
{
    size_t used = 0;
    if (name != NULL)
        put(crash_rom, &used, sizeof crash_rom, name);
    crash_rom[used] = 0;
}

void recon_crash_stack_thread(void)
{
    stack_t current;
    if (sigaltstack(NULL, &current) == 0 && !(current.ss_flags & SS_DISABLE))
        return;
    void *memory = mmap(NULL, ALTERNATE_STACK_BYTES, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (memory == MAP_FAILED)
        return;
    stack_t alternate;
    memset(&alternate, 0, sizeof alternate);
    alternate.ss_sp = memory;
    alternate.ss_size = ALTERNATE_STACK_BYTES;
    sigaltstack(&alternate, NULL);
}

void recon_crash_install(void)
{
    static const int signals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };
    struct sigaction action;

    if (crash_installed)
        return;
    crash_base = nds_module_base();
    recon_crash_stack_thread();
    memset(&action, 0, sizeof action);
    action.sa_sigaction = crash_handle;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    sigemptyset(&action.sa_mask);
    for (size_t i = 0; i < sizeof signals / sizeof signals[0]; i++)
        sigaction(signals[i], &action, NULL);
    crash_installed = 1;
}
