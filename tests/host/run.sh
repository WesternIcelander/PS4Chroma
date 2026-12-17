#!/usr/bin/env bash
# Host test for the Chroma reader (src/chroma_read.c): reads every beatmap file of every map that names Chroma in its
# Info.dat, in C (in the build image) and with the Node reference (tools/chroma-dump.js), and compares the dumps.
# Also prints the slowest files for the C reader.
# Usage (Git Bash): tests/host/run.sh [CustomLevels dir]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
project="$(cd "$here/../.." && pwd)"
maps="${1:-D:/Software/BSManager/SharedContent/SharedMaps/CustomLevels}"
out="$project/build/host"
mkdir -p "$out"
if command -v cygpath >/dev/null 2>&1; then
  pm="$(cygpath -m "$project")"; mm="$(cygpath -m "$maps")"; export MSYS_NO_PATHCONV=1
else
  pm="$project"; mm="$maps"
fi
node "$pm/tools/chroma-dump.js" list "$mm" > "$out/list.txt"
echo "$(wc -l < "$out/list.txt") beatmap files"
[ "${KEEP_JS:-0}" = 1 ] && [ -s "$out/js.txt" ] || node "$pm/tools/chroma-dump.js" dump "$mm" < "$out/list.txt" > "$out/js.txt"
docker run --rm -i -v "$pm:/p" -v "$mm:/maps:ro" -w /p ps4-goldhen-build bash -c \
  'clang -O2 -Wall -Wextra -Wno-unused-parameter -Isrc tests/host/chroma_test.c src/chroma_read.c -lm -o build/host/chroma_test &&
   build/host/chroma_test /maps < build/host/list.txt > build/host/c.txt &&
   build/host/chroma_test /maps -t < build/host/list.txt > build/host/time.txt'
echo "slowest (C):"; sort -rn "$out/time.txt" | head -3
if diff "$out/js.txt" "$out/c.txt" > "$out/diff.txt"; then
  echo "PASS: identical ($(grep -c '^FILE' "$out/c.txt") files, $(awk '/^DATA/ {n += $3} END {print n}' "$out/c.txt") records with Chroma data)"
else
  echo "FAIL: $(grep -c '^[<>]' "$out/diff.txt") differing lines"; head -20 "$out/diff.txt"; exit 1
fi
