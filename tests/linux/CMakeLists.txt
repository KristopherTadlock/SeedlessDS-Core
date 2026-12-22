# Tests of the Linux build: the platform layer on its own, and a small program
# for the DS that runs in the whole core. See run.sh.
cmake_minimum_required(VERSION 3.18)
project(seedlessds_core_tests C CXX ASM)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/../../cmake/seedlessds-core.cmake")
target_compile_options(recon_fn PRIVATE -Wall)

add_executable(platform_test platform_test.c)
target_include_directories(platform_test PRIVATE "${SEEDLESS_CORE_DIR}/src")

add_executable(ramp_test ramp_test.c)
target_include_directories(ramp_test PRIVATE "${SEEDLESS_CORE_DIR}/src")

add_executable(save_test save_test.c)
target_include_directories(save_test PRIVATE "${SEEDLESS_CORE_DIR}/src")

add_executable(pacer_test pacer_test.c)
target_include_directories(pacer_test PRIVATE "${SEEDLESS_CORE_DIR}/src")

add_executable(load_game load_game.c)

add_executable(smoke smoke.c)
target_link_libraries(smoke PRIVATE EGL)

foreach(test platform_test ramp_test save_test pacer_test load_game smoke)
    target_link_libraries(${test} PRIVATE recon_fn)
    target_compile_definitions(${test} PRIVATE _GNU_SOURCE)
    target_compile_options(${test} PRIVATE -Wall -Wextra)
    set_target_properties(${test} PROPERTIES C_STANDARD 17 LINKER_LANGUAGE CXX)
endforeach()

# The DS program
find_program(ARM_GCC arm-none-eabi-gcc REQUIRED)
find_program(ARM_OBJCOPY arm-none-eabi-objcopy REQUIRED)
find_program(PYTHON3 python3 REQUIRED)
set(ROM_FLAGS -Os -ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns
    -mfloat-abi=soft -mthumb-interwork -marm -Wall -Wextra -nostdlib)
set(ROM_BINARIES)
foreach(processor 9 7)
    set(cpu_9 arm946e-s)
    set(cpu_7 arm7tdmi)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/rom")
    set(name arm${processor})
    add_custom_command(OUTPUT ${name}.bin
        COMMAND "${ARM_GCC}" -mcpu=${cpu_${processor}} ${ROM_FLAGS} -T "${source}/${name}.ld"
            "${source}/${name}_start.S" "${source}/${name}.c" -lgcc -o ${name}.elf
        COMMAND "${ARM_OBJCOPY}" -O binary ${name}.elf ${name}.bin
        DEPENDS rom/${name}.ld rom/${name}_start.S rom/${name}.c rom/mix.h rom/shared.h
        VERBATIM)
    list(APPEND ROM_BINARIES ${name}.bin)
endforeach()
add_custom_command(OUTPUT smoke.nds
    COMMAND "${PYTHON3}" "${CMAKE_CURRENT_SOURCE_DIR}/make_nds.py" ${ROM_BINARIES} smoke.nds
    DEPENDS make_nds.py ${ROM_BINARIES}
    VERBATIM)
add_custom_target(rom ALL DEPENDS smoke.nds)
