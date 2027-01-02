#!/bin/bash
# Runs the whole loader against a pretend PS5. Needs clang and a build of the menu:
# run ../build.sh first.
set -euo pipefail
cd "$(dirname "$0")"
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
clang=${CC:-clang-18}
"$clang" -std=gnu11 -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -Ifake -I../src -o "$out/test" \
    test_loader.c ../src/hook.S ../src/script.S -I../src -Wl,-z,noexecstack "$@"
"$out/test"
