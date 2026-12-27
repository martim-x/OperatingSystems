#!/bin/sh
# Keep stdout usable as: out=$(sh lab8/linux/prepare.sh)
set -eu
here=$(CDPATH= cd -- "$(dirname "$0")" && pwd)
case ${1:-demo} in
    demo)
        if [ "$(id -un)" != User-6d4ec851 ]; then
            printf '%s\n' 'Run: wsl.exe -u User-6d4ec851 -e sh lab8/linux/prepare.sh' >&2
            exit 1
        fi
        out="$HOME/os8"
        if [ -d "$out" ]; then out=$(mktemp -d "$out/run-XXXXXX"); else mkdir "$out"; fi ;;
    --test-only) out=$(mktemp -d "${TMPDIR:-/tmp}/os-lab8.XXXXXXXX") ;;
    *) exit 2 ;;
esac
out=$(CDPATH= cd -- "$out" && pwd)
sh "$here/build.sh" "$out" >&2
"${CXX:-g++}" -std=c++17 -O2 -Wall -Wextra -Wpedantic -pthread \
    "$here/../simulator/Lab-08d.cpp" -o "$out/Lab-08d" >&2
printf '%s\n' "$out"
