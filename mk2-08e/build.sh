#!/usr/bin/env bash
set -euo pipefail

project=$(cd -- "$(dirname -- "$0")" && pwd)
export MK2_SAMPLE_ROOT=$(realpath "$project/..")
export MK2_EXPERIMENT_ROOT="$project"
mode=${1:-performance}
case "$mode" in
    performance) export MK2_DIAGNOSTIC=0;;
    diagnostic) export MK2_DIAGNOSTIC=1;;
    *) echo "Usage: $0 [performance|diagnostic]" >&2; exit 2;;
esac
mkdir -p "$project/out"
stage=$(mktemp -d "$project/out/$mode.XXXXXXXX")
cp "$MK2_SAMPLE_ROOT"/mk2-08d-4/{Makefile,bridge.h,build-ggml.sh,build.sh,kernel.cpp,kernel.h,main.cpp,runtime.cpp,workers.cpp,workers.h,ggml-4core.patch} "$stage/"
patch --batch --fuzz=0 -d "$stage" -p1 < "$project/experiment.patch"
"$stage/build.sh"
