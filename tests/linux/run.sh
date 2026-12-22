#!/bin/sh
# Runs the tests of a tests/linux build.
#
#   run.sh BUILD ASSETS OUTPUT
#
# ASSETS is app/src/main/assets of the SeedlessDS app: its replacement BIOS
# files, game database and shaders. OUTPUT gets the captured frames. When gdb is
# installed, a program that crashes or hangs leaves the stacks of its threads.
set -eu

here=$(dirname "$0")
build=$1
assets=$2
output=$3
frames=300

mkdir -p "$output"
if command -v gdb > /dev/null; then
    debug() {
        gdb -batch -return-child-result -ex 'handle SIGUSR1 SIGPIPE nostop noprint' \
            -ex run -ex 'info registers' -ex 'thread apply all bt 30' --args "$@"
    }
else
    debug() {
        "$@"
    }
fi

timeout 300 "$build/platform_test"

run() {
    name=$1
    shift
    root=$output/$name.root
    rm -rf "$root"
    mkdir -p "$root/system"
    cp "$assets/nds_bios_arm7_replacement.bin" "$assets/nds_bios_arm9_replacement.bin" "$root/system/"
    cp "$assets/game_database.xml" "$assets/LC_default.dat" "$root/"
    cp -R "$assets/shaders" "$root/"
    echo "== smoke: $name"
    if ! debug "$build/smoke" --rom "$build/smoke.nds" --root "$root" --capture "$output/$name.bin" \
            --frames $frames "$@" > "$output/$name.log" 2>&1; then
        cat "$output/$name.log"
        echo "smoke: $name failed"
        failed=1
    else
        cat "$output/$name.log"
    fi
    if [ -s "$output/$name.bin" ]; then
        python3 "$here/frames_to_png.py" "$output/$name.bin" "$output/$name.png" 20 100 200 280 || :
    fi
}

failed=0
run single --gl
run threads --threads 4 --gl
run hires --threads 4 --hires --gl

# Threads must not change the picture.
if [ "$(sed -n 's/^frames: //p' "$output/single.log")" != "$(sed -n 's/^frames: //p' "$output/threads.log")" ]; then
    echo "the frames with and without threads differ"
    failed=1
fi
exit $failed
