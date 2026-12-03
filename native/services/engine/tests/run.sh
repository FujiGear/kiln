#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.engine host suite: generator check, C layout, the gate path lint, identity, owner/ECS resolution, the Scene gate,
# the content worker's lifetime guard and the engine call inside the gate over a fake engine, and the real
# DLL entry over a fake core; ASan/UBSan and ThreadSanitizer builds (any-thread members). Run with KILN_OUT set.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${KILN_OUT:?set KILN_OUT}/engine-host-test
mkdir -p "$out"
python3 -I "$root/tools/engine/generate.py" --check
python3 -I "$root/tools/engine/test_generate.py"
# validate.py's ecsReadLayout checks (synthetic code; the real exe copies too when KILN_ENGINE_BINARIES names them)
python3 -I "$root/tools/engine/test_validate.py"
# tools/engine/port.py (a new build's profile from the last one; reproduces Kiln's ports with KILN_ENGINE_REBASE too)
python3 -I "$root/tools/engine/test_port.py"
python3 -I "$here/lint_gate.py"
python3 -I "$here/stamp_fixtures.py" --self-test
bash "$here/native_test.sh"
bash "$here/runtime_profiles_test.sh"
