#!/usr/bin/env bash
set -euo pipefail
stdlib=$1
circle=$2
out=$3/ggml
project=$(cd -- "$(dirname -- "$0")" && pwd)
checkout=${WHISPER_ROOT:-$HOME/whisper.cpp}
revision=664c62f7a6668b511c280a58d35ccf3d71ebb637
test "$(git -C "$checkout" rev-parse HEAD)" = "$revision"
git -C "$checkout" diff --quiet HEAD -- ggml
echo "ggml source revision: $revision"
mkdir -p "$out"
git -C "$checkout" archive "$revision" ggml | tar -xf - -C "$out" --strip-components=1
patch --batch --fuzz=0 -d "$out/src" -p1 < "$project/ggml-circle.patch"
touch "$out/src/ggml-version.h"
base="$stdlib/install/aarch64-none-circle"
gcc_inc=$(aarch64-none-elf-gcc -print-file-name=include)
common=(
    -O3 -g -ffunction-sections -fdata-sections -nostdinc
    -mcpu=cortex-a76 -mlittle-endian -U__linux__ -U__unix__
    -DAARCH=64 -DRASPPI=5 -DSTDLIB_SUPPORT=4 -D__circle__=510101
    -DARM_ALLOW_MULTI_CORE -D_GNU_SOURCE -D_POSIX_C_SOURCE=200809L -D_POSIX_THREADS=200809L
    -D_POSIX_TIMERS=1 -D_POSIX_MONOTONIC_CLOCK=200112L
    -DNDEBUG '-DGGML_VERSION="v1.9.5-332-g664c62f7"' "-DGGML_COMMIT=\"$revision\""
    -isystem "$base-libc++/include" -isystem "$base-libc++/include/c++/v1"
    -isystem "$base-libc++-threading/include" -isystem "$gcc_inc" -isystem "$base/include"
    -I "$circle/include" -I "$project" -I "$out/include" -I "$out/src" -I "$out/src/ggml-cpu"
)
objects=()
compile() {
    local input=$1
    local object="$out/${input//\//-}.o"
    local file="$out/src/$input"
    echo "ggml compile $input"
    case "$input" in
        *.c) aarch64-none-elf-gcc "${common[@]}" -std=c11 -include stdint.h -include "$gcc_inc/stdatomic.h" -c "$file" -o "$object";;
        *) aarch64-none-elf-g++ "${common[@]}" -std=c++17 -c "$file" -o "$object";;
    esac
    objects+=("$object")
}
for input in ggml.c ggml.cpp ggml-alloc.c ggml-quants.c ggml-threading.cpp ggml-backend.cpp \
    ggml-cpu/{ggml-cpu.c,ggml-cpu.cpp,binary-ops.cpp,unary-ops.cpp,ops.cpp,vec.cpp,traits.cpp,quants.c,repack.cpp,hbm.cpp,arch/arm/quants.c,arch/arm/repack.cpp,amx/amx.cpp,amx/mmq.cpp,tiled/tiled.cpp,tiled/tiled-kernel.cpp}; do
    compile "$input"
done
aarch64-none-elf-gcc "${common[@]}" -std=c11 -c "$project/../ggml-build/circle-memory.c" -o "$out/circle-memory.o"
aarch64-none-elf-ar cr "$out/libggml-test.a" "${objects[@]}" "$out/circle-memory.o"
