#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.content (the Gate, DESIGN 3.5, risk R2): the store with its stack band against the store before the Gate ("fold_legacy":
# c97f27ca, the reviewed J3c with its stand-in band, whose store has no change of the Gate's; review of G2: before, 0e2e1cf4, which
# had no stand-in band to compare): 10,000 generated generation-0 layer sets through both must give the same trace, byte for byte
# (memory, folds, conflicts, skipped writes). Needs git (the old files come from the repository's history). Host, ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests/store-fold-legacy
mkdir -p "$out/legacy"
echo "== store-fold-legacy-test (host)"
legacy=${STORE_FOLD_LEGACY:-c97f27ca}
git -C "$here" show "$legacy:native/services/content/store.cpp" > "$out/legacy/store.cpp"
git -C "$here" show "$legacy:native/services/content/content.h" > "$out/legacy/content.h"
for v in legacy new; do
  if [[ $v == legacy ]]; then hdr=$out/legacy/content.h src=$out/legacy/store.cpp; else hdr=$here/../content.h src=$here/../store.cpp; fi
  g++ -std=c++20 -O1 -g -w -D__fastcall= -ffunction-sections -fdata-sections -fsanitize=address,undefined -fno-sanitize-recover=all \
      -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" -DSTORE_HEADER="\"$hdr\"" -DSTORE_SRC="\"$src\"" \
      "$here/store_fold_legacy_test.cpp" -Wl,--gc-sections -o "$out/fold-$v"
  "$out/fold-$v" "${STORE_FOLD_SETS:-10000}" > "$out/trace-$v.txt"
done
sets=$(grep -c '^reset' "$out/trace-new.txt" || true)
flushes=$(grep -c '^flush' "$out/trace-new.txt" || true)
skipped=$(grep -c '<' "$out/trace-new.txt" || true)
if ! cmp -s "$out/trace-legacy.txt" "$out/trace-new.txt"; then
  diff "$out/trace-legacy.txt" "$out/trace-new.txt" | head -20 || true  # head ends diff early (SIGPIPE): the verdict is the line below
  echo "store-fold-legacy-test: FAIL: the new store folds a generation-0 set differently from $legacy's"; exit 1
fi
standins=$(grep -c '^standin' "$out/trace-new.txt" || true)
echo "store-fold-legacy-test: $sets sets ($flushes flushes, $standins stand-in layers, $skipped observations with skipped writes), the same trace as $legacy's: 1 checks passed"
