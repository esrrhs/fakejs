#!/usr/bin/env bash
# Build the FakeJS skeleton with fakecc.
# Usage: FAKECC=/path/to/fakecc FAKECC_RT=/path/to/fakecc/runtime tools/build_fakecc.sh [outdir]
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
fcc="${FAKECC:-fakecc}"
out="${1:-$root/build-fakecc}"
mkdir -p "$out"
"$fcc" -c "$root/src/pal.cpp" -o "$out/pal.o"
"$fcc" -c "$root/src/runtime.cpp" -o "$out/runtime.o"
"$fcc" "$root/src/main.cpp" "$out/pal.o" "$out/runtime.o" -o "$out/fjs"
"$fcc" "$root/test/test_skeleton.cpp" "$out/pal.o" "$out/runtime.o" -o "$out/unit_tests"
echo "built $out/fjs and $out/unit_tests"
