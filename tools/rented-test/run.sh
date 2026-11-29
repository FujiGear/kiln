#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# tools/rented-test/run.sh [cargo test args...]: builds the local test servers (Dockerfile), starts them published on
# 127.0.0.1 only, runs kiln-manage's tests/rented_live.rs against SFTP (password and key), explicit and implicit FTPS
# and plain FTP, then removes the container (and with RENTED_TEST_RMI=1 the image). Cargo runs from the repository
# root with the caller's CARGO_* settings; CARGO="..." overrides the cargo command (a slot wrapper).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
img=kiln-rented-test:1; name=kiln-rented-test-$$
work=$(mktemp -d "${TMPDIR:-/tmp}/kiln-rented-test.XXXXXX"); trap 'docker rm -f "$name" >/dev/null 2>&1 || true; rm -rf "$work"; [ "${RENTED_TEST_RMI:-0}" = 1 ] && docker rmi "$img" >/dev/null 2>&1 || true' EXIT
docker image inspect "$img" >/dev/null 2>&1 || docker build --cpu-shares 2 -q -t "$img" "$here" >/dev/null
ssh-keygen -q -t ed25519 -N '' -C kiln-rented-test -f "$work/id"
ports=(-p 127.0.0.1:2222:2222 -p 127.0.0.1:2121:2121 -p 127.0.0.1:9990:9990 -p 127.0.0.1:2122:2122 -p 127.0.0.1:30000-30029:30000-30029)
docker run -d --rm --cpu-shares 2 --name "$name" -v "$work/id.pub:/keys/id.pub:ro" "${ports[@]}" "$img" >/dev/null
for _ in $(seq 1 50); do (exec 3<>/dev/tcp/127.0.0.1/2222) 2>/dev/null && (exec 3<>/dev/tcp/127.0.0.1/2121) 2>/dev/null && break; sleep 0.2; done
export KILN_RENTED_TEST="sftp,2222,kiln,kiln-test-pass,game;sftp-key,2222,kiln,$work/id,/home/kiln/game;ftps-explicit,2121,kiln,kiln-test-pass,game;ftps-implicit,9990,kiln,kiln-test-pass,/home/kiln/game;ftp,2122,kiln,kiln-test-pass,game"
cd "$root"
rc=0
${CARGO:-cargo} test -p kiln-manage --features rented --test rented_live "$@" -- --nocapture || rc=$?
# every removal of a mod folder that held a link deleted the link, never what it points to
docker exec "$name" test -f /home/kiln/outside/canary.txt || { echo "rented-test: the canary outside the game folder is gone" >&2; rc=1; }
exit $rc
