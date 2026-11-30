#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The visual gate's self-test (README.md "Plates"), no build and no game: compare.py's verdicts on synthetic image pairs
# (selftest.py), then gate.sh --branch in a throwaway repository (a path with spaces) with a stand-in preview.sh: the
# merge, the exit codes (pass, fail, conflict 3, unknown branch 2, Ctrl-C), its temporary worktree removed on every exit,
# two runs at once, a relative KILN_OUT, and the caller's branches, index and other worktrees left as they were.
#   tools/ui-preview/selftest.sh      exit 0 when every check passes
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd)
fails=0 n=0
check() {  # check NAME CONDITION...
  local name=$1; shift
  n=$((n + 1))
  if "$@"; then echo "ok   $name"; else echo "FAIL $name"; fails=$((fails + 1)); fi
}

python3 -I "$here/selftest.py" || fails=$((fails + 1))

tmp=$(mktemp -d "${TMPDIR:-/tmp}/ui-preview gate selftest.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
repo="$tmp/re po"
g() { git -C "$repo" -c user.name=t -c user.email=t@localhost -c commit.gpgsign=false -c core.hooksPath=/dev/null "$@"; }
git init -q -b main "$repo"
mkdir -p "$repo/tools/ui-preview"
cp "$here/gate.sh" "$repo/tools/ui-preview/gate.sh"
cat >"$repo/tools/ui-preview/preview.sh" <<'EOF'
#!/usr/bin/env bash
# stand-in for preview.sh: records the tree it ran in, then sleeps or fails on request
top=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$KILN_OUT"
{ echo "tree=$top"; ls "$top" "$top/tools/ui-preview"; echo "args=$*"; } >"$KILN_OUT/ran.$$"
[[ -n ${STUB_SLEEP:-} ]] && sleep "$STUB_SLEEP"
exit "${STUB_EXIT:-0}"
EOF
echo base >"$repo/shared.txt"
g add -A && g commit -qm base
g checkout -qb a && echo a >"$repo/a.txt" && g add -A && g commit -qm a
g checkout -q main && g checkout -qb b && echo b >"$repo/b.txt" && g add -A && g commit -qm b
g checkout -q main && g checkout -qb c && echo c >"$repo/a.txt" && g add -A && g commit -qm c
g checkout -q main
echo gate >"$repo/tools/ui-preview/gate-only.txt" && g add -A && g commit -qm "the gate"
other="$tmp/other wt"
g worktree add -q "$other" a  # someone else's worktree of branch a
echo dirty >"$repo/uncommitted.txt"  # the caller's own work in progress
before=$(g for-each-ref --format='%(refname) %(objectname)'; g rev-parse HEAD; g status --porcelain; g worktree list --porcelain)
out="$tmp/k out"
gate() { KILN_OUT="$out" bash "$repo/tools/ui-preview/gate.sh" "$@"; }
clean() { [[ -z $(find "$out/gate" -maxdepth 1 -name 'tree-*' 2>/dev/null) ]] && [[ $(g worktree list | wc -l) == 2 ]]; }
untouched() { [[ $(g for-each-ref --format='%(refname) %(objectname)'; g rev-parse HEAD; g status --porcelain; g worktree list --porcelain) == "$before" ]]; }
ran() { cat "$out/gate/$1"/ran.* 2>/dev/null; }

gate --branch a --branch b --plate 13 >/dev/null 2>&1; rc=$?
check "two branches and the gate merged, exit 0" test "$rc" = 0
check "the run saw a, b and the gate, and the preview args" bash -c '[[ $0 == *a.txt* && $0 == *b.txt* && $0 == *args=--plates\ --plate\ 13* ]]' "$(ran a+b)"
check "its worktree removed, others kept" clean
check "branches, HEAD, index, worktrees untouched" untouched
check "the gate tree had the gate commit" bash -c '[[ $0 == *gate-only.txt* ]]' "$(ran a+b)"

STUB_EXIT=1 gate --branch b >/dev/null 2>&1; rc=$?
check "a failing preview gives exit 1" test "$rc" = 1
check "removed after a failure" clean

gate --branch a --branch c >/dev/null 2>&1; rc=$?
check "a merge conflict gives exit 3" test "$rc" = 3
check "removed after a conflict" clean
check "untouched after a conflict" untouched

gate --branch no-such-branch >/dev/null 2>&1; rc=$?
check "an unknown branch gives exit 2" test "$rc" = 2
gate --branch >/dev/null 2>&1; rc=$?
check "--branch without a value gives exit 2" test "$rc" = 2

KILN_OUT="$out" STUB_SLEEP=30 timeout --preserve-status -s INT 3 bash "$repo/tools/ui-preview/gate.sh" --branch b >/dev/null 2>&1; rc=$?
check "Ctrl-C ends it (exit 130)" test "$rc" = 130
check "removed after Ctrl-C" clean
KILN_OUT="$out" STUB_SLEEP=30 timeout --preserve-status -s TERM 3 bash "$repo/tools/ui-preview/gate.sh" --branch b >/dev/null 2>&1; rc=$?
check "TERM ends it (exit 143)" test "$rc" = 143
check "removed after TERM" clean

rm -rf -- "$out/gate/a"
KILN_OUT="$out" STUB_SLEEP=2 bash "$repo/tools/ui-preview/gate.sh" --branch a >/dev/null 2>&1 & p1=$!
KILN_OUT="$out" STUB_SLEEP=2 bash "$repo/tools/ui-preview/gate.sh" --branch a >/dev/null 2>&1 & p2=$!
wait "$p1"; r1=$?; wait "$p2"; r2=$?
check "two runs at once both pass" test "$r1$r2" = 00
check "two runs at once had their own worktrees" bash -c '[[ $(grep -h "^tree=" "$0"/ran.* | sort -u | wc -l) == 2 ]]' "$out/gate/a"
check "removed after two runs at once" clean

(cd "$tmp" && KILN_OUT="rel out" bash "$repo/tools/ui-preview/gate.sh" --branch b >/dev/null 2>&1); rc=$?
check "a relative KILN_OUT (from another folder) works" bash -c '[[ $0 == 0 && -n $(ls "$1/rel out/gate/b"/ran.* 2>/dev/null) ]]' "$rc" "$tmp"
check "removed after a relative KILN_OUT" bash -c '[[ -z $(find "$0/rel out/gate" -maxdepth 1 -name "tree-*") && $(git -C "$1" worktree list | wc -l) == 2 ]]' "$tmp" "$repo"
check "untouched at the end" untouched
[[ -f $other/a.txt ]]; check "someone else's worktree still there" test $? = 0

echo "gate.sh self-test: $((n - fails)) of $n checks pass"
((fails == 0)) && echo "ui-preview self-test: pass" || echo "ui-preview self-test: FAIL"
((fails == 0))
