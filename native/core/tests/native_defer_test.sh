#!/usr/bin/env bash
# Host compatibility-rule and native deferral checks, including the shipped rules. No Wine or game.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
python3 -I "$here/test-native-defer.py"
