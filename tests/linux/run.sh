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
timeout 300 "$build/ramp_test"
timeout 300 "$build/save_test"
timeout 300 "$build/pacer_test"

make_root() {
    root=$output/$1.root
    rm -rf "$root"
    mkdir -p "$root/system"
    cp "$assets/nds_bios_arm7_replacement.bin" "$assets/nds_bios_arm9_replacement.bin" "$root/system/"
    cp "$assets/game_database.xml" "$assets/LC_default.dat" "$root/"
    cp -R "$assets/shaders" "$root/"
}

run() {
    name=$1
    shift
    make_root "$name"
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

compare() {
    echo "== frames: $1 and $2"
    python3 "$here/compare_frames.py" "$output/$1.bin" "$output/$2.bin" $((frames - 20)) || failed=1
}

failed=0
echo "== damaged game files"
make_root damaged
python3 "$here/damaged_games.py" "$build/load_game" "$build/smoke.nds" "$root" "$output/damaged.games" || failed=1
rm -rf "$output/damaged.games"

run single --gl
run threads --threads 4 --gl
run threaded3d --threads 4 --threaded-3d
run hires --threads 4 --threaded-3d --hires --gl

# Threads that compose the picture must not change it. (Threaded 3D may: its 3D
# layer is one frame older.)
compare single threads
exit $failed
