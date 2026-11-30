#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.repl's message suite on Linux (msgcore.h, messages.cpp over a fake kiln.hooks; no SEH fault case), for the
# native host suite runners (win1 native, run-content-suites' set): the Wine suites stay in run.sh.
exec bash "$(dirname "$0")/run.sh" msg-linux
