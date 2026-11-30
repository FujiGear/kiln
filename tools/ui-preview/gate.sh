#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The visual gate in one command (README.md "Plates"): renders one scene per plate of the approved design and scores it
# against the plates (preview.sh --plates, compare.py).
#
#   tools/ui-preview/gate.sh [preview args]
#       this tree as it is (your branch with the gate merged in), e.g. --plate 13, --no-game, --report-only, --require C2
#   tools/ui-preview/gate.sh --branch dev32/ui-b1 [--branch dev32/ui-b2 ...] [preview args]
#       any branch, or a merge of several, without touching them: a temporary detached worktree of the first branch, the
#       others and this gate (the commit this script's tree has checked out, i.e. your HEAD with its branch, when the
#       first branch does not have it yet) merged into it (no commit lands on any branch; your worktree, index and
#       branches are not touched), the gate run there, the worktree removed on every exit (pass, fail, merge conflict,
#       Ctrl-C). A merge conflict stops it (exit 3). Each run has its own worktree, so two runs at once are safe; runs
#       with the same branches share the output folder and wait for each other.
# Output: $KILN_OUT/preview/plates/ (report.md, <id>.png, <id>.diff.png, <id>.side.png); with --branch:
#   $KILN_OUT/gate/<branches>/preview/plates/. Exit 0 pass, 1 an implemented region over its limits, a scene failed or
#   did not render, 2 bad arguments, 3 a merge conflict.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
branches=() rest=()
while (($#)); do
  case $1 in
    --branch) (($# >= 2)) || { echo "gate: --branch needs a branch" >&2; exit 2; }; branches+=("$2"); shift 2 ;;
    *) rest+=("$1"); shift ;;
  esac
done
if ((${#branches[@]} == 0)); then
  exec bash "$here/preview.sh" --plates "${rest[@]}"
fi

: "${KILN_OUT:=$repo/.out}"
KILN_OUT=$(realpath -m -- "$KILN_OUT")  # git -C and the preview run in other folders: one absolute path for all
for b in "${branches[@]}"; do
  git -C "$repo" rev-parse --verify --quiet "$b^{commit}" >/dev/null || { echo "gate: $b is not a branch or commit here" >&2; exit 2; }
done
name=$(printf '%s+' "${branches[@]}" | tr '/' '-' | sed 's/+$//')
gate=$(git -C "$repo" rev-parse HEAD)
mkdir -p "$KILN_OUT/gate"
tree=$(mktemp -d "$KILN_OUT/gate/tree-$name.XXXXXX")  # this run's own, empty: nothing of another run is ever removed
cleanup() {
  git -C "$repo" worktree remove --force "$tree" >/dev/null 2>&1 || true
  rm -rf -- "$tree"  # the mktemp folder (if git did not take it as a worktree yet)
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
trap 'exit 129' HUP
git -C "$repo" worktree add --quiet --detach "$tree" "${branches[0]}"
# the merges are local to the temporary worktree: no hooks, no signing, a fixed identity (the commits land on no branch)
tgit() {
  git -C "$tree" -c core.hooksPath=/dev/null -c commit.gpgsign=false -c user.name=ui-preview-gate -c user.email=gate@localhost "$@"
}
merge() {
  if tgit merge-base --is-ancestor "$1" HEAD; then return 0; fi
  if ! tgit merge --quiet --no-edit -m "gate: merge $1" "$1"; then
    echo "gate: $1 does not merge cleanly into ${branches[0]}; merge it on a branch first" >&2
    tgit merge --abort || true
    exit 3
  fi
}
for b in "${branches[@]:1}"; do merge "$b"; done
merge "$gate"
echo "gate: $(tgit log --oneline -1) ($(IFS=' + '; echo "${branches[*]}") + the gate $(git -C "$repo" rev-parse --short HEAD))"
KILN_OUT=$KILN_OUT/gate/$name bash "$tree/tools/ui-preview/preview.sh" --plates "${rest[@]}"
