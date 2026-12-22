# SeedlessDS-Core

SeedlessDS-Core is a Nintendo DS emulation library reconstructed from DraStic r2.6.0.4a. It is built from source and used by the SeedlessDS Android application.

The implementation is C with AArch64 assembly. The Android integration targets `arm64-v8a` and produces `librecon_fn.so`. On AArch64 Linux the same sources build as a static library. The original DraStic APK and prebuilt library are not build inputs.

## Integration

The public C interface is [include/seedlessds/nds.h](include/seedlessds/nds.h). It exposes instance lifecycle, ROM loading, configuration, frame execution, input, screen buffers, save states, cheats and memory access. Platform callbacks are declared in [include/seedlessds/platform.h](include/seedlessds/platform.h).

The SeedlessDS application owns the Android JNI layer and build configuration. Its CMake project includes [src/CMakeLists.txt](src/CMakeLists.txt), which lists the core modules, and [third_party/CMakeLists.txt](third_party/CMakeLists.txt). This repository is not a standalone Android app or a released Linux frontend.

## Linux

A frontend includes [cmake/seedlessds-core.cmake](cmake/seedlessds-core.cmake) and links `recon_fn`, a static library for AArch64 Linux with glibc and GLES2. GCC 14 and Clang build it. The file describes its options; `SEEDLESS_THIRD_PARTY_DIR` names a directory with the pinned archives for a build without network.

The frontend owns the window, the OpenGL ES context, the audio device and the controls. It passes its callbacks (log, audio output, microphone) to `nds_create` as a `nds_platform_t`. Rules to follow:

- `SEEDLESS_ROOT` in the environment is the data directory. It holds `system/` with the BIOS files, the game database, and `user/` for saves and settings.
- Call `nds_create` before each game, then `nds_apply_config`, and `nds_load_rom` on a thread of its own. `nds_quit` ends that call. Call `nds_destroy` at the end.

[tests/linux](tests/linux) tests the platform layer and runs a small DS program, built from source there, in the whole core. It needs `arm-none-eabi-gcc`, EGL and the assets of the SeedlessDS app:

```sh
cmake -S tests/linux -B build -G Ninja -DCMAKE_C_COMPILER=gcc-14 -DCMAKE_CXX_COMPILER=g++-14
cmake --build build
sh tests/linux/run.sh build path/to/SeedlessDS/app/src/main/assets out
```

## Dependencies

Initialize the Lua submodule with `git submodule update --init --recursive`. Lua 5.3.0, libarchive 3.8.9, unarr 1.1.1, LZMA SDK 9.20 and Android's zlib provide the scripting and archive dependencies. Libarchive, unarr and LZMA SDK are fetched from pinned sources with SHA-256 verification. See [third_party/LICENSES.md](third_party/LICENSES.md) for attribution, licenses and build locations.

The Android build also links the system logging, OpenSL ES and OpenGL ES libraries. See the SeedlessDS app's build instructions for the SDK, NDK, CMake and JDK versions.

## Attribution

DraStic is the work of its original authors, including Exophase. This library is a reconstruction of that emulator, not an official DraStic release. Games, original BIOS/firmware images and the original DraStic binary are not included.

## License

Original or authorized project code is licensed under GPL-3.0-or-later; see [LICENSE](LICENSE) and [LICENSING.md](LICENSING.md). Dependencies retain their individual terms and attribution.
