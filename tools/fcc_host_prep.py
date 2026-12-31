#!/usr/bin/env python3
"""Translate fakecc package sources into host C++ that g++/clang++ can compile.

fakecc requires a leading package declaration and uses import instead of
headers. Host compilers reject both. This script drops those lines and prepends
the declarations the host build needs. It does not rewrite the language subset.
"""
import sys
from pathlib import Path

PRELUDE = r'''
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
'''

def translate(text: str) -> str:
    out = []
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith("package ") and stripped.endswith(";"):
            continue
        if stripped.startswith("import "):
            continue
        out.append(line)
    return PRELUDE + "\n".join(out) + "\n"

def main() -> int:
    if len(sys.argv) != 3:
        print("usage: fcc_host_prep.py <input> <output>", file=sys.stderr)
        return 2
    src = Path(sys.argv[1])
    dst = Path(sys.argv[2])
    dst.parent.mkdir(parents=True, exist_ok=True)
    dst.write_text(translate(src.read_text()))
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
