#!/usr/bin/env bash
set -euo pipefail

project=$(cd -- "$(dirname -- "$0")" && pwd)
stdlib=$(realpath "${CIRCLE_STDLIB_ROOT:-$HOME/circle-stdlib}")
source_circle="$stdlib/libs/circle"

# Each invocation builds from clean sources and keeps its own artifacts and log.
mkdir -p "$project/out"
out=$(mktemp -d "$project/out/build.XXXXXXXX")
printf 'Build output: %s\n' "$out"
exec > >(tee "$out/build.log") 2>&1

circle="$out/circle"
mkdir -p "$circle" "$out/kernel" "$out/glue"
tar -C "$source_circle" --exclude='*.o' --exclude='*.a' --exclude='*.d' \
    --exclude='*.img' --exclude='*.elf' --exclude='*.lst' --exclude='*.map' \
    -cf - Rules.mk circle.ld include addon lib | tar -C "$circle" -xf -
patch --batch --fuzz=0 -d "$circle" -p1 < "$project/../mk2-08b/quiet-secondary.patch"
cat > "$circle/Config.mk" <<'CONFIG'
include $(MK2_STDLIB_ROOT)/Config.mk

RASPPI = 5
AARCH = 64
PREFIX = aarch64-none-elf-
PREFIX64 = aarch64-none-elf-
STDLIB_SUPPORT = 4
KASAN_ENABLED = 0
DEFINE += -DARM_ALLOW_MULTI_CORE -DKERNEL_MAX_SIZE=0x1000000
CONFIG

cp "$project/Makefile" "$project/kernel.cpp" "$project/kernel.h" "$project/main.cpp" "$project/workers.cpp" "$project/workers.h" "$project/runtime.cpp" "$project/bridge.h" "$out/kernel/"
"$project/build-ggml.sh" "$stdlib" "$circle" "$out" &
ggml_pid=$!
trap 'wait "$ggml_pid" || true' EXIT
common=("CIRCLEHOME=$circle" "MK2_STDLIB_ROOT=$stdlib")
make -C "$circle/lib" -j "${JOBS:-4}" "${common[@]}" libcircle.a
for library in lib/sched lib/input lib/usb lib/fs lib/net addon/fatfs addon/SDCard addon/qemu; do
    make -C "$circle/$library" -j "${JOBS:-4}" "${common[@]}"
done
make -C "$out/glue" -f "$project/../mk2-08b/glue.mk" -j "${JOBS:-4}" "${common[@]}" libcirclenewlib.a
wait "$ggml_pid"
trap - EXIT
make -C "$out/kernel" "${common[@]}" "MK2_GLUE=$out/glue/libcirclenewlib.a" "GGML_OUT=$out/ggml" all

elf="$out/kernel/kernel_2712.elf"
image="$out/kernel/kernel_2712.img"
aarch64-none-elf-readelf -h "$elf" > "$out/elf-header.txt"
aarch64-none-elf-nm -C "$elf" > "$out/symbols.txt"
aarch64-none-elf-nm -u "$elf" > "$out/undefined.txt"
test ! -s "$out/undefined.txt"
map="$out/kernel/kernel_2712.map"
if rg -F "$stdlib/install/aarch64-none-circle/lib/libcirclenewlib.a(" "$map"; then
    echo "Unexpected installed Circle glue in link map" >&2
    exit 1
fi
rg -F -m 1 "$out/glue/libcirclenewlib.a(filetable.o)" "$map"
aarch64-none-elf-nm -S -C "$elf" |
    awk '$NF == "_CircleStdlib::FileTable::fileTabLock" {
        print; found = ($2 == "0000000000000008")
    }
    END { exit !found }'
for symbol in '_start_secondary' 'main_secondary' 'CMultiCoreSupport::Initialize()' 'CMultiCoreSupport::EntrySecondary()'; do
    rg -F " $symbol" "$out/symbols.txt"
done
for symbol in whisper_full whisper_print_timings ggml_graph_compute mk2_worker_compute mk2_barrier_check __wrap___errno; do
    rg -F " $symbol" "$out/symbols.txt"
done
aarch64-none-elf-readelf -l "$elf" > "$out/program-headers.txt"
if rg -q 'INTERP' "$out/program-headers.txt"; then
    echo "Unexpected dynamic program interpreter" >&2
    exit 1
fi
wc -c "$image"
sha256sum "$image"
