#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the actual stage_service.cpp base/catalog posting lambdas against its production coalescing worker.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
python3 -I - "$here/../registry/stage_service.cpp" "$out/base_worker_wiring.inc" <<'PY'
import pathlib, sys
lines = pathlib.Path(sys.argv[1]).read_text().splitlines()
kept = [next(line for line in lines if line.strip().startswith(name + ' ='))
        for name in ['e.post_work', 'e.warm_views']]
pathlib.Path(sys.argv[2]).write_text('\n'.join(kept) + '\n')
PY
for sanitizer in address,undefined thread; do
    "${CXX:-clang++}" -std=c++20 -O1 -g -pthread -Wall -Wextra -Werror -fsanitize="$sanitizer" \
        -fno-sanitize-recover=all -I"$out" "$here/registry_base_worker_test.cpp" -o "$out/registry-base-worker"
    TSAN_OPTIONS=halt_on_error=1 ASAN_OPTIONS=halt_on_error=1 "$out/registry-base-worker"
done
