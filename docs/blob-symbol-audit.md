# Blob-symbol audit

Inventory only — no code change. `src/blob_symbols.h` binds 133 symbols
(132 function aliases plus the `optarg` variable) through `__asm__` labels so
reconstructed code can call them through `sym_libc_*` names. This audit
classifies every bound symbol by what provides it on Android today and what a
future Linux platform layer would need. It is the checklist for closing the
platform seam; nothing here changes the Android build.

Classification summary: 91 system-provided, 36 GL,
4 internal/shim, 2 Android-only.

## Android-only (2)

No Linux equivalent under the same name. `__android_log_print` is liblog; the Linux replacement is the platform log callback declared in `include/seedlessds/platform.h` (currently NULL/uncalled). `slCreateEngine` is OpenSL ES; Linux audio goes through the platform audio interface (SDL/ALSA), not this symbol. `__android_log_print` is called from shared code today (`src/gpu/gpu3d/gpu3d.c`, `src/frontend/archive/archive.c`) and platform code (`src/platform/crash_report.c`); `slCreateEngine` only from `src/frontend/audio_out.c`. Removing them is a seam change, not just a link change. (Category naming: design doc said "SDL-provided"; the 36 GL symbols are GLES2 entry points, named as such here.)

| Symbol |
|---|
| `__android_log_print` |
| `slCreateEngine` |


## Internal / shim-required (4)

Defined in this tree, not by the OS: `gpu3d_raster_texel_unpack_nibbles` in `src/gpu/gpu3d/raster/texture.c`; `recon_clock_time`, `recon_clock_localtime`, and `recon_pthread_create` in `src/platform/threads.c`. A Linux build needs the same definitions (the clock/thread shims are platform code and move with the platform layer; the raster helper is shared).

| Symbol |
|---|
| `gpu3d_raster_texel_unpack_nibbles` |
| `recon_clock_localtime` |
| `recon_clock_time` |
| `recon_pthread_create` |


## GL (GLES2 surface) (36)

Provided by libGLESv2 on Android. The same entry-point names exist in Linux GLES2 (via EGL/SDL), so the binding surface carries over; what does not automatically carry over is context creation, surfaceless/pbuffer behaviour, and extension availability, which belong to the platform video seam. No desktop-GL-only or GLES3-only names are bound.

| Symbol |
|---|
| `glActiveTexture` |
| `glAttachShader` |
| `glBindFramebuffer` |
| `glBindTexture` |
| `glCheckFramebufferStatus` |
| `glClear` |
| `glCompileShader` |
| `glCreateProgram` |
| `glCreateShader` |
| `glDeleteFramebuffers` |
| `glDeleteProgram` |
| `glDeleteShader` |
| `glDeleteTextures` |
| `glDetachShader` |
| `glDrawArrays` |
| `glEnableVertexAttribArray` |
| `glFinish` |
| `glFramebufferTexture2D` |
| `glGenFramebuffers` |
| `glGenTextures` |
| `glGetAttribLocation` |
| `glGetShaderInfoLog` |
| `glGetShaderiv` |
| `glGetUniformLocation` |
| `glLinkProgram` |
| `glShaderSource` |
| `glTexImage2D` |
| `glTexParameteri` |
| `glTexSubImage2D` |
| `glUniform1f` |
| `glUniform1i` |
| `glUniform2f` |
| `glUniform4f` |
| `glUseProgram` |
| `glVertexAttribPointer` |
| `glViewport` |


## System-provided (libc / libm / libz / libdl / pthread) (91)

POSIX/libc names expected from the system C library on Linux (glibc or musl), plus `compress`/`uncompress`/`compressBound` from zlib, `log10` from libm, `dlopen`/`dlsym`/`dlclose` from libdl (in libc on modern glibc), and the `pthread_*` set. Caveats a Linux build must verify rather than assume: `stat`/`fstat` structure ABI, `_setjmp`/`longjmp` semantics, `gettid`/`getpagesize`/`memalign` availability, wide-char/locale behaviour of `mbrlen`/`mbrtowc`/`wcrtomb`/`wcslen`, and `optarg` as a writable variable alias.

| Symbol |
|---|
| `_setjmp` |
| `bsearch` |
| `close` |
| `compress` |
| `compressBound` |
| `dlclose` |
| `dlopen` |
| `dlsym` |
| `exit` |
| `fclose` |
| `fdopen` |
| `fflush` |
| `fgetc` |
| `fgets` |
| `fileno` |
| `fopen` |
| `fprintf` |
| `fputc` |
| `fputs` |
| `fread` |
| `free` |
| `fseek` |
| `fstat` |
| `ftell` |
| `ftruncate` |
| `fwrite` |
| `getcwd` |
| `getopt_long` |
| `getpagesize` |
| `gettid` |
| `gettimeofday` |
| `ioctl` |
| `isalnum` |
| `isspace` |
| `log10` |
| `longjmp` |
| `lseek` |
| `malloc` |
| `mbrlen` |
| `mbrtowc` |
| `memalign` |
| `memcmp` |
| `memcpy` |
| `memmem` |
| `memmove` |
| `memset` |
| `mktime` |
| `mmap` |
| `mprotect` |
| `munmap` |
| `open` |
| `optarg` |
| `perror` |
| `posix_memalign` |
| `pthread_cond_broadcast` |
| `pthread_cond_destroy` |
| `pthread_cond_init` |
| `pthread_cond_signal` |
| `pthread_cond_wait` |
| `pthread_join` |
| `pthread_mutex_destroy` |
| `pthread_mutex_init` |
| `pthread_mutex_lock` |
| `pthread_mutex_unlock` |
| `qsort` |
| `read` |
| `realloc` |
| `remove` |
| `setpriority` |
| `sscanf` |
| `stat` |
| `strcasecmp` |
| `strchr` |
| `strcmp` |
| `strcpy` |
| `strdup` |
| `strlen` |
| `strncasecmp` |
| `strncmp` |
| `strncpy` |
| `strrchr` |
| `strstr` |
| `strtol` |
| `strtoul` |
| `strtoull` |
| `uncompress` |
| `usleep` |
| `vsnprintf` |
| `wcrtomb` |
| `wcslen` |
| `write` |

