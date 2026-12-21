#!/bin/sh
set -eu
if [ "$#" -ne 1 ]; then
    printf 'Usage: %s OUTPUT_DIR\n' "$0" >&2
    exit 2
fi
mkdir -p "$1"
out=$(cd "$1" && pwd)
cd "$(dirname "$0")"
for target in Lab-08a Lab-08b Lab-08c; do
    "${CC:-cc}" -std=c17 -O0 -g -fPIE -pie -Wall -Wextra -Werror "$target.c" -o "$out/$target"
done
