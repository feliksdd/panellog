#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=c11 -Wall -Wextra -Werror -pedantic -O2 -I../components/panel_core/include test_core.c ../components/panel_core/panel_core.c -lm -o "$out"
"$out"
