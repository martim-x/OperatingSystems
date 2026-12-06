#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build
for target in Lab-07a Lab-07b Lab-07c Lab-07x Lab-07d; do
    "${CC:-cc}" -std=c17 -O2 -Wall -Wextra -Werror "$target.c" -o "build/$target"
done
