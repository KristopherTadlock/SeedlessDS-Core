# Blob-symbol audit

`src/blob_symbols.h` binds symbols through `__asm__` labels so reconstructed
code can call them through `sym_libc_*` names: 133 on Android (132 function
aliases plus the `optarg` variable), 131 on Linux. This audit classifies every
bound symbol by what provides it.

| Provided by | Android | Linux |
|---|---|---|
| System (libc, libm, zlib, libdl, pthread) | 91 | 91 |
| GLES2 | 36 | 36 |
| This tree | 4 | 4 |
| Android only | 2 | 0 |

`.github/workflows/linux.yml` checks the Linux library with `nm`: a reference to
an Android log, property, shared memory, native window, asset, JNI or OpenSL ES
symbol fails the build. It also builds the Android library before and after a
change and fails when their imports differ.

## Android-only (2)

Bound only when `__ANDROID__` is defined. Shared code reaches both through the platform layer:

- `__android_log_print`: shared code calls `platform_log` (`include/seedlessds/platform.h`). Linux writes to standard error, or to the callback the frontend sets.
- `slCreateEngine`: `src/frontend/audio_out.c` and `src/frontend/mic.c` use the device interface in `src/platform/audio.h`. Android implements it with OpenSL ES (`src/platform/android/audio.c`), Linux with the frontend's callbacks (`src/platform/linux/audio.c`).

| Symbol |
|---|
| `__android_log_print` |
| `slCreateEngine` |


## Internal / shim-required (4)

Defined in this tree, not by the OS: `gpu3d_raster_texel_unpack_nibbles` in `src/gpu/gpu3d/raster/texture.c`; `recon_clock_time`, `recon_clock_localtime`, and `recon_pthread_create` in `src/platform/threads.c`. Both builds use the same definitions.

| Symbol |
|---|
| `gpu3d_raster_texel_unpack_nibbles` |
| `recon_clock_localtime` |
| `recon_clock_time` |
| `recon_pthread_create` |


## GL (GLES2 surface) (36)

Provided by libGLESv2 on Android. On Linux they come from libGLESv2 too (Mesa). Creating the context and presenting are the work of the frontend; the tests use a surfaceless EGL context. No desktop-GL-only or GLES3-only names are bound.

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

POSIX/libc names expected from the system C library on Linux (glibc or musl), plus `compress`/`uncompress`/`compressBound` from zlib, `log10` from libm, `dlopen`/`dlsym`/`dlclose` from libdl (in libc on modern glibc), and the `pthread_*` set. Two things need care on glibc:

- `pthread_mutex_t` and `pthread_cond_t` do not fit the fields the reconstructed structures have for bionic's, so the Linux layer puts futex locks of its own there (`src/platform/linux/sync.c`).
- `_setjmp` has to be declared `returns_twice`, which GCC does not infer from an alias (`src/core/nds.c`).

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

