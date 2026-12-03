#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.save_backup on the host (no Windows, no game, fixture folders only): src/save_backup.cpp as it is, with
# ASan+UBSan (native/core/tests/save_backup_test.cpp).
#   native/core/tests/test-save-backup.sh
# Environment: KILN_OUT (output folder, default native/build), CXX (default clang++).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=$here/../src
out=${KILN_OUT:-$here/../../build}/save-backup-test
mkdir -p "$out"
scratch=$(mktemp -d "${TMPDIR:-/tmp}/kiln-save-backup-test.XXXXXX")
trap 'chmod -R u+w "$scratch" 2>/dev/null; rm -rf "$scratch"' EXIT
"${CXX:-clang++}" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I"$src" -I"$here/../abi" -I"$here/../../third_party" "$here/save_backup_test.cpp" "$src/save_backup.cpp" -o "$out/save_backup_test"
KILN_SAVE_BACKUP_SCRATCH=$scratch/run KILN_SAVE_BACKUP_FIXTURE=$here/../../../schema/fixtures/save-backup "$out/save_backup_test"
