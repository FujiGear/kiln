#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# engine.h is also included by kiln-tools' impact_args.h. Keep that DLL's host suite in the shared-header check.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/tools-impact
trap 'rm -rf -- "$out"' EXIT
bash "$here/../../tools/tests/test-impact.sh" "$out"
