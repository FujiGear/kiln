#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The visual gate in one command (README.md "Plates"): renders one scene per plate of the approved design and scores it
# against the plates (preview.sh --plates, compare.py).
#
#   tools/ui-preview/gate.sh [preview args]
#       this tree as it is (your branch with the gate merged in), e.g. --plate 13, --no-game, --report-only
#   tools/ui-preview/gate.sh --branch dev32/ui-b1 [--branch dev32/ui-b2 ...] [preview args]
#       any branch, or a merge of several, without touching them: a temporary detached worktree of the first branch, the
#       others and this gate (the commit this script is in, when the first branch does not have it yet) merged into it
#       (no commit lands on any branch), the gate run there, the worktree removed. A merge conflict stops it (exit 3).
# Output: $KILN_OUT/preview/plates/ (report.md, <id>.png, <id>.diff.png, <id>.side.png); with --branch:
#   $KILN_OUT/gate/<branches>/preview/plates/. Exit 0 pass, 1 an implemented region over its limit or a scene failed.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
branches=() rest=()
while (($#)); do
  case $1 in
    --branch) branches+=("$2"); shift 2 ;;
    *) rest+=("$1"); shift ;;
  esac
done
if ((${#branches[@]} == 0)); then
  exec bash "$here/preview.sh" --plates "${rest[@]}"
fi

: "${KILN_OUT:=$repo/.out}"
name=$(printf '%s+' "${branches[@]}" | tr '/' '-' | sed 's/+$//')
tree=$KILN_OUT/gate/tree-$name
gate=$(git -C "$repo" rev-parse HEAD)
git -C "$repo" worktree remove --force "$tree" 2>/dev/null || rm -rf "$tree"
git -C "$repo" worktree add --quiet --detach "$tree" "${branches[0]}"
cleanup() { git -C "$repo" worktree remove --force "$tree" >/dev/null 2>&1 || true; }
trap cleanup EXIT
merge() {
  if git -C "$tree" merge-base --is-ancestor "$1" HEAD; then return 0; fi
  if ! git -C "$tree" merge --quiet --no-edit -m "gate: merge $1" "$1"; then
    echo "gate: $1 does not merge cleanly into ${branches[0]}; merge it on a branch first" >&2
    git -C "$tree" merge --abort || true
    exit 3
  fi
}
for b in "${branches[@]:1}"; do merge "$b"; done
merge "$gate"
echo "gate: $(git -C "$tree" log --oneline -1) ($(IFS=' + '; echo "${branches[*]}") + the gate $(git -C "$repo" rev-parse --short HEAD))"
KILN_OUT=$KILN_OUT/gate/$name bash "$tree/tools/ui-preview/preview.sh" --plates "${rest[@]}"
