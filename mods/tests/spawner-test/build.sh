#!/usr/bin/env bash
# The managed half of a spawner-test lab build into $KILN_OUT (what tools/deploy-server.sh builds, without the native
# DLLs: put those in $KILN_OUT/cmake/bin first, e.g. with dev31/tools/win1-native <worktree>), plus Kiln.Admin and this
# mod under $KILN_OUT/mods. Run from the worktree's root.
set -euo pipefail
out=${KILN_OUT:?set KILN_OUT}
repo=$(pwd)
b() { dotnet build "$1" -c Release -o "$2" --artifacts-path "$out/dotnet" -v q -nologo; }
b managed/Kiln.Host/Kiln.Host.csproj "$out/host" >/dev/null
for proj in managed/services/*/*.csproj; do b "$proj" "$out/host" >/dev/null 2>&1 || echo "build: $(basename "$proj" .csproj) failed (skipped)" >&2; done
b managed/Kiln.Game/Kiln.Game.csproj "$out/host" >/dev/null
tools/typegen/build-game.sh "$out/host" >/dev/null
b mods/samples/Hello/Hello.csproj "$out/mods/hello" >/dev/null
b mods/Kiln.Admin/Kiln.Admin.csproj "$out/mods/kiln-admin" >/dev/null
b mods/tests/spawner-test/SpawnerTest.csproj "$out/mods/spawner-test" >/dev/null
echo "build: ok ($out)"; ls "$out/mods"
