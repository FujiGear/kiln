#!/usr/bin/env bash
# The spawner-test lab (Kiln.Admin's spawners and raids, docs/kiln/launcher/admin-protocol.md section 8). Run from the
# worktree's root, inside a lab lock (/mnt/Dongus/kiln-wave/dev31/tools/lab mods/tests/spawner-test/run.sh <lab> <out>),
# with KILN_OUT holding a build (native DLLs in $KILN_OUT/cmake/bin, the managed host in $KILN_OUT/host; build.sh below):
#   mods/tests/spawner-test/run.sh <lab name> <out dir> [query port]
# Creates the lab if needed, deploys Kiln with Kiln.Admin and this mod (--policy any, --no-build), turns Kiln.Admin's lab
# switch on (kiln/data/kiln-admin/config.json "creatures": {"labPlayerCharacters": true}), starts the lab through
# labstart, waits for "spawner-test: DONE", copies kiln.log to <out>, and stops the lab. Exit 0 when nothing failed.
set -euo pipefail
lab=${1:?lab name}; out=${2:?out dir}; port=${3:-31733}
LABS=${KILN_LABS:-$HOME/srv/enshrouded/labs}
LABSTART=${LABSTART:-/mnt/Dongus/kiln-wave/tools/labstart}
dir=$LABS/$lab
mkdir -p "$out"
[[ -d $dir ]] || tools/lab/lab.sh new "$lab" "$port"
tools/deploy-server.sh "$dir" --policy any --no-build
mkdir -p "$dir/kiln/data/kiln-admin"
cat > "$dir/kiln/data/kiln-admin/config.json" <<'EOF'
{ "creatures": { "labPlayerCharacters": true } }
EOF
log=$dir/kiln/logs/kiln.log
from=0; [[ -f $log ]] && from=$(stat -c %s "$log")
"$LABSTART" "$lab"
status=timeout
for _ in $(seq 1 900); do
  sleep 2
  if [[ -f $log ]]; then
    size=$(stat -c %s "$log"); ((size < from)) && from=0
    if tail -c +"$((from + 1))" "$log" | grep -q 'spawner-test: DONE'; then status=done; break; fi
  fi
  [[ -n $(tools/lab/lab.sh pid "$lab") ]] || { status=exited; break; }
done
tail -c +"$((from + 1))" "$log" > "$out/kiln.log"
tools/lab/lab.sh stop "$lab" || true
# kiln.log has Windows line ends: without the CR the DONE line's "0$" below matches
grep -E 'spawner-test: (PASS|FAIL|INFO|DONE)' "$out/kiln.log" | tr -d '\r' | tee "$out/summary.txt" || true
echo "run: $status"
[[ $status == done ]] && grep -q 'spawner-test: DONE [0-9]* 0$' "$out/summary.txt"
