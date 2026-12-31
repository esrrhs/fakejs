#!/usr/bin/env bash
# Convert the GCC-native FakeJS sources and build them with fakecc.
# Usage:
#   FAKECC=/path/to/fakecc FAKECC_RT=/path/to/fakecc/runtime tools/build_fakecc.sh [outdir]
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
fcc="${FAKECC:-fakecc}"
out="${1:-$root/build-fakecc}"
gen="$out/generated"
mkdir -p "$gen"

python3 "$root/tools/prep_fakecc.py" "$root/src/pal.c" "$gen/pal.c"
python3 "$root/tools/prep_fakecc.py" "$root/src/runtime.c" "$gen/runtime.c"
python3 "$root/tools/prep_fakecc.py" "$root/src/main.c" "$gen/main.c"
python3 "$root/tools/prep_fakecc.py" "$root/test/test_skeleton.c" "$gen/test_skeleton.c"

# Compile the package together. A single-file -c does not see sibling symbols.
"$fcc" "$gen/main.c" "$gen/pal.c" "$gen/runtime.c" -o "$out/fjs"
"$fcc" "$gen/test_skeleton.c" "$gen/pal.c" "$gen/runtime.c" -o "$out/unit_tests"
echo "built $out/fjs and $out/unit_tests"
