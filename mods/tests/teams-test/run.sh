#!/usr/bin/env bash
# The teams-test lab (lane b4-teams; docs/kiln/launcher/admin-protocol.md section 8, "Teams, PvP, bases and protected
# objects"). Bot players are a dev.32 tool, so this runs from a tree with dev.32's labbot and this lane merged, inside a
# lab lock (/mnt/Dongus/kiln-wave/dev31/tools/lab mods/tests/teams-test/run.sh <lab> <out> [queryPort] [labPort]), with
# KILN_OUT holding a build: native DLLs in $KILN_OUT/cmake/bin, the managed host in $KILN_OUT/host, and the mods
# kiln-admin, labbot-test, protect-test and teams-test in $KILN_OUT/mods.
# Two server sessions: the first drives teams, /team, PvP, zones, bases and a lock (drive.py first); the second, after a
# restart, checks the lock found its chest again (drive.py after-restart). Logs and the driver's output go to <out>.
set -uo pipefail
lab=${1:?lab name}; out=${2:?out dir}; qport=${3:-31741}; lport=${4:-31975}
LABS=${KILN_LABS:-$HOME/srv/enshrouded/labs}
LABSTART=${LABSTART:-/mnt/Dongus/kiln-wave/tools/labstart}
dir=$LABS/$lab
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$out"
say() { echo "[$(date +%T)] $*" | tee -a "$out/session.txt"; }
[[ -d $dir ]] || tools/lab/lab.sh new "$lab" "$qport" > "$out/new.txt" 2>&1
tools/deploy-server.sh "$dir" --policy any --no-build > "$out/deploy.txt" 2>&1 || { say "deploy failed: $(tail -1 "$out/deploy.txt")"; exit 1; }
for d in "$dir"/kiln/mods/*/; do
  case $(basename "$d") in kiln-admin|labbot-test|protect-test|teams-test) ;; *) rm -rf "${d:?}" ;; esac
done
say "mods: $(ls "$dir/kiln/mods" | tr '\n' ' ')"
printf '{ "labPort": %s }\n' "$lport" > "$dir/kiln/config/network.json"
rm -rf "$dir/kiln/data/kiln-admin"   # a clean Kiln.Admin state for the run (teams, zones, locks)
# lab bots have no SteamID64: Kiln.Admin's lab switch keys them by account id for teams and PvP
mkdir -p "$dir/kiln/data/kiln-admin" && printf '{ "teams": { "labAccounts": true } }\n' > "$dir/kiln/data/kiln-admin/config.json"

session() {  # <name> <drive phase>
  local name=$1 phase=$2
  rm -f "$dir/kiln/logs/kiln.log"
  "$LABSTART" "$lab" > "$out/start-$name.txt" 2>&1
  say "start $name: $(tail -1 "$out/start-$name.txt")"
  local up=0
  for _ in $(seq 1 450); do
    [[ -z $(tools/lab/lab.sh pid "$lab") ]] && { say "the server exited during start"; break; }
    if python3 -I tools/labbot/labbot.py --port "$lport" status > "$out/status-$name.json" 2>/dev/null &&
       grep -q '"available": true' "$out/status-$name.json"; then up=1; break; fi
    sleep 2
  done
  local rc=2
  if ((up)); then
    say "LabBots available"
    LAB=$dir LAB_PORT=$lport LABBOT=$PWD/tools/labbot STATE=$out/state.json timeout 1500 python3 -I "$here/drive.py" "$phase" > "$out/drive-$name.txt" 2>&1
    rc=$?
    say "drive $phase rc=$rc: $(tail -1 "$out/drive-$name.txt")"
  fi
  tools/lab/lab.sh stop "$lab" > "$out/stop-$name.txt" 2>&1
  say "stopped $name: $(tail -1 "$out/stop-$name.txt")"
  mkdir -p "$out/logs-$name" && cp -a "$dir/kiln/logs/." "$out/logs-$name/" 2>/dev/null
  cp -a "$dir/kiln/data/kiln-admin" "$out/data-$name" 2>/dev/null
  return $rc
}

session first first; r1=$?
session restart after-restart; r2=$?
grep -hE 'PASS|FAIL|DONE' "$out"/drive-*.txt | tee "$out/summary.txt"
say "result: first rc=$r1, after restart rc=$r2"
((r1 == 0 && r2 == 0))
