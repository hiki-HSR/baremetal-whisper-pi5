#!/usr/bin/env bash
set -euo pipefail

mode=${1:-live}
case "$mode" in
    live|debug) ;;
    *) echo "Usage: $0 [live|debug]" >&2; exit 2 ;;
esac

project=$(cd -- "$(dirname -- "$0")" && pwd)
export MK2_SAMPLE_ROOT=$(realpath "$project/..")
export MK2_EXPERIMENT_ROOT="$MK2_SAMPLE_ROOT/mk2-08e"
export MK2_DIAGNOSTIC=0
mkdir -p "$project/out"
stage=$(mktemp -d "$project/out/$mode.XXXXXXXX")
cp "$MK2_SAMPLE_ROOT"/mk2-08d-4/{Makefile,bridge.h,build-ggml.sh,build.sh,kernel.cpp,kernel.h,main.cpp,runtime.cpp,workers.cpp,workers.h,ggml-4core.patch} "$stage/"
patch --batch --fuzz=0 -d "$stage" -p1 < "$MK2_EXPERIMENT_ROOT/experiment.patch"
python3 "$MK2_SAMPLE_ROOT/mk2-08e-2/prepare.py" "$stage" "$MK2_SAMPLE_ROOT/mk2-08e-2"
python3 "$project/prepare.py" "$stage" "$project"
if [[ "$mode" == debug ]]; then
    python3 "$project/prepare_debug.py" "$stage" "$project"
fi
"$stage/build.sh"
