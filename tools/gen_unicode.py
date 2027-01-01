#!/usr/bin/env python3
"""Generates src/unicode_tables.cpp from the Unicode Character Database.

Usage: gen_unicode.py <ucd-dir> <output.cpp>

The tables cover what the lexer, the string builtins and the regular
expression engine need: identifier start/continue, white space, simple case
mapping, case folding and general categories. Input files (UCD 15.1.0):
DerivedCoreProperties.txt, PropList.txt, UnicodeData.txt, CaseFolding.txt.
Only static const data and small lookup functions are emitted, so the file
compiles unchanged under fakecc.
"""
import os
import sys


def parse_ranges(path, wanted):
    """{property: [(first, last), ...]} from a UCD range file."""
    props = {name: [] for name in wanted}
    with open(path, encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            fields = [x.strip() for x in line.split(";")]
            if len(fields) < 2 or fields[1] not in props:
                continue
            rng = fields[0].split("..")
            first = int(rng[0], 16)
            last = int(rng[1], 16) if len(rng) == 2 else first
            props[fields[1]].append((first, last))
    return {name: merge(ranges) for name, ranges in props.items()}


def merge(ranges):
    out = []
    for first, last in sorted(ranges):
        if out and first <= out[-1][1] + 1:
            out[-1] = (out[-1][0], max(out[-1][1], last))
        else:
            out.append((first, last))
    return out


def emit_ranges(out, name, ranges):
    out.append("static const u32 %s[] = {" % name)
    for i in range(0, len(ranges), 6):
        out.append("    " + " ".join("0x%x,0x%x," % r for r in ranges[i:i + 6]))
    out.append("};")
    out.append("#define %s_COUNT %d" % (name.upper(), len(ranges)))
    out.append("")


def emit_lookup(out, name, table, doc):
    out.append("/* %s */" % doc)
    out.append("static int %s(u32 cp) {" % name)
    out.append("    u32 lo = 0, hi = %s_COUNT;" % table.upper())
    out.append("    while (lo < hi) {")
    out.append("        u32 mid = (lo + hi) / 2;")
    out.append("        if (cp < %s[mid * 2]) {" % table)
    out.append("            hi = mid;")
    out.append("        } else if (cp > %s[mid * 2 + 1]) {" % table)
    out.append("            lo = mid + 1;")
    out.append("        } else {")
    out.append("            return 1;")
    out.append("        }")
    out.append("    }")
    out.append("    return 0;")
    out.append("}")
    out.append("")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    ucd, dest = sys.argv[1], sys.argv[2]

    dcp = parse_ranges(os.path.join(ucd, "DerivedCoreProperties.txt"), ["ID_Start", "ID_Continue"])
    plist = parse_ranges(os.path.join(ucd, "PropList.txt"), ["White_Space"])

    # UnicodeData.txt: one record per code point except the surrogate and
    # CJK ranges, which are given as First>/Last> pairs.
    categories = []          # (first, last, category)
    upper, lower, title = {}, {}, {}
    with open(os.path.join(ucd, "UnicodeData.txt"), encoding="utf-8") as f:
        pending = None
        for line in f:
            fields = line.rstrip("\n").split(";")
            cp = int(fields[0], 16)
            name, cat = fields[1], fields[2]
            if name.endswith(", First>"):
                pending = (cp, cat)
                continue
            if name.endswith(", Last>"):
                categories.append((pending[0], cp, pending[1]))
                pending = None
                continue
            categories.append((cp, cp, cat))
            if fields[3]:
                upper[cp] = int(fields[3], 16)
            if fields[4]:
                lower[cp] = int(fields[4], 16)
            if fields[5]:
                title[cp] = int(fields[5], 16)
    # merge adjacent ranges of the same category
    cat_ranges = []
    for first, last, cat in categories:
        if cat_ranges and cat_ranges[-1][2] == cat and cat_ranges[-1][1] + 1 == first:
            cat_ranges[-1] = (cat_ranges[-1][0], last, cat)
        else:
            cat_ranges.append((first, last, cat))
    cat_names = []
    for _, _, cat in cat_ranges:
        if cat not in cat_names:
            cat_names.append(cat)
    cat_names.sort()
    cat_index = {c: i for i, c in enumerate(cat_names)}

    # Case folding: the simple mappings (status C and S) are used for
    # comparisons; full mappings (F) are applied by the string builtins.
    fold = {}
    with open(os.path.join(ucd, "CaseFolding.txt"), encoding="utf-8") as f:
        for line in f:
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            fields = [x.strip() for x in line.split(";")]
            if fields[1] in ("C", "S"):
                fold[int(fields[0], 16)] = int(fields[2], 16)

    def emit_map(out, name, mapping, doc):
        items = sorted(mapping.items())
        out.append("/* %s */" % doc)
        out.append("static const u32 %s[] = {" % name)
        for i in range(0, len(items), 5):
            out.append("    " + " ".join("0x%x,0x%x," % kv for kv in items[i:i + 5]))
        out.append("};")
        out.append("#define %s_COUNT %d" % (name.upper(), len(items)))
        out.append("static u32 %s_lookup(u32 cp) {" % name)
        out.append("    u32 lo = 0, hi = %s_COUNT;" % name.upper())
        out.append("    while (lo < hi) {")
        out.append("        u32 mid = (lo + hi) / 2;")
        out.append("        if (cp < %s[mid * 2]) {" % name)
        out.append("            hi = mid;")
        out.append("        } else if (cp > %s[mid * 2]) {" % name)
        out.append("            lo = mid + 1;")
        out.append("        } else {")
        out.append("            return %s[mid * 2 + 1];" % name)
        out.append("        }")
        out.append("    }")
        out.append("    return cp;")
        out.append("}")
        out.append("")

    out = []
    out.append('/* Unicode character data (UCD 15.1.0). Generated by')
    out.append(' * tools/gen_unicode.py from the Unicode Character Database; do not')
    out.append(' * edit. License: https://www.unicode.org/license.txt */')
    out.append('#include "fakejs_internal.h"')
    out.append("")
    emit_ranges(out, "id_start_table", dcp["ID_Start"])
    emit_lookup(out, "in_id_start", "id_start_table", "ID_Start: first character of an identifier")
    emit_ranges(out, "id_continue_table", dcp["ID_Continue"])
    emit_lookup(out, "in_id_continue", "id_continue_table", "ID_Continue: later characters of an identifier")
    emit_ranges(out, "white_space_table", plist["White_Space"])
    emit_lookup(out, "in_white_space", "white_space_table", "White_Space property")

    out.append("/* General categories, as ranges carrying a category index. */")
    out.append("static const char *const category_names[] = {")
    out.append("    " + ", ".join('"%s"' % c for c in cat_names))
    out.append("};")
    out.append("#define CATEGORY_COUNT %d" % len(cat_ranges))
    out.append("static const u32 category_table[] = {")
    for i in range(0, len(cat_ranges), 4):
        out.append("    " + " ".join("0x%x,0x%x,%d," % (a, b, cat_index[c]) for a, b, c in cat_ranges[i:i + 4]))
    out.append("};")
    out.append("")
    out.append("int fjs_unicode_category(u32 cp) {")
    out.append("    u32 lo = 0, hi = CATEGORY_COUNT;")
    out.append("    while (lo < hi) {")
    out.append("        u32 mid = (lo + hi) / 2;")
    out.append("        if (cp < category_table[mid * 3]) {")
    out.append("            hi = mid;")
    out.append("        } else if (cp > category_table[mid * 3 + 1]) {")
    out.append("            lo = mid + 1;")
    out.append("        } else {")
    out.append("            return (int)category_table[mid * 3 + 2];")
    out.append("        }")
    out.append("    }")
    out.append("    return %d;   /* Cn: unassigned */" % cat_index["Cn"])
    out.append("}")
    out.append("")
    out.append("const char *fjs_unicode_category_name(int category) {")
    out.append("    return category >= 0 && category < %d ? category_names[category] : \"Cn\";" % len(cat_names))
    out.append("}")
    out.append("")
    emit_map(out, "to_upper_table", upper, "Simple uppercase mapping")
    emit_map(out, "to_lower_table", lower, "Simple lowercase mapping")
    emit_map(out, "to_title_table", title, "Simple titlecase mapping")
    emit_map(out, "case_fold_table", fold, "Simple case folding (C and S)")
    out.append("u32 fjs_unicode_to_upper(u32 cp) { return to_upper_table_lookup(cp); }")
    out.append("u32 fjs_unicode_to_lower(u32 cp) { return to_lower_table_lookup(cp); }")
    out.append("u32 fjs_unicode_to_title(u32 cp) { return to_title_table_lookup(cp); }")
    out.append("u32 fjs_unicode_case_fold(u32 cp) { return case_fold_table_lookup(cp); }")
    out.append("int fjs_unicode_is_id_start(u32 cp) { return in_id_start(cp); }")
    out.append("int fjs_unicode_is_id_continue(u32 cp) { return in_id_continue(cp); }")
    out.append("int fjs_unicode_is_white_space(u32 cp) { return in_white_space(cp); }")
    out.append("")

    with open(dest, "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    print("wrote %s: %d id_start, %d id_continue, %d white_space, %d category ranges, %d categories"
          % (dest, len(dcp["ID_Start"]), len(dcp["ID_Continue"]), len(plist["White_Space"]),
             len(cat_ranges), len(cat_names)))


if __name__ == "__main__":
    main()
