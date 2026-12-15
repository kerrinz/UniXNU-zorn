#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# Isolate hidden inline callbacks in distinct images. A regular executable
# may coalesce the two copies and mask a cross-image identity bug.
set -euo pipefail
source_file="$(cd "$(dirname "$0")" && pwd)/check-owner-clock.cpp"
test_dir=$(mktemp -d "${TMPDIR:-/tmp}/k80-owner.XXXXXXXX")
trap 'rm -rf "$test_dir"' EXIT
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -fvisibility-inlines-hidden)
if [[ $(uname -s) == Darwin ]]; then
    shared=(-dynamiclib -Wl,-undefined,dynamic_lookup)
    export_symbols=(-Wl,-export_dynamic)
    peer="$test_dir/peer.dylib"
else
    shared=(-shared -fPIC)
    export_symbols=(-rdynamic)
    peer="$test_dir/peer.so"
fi
"${CXX:-clang++}" "${flags[@]}" "${shared[@]}" -DZORN_OWNER_CLOCK_PEER "$source_file" -o "$peer"
"${CXX:-clang++}" "${flags[@]}" "${export_symbols[@]}" -DZORN_OWNER_CLOCK_DUAL "$source_file" "$peer" -o "$test_dir/check"
"$test_dir/check"
echo 'PASS owner clock lookup across isolated images'
