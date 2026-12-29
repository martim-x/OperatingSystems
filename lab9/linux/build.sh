#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
for item in a b c; do
    g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 "Lab-09${item}.cpp" -o "build/Lab-09${item}"
done
g++ -std=c++17 -Wall -Wextra -Wpedantic -Werror -O2 Lab-09-async.cpp -pthread -lrt -o build/Lab-09-async
