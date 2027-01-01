/* Strings and property keys.
 *
 * JS strings are immutable sequences of UTF-16 code units. Storage is
 * Latin-1 when every unit fits in a byte, UTF-16 otherwise; concatenation
 * builds ropes (bounded depth) that are flattened in place on demand, and
 * slices may share a flat parent. Hashes are computed over code units so
 * they agree across encodings.
 *
 * Property keys are interned in a per-VM table: every key is a key id, and
 * strings that become keys are atoms that the table keeps alive.
 */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>
#include <stdio.h>

int fjs_number_to_radix_abs(double v, int radix, char *buf);
double fjs_random_u64_double(FjsVM *vm);

/* ---- allocation helpers ---- */

static FjsString *alloc_string(FjsVM *vm, u32 units, int latin1) {
    u32 bytes = latin1 ? units : units * 2;
    FjsString *s = (FjsString *)fjs_gc_alloc(vm, FJS_T_STRING, (u32)sizeof(FjsString) + bytes + 1u);
    return s;
}

static void set_inline_data(FjsString *s, int latin1) {
    if (latin1) {
        s->u.lat = (u8 *)(s + 1);
    } else {
        s->u.u16 = (u16 *)(s + 1);
    }
}

static int units_fit_latin1(const u16 *units, u32 len) {
    u32 i;
    for (i = 0; i < len; i++) {
        if (units[i] > 0xff) {
            return 0;
        }
    }
    return 1;
}

FjsString *fjs_string_new_latin1(FjsVM *vm, const u8 *data, u32 len) {
    FjsString *s;
    if (len > FJS_STRING_MAX_LENGTH) {
        return 0;
    }
    s = alloc_string(vm, len, 1);
    if (s == 0) {
        return 0;
    }
    s->length = len;
    s->cell.flags = STR_LATIN1;
    set_inline_data(s, 1);
    if (len) {
        memcpy(s->u.lat, data, len);
    }
    return s;
}

FjsString *fjs_string_new_utf16(FjsVM *vm, const u16 *units, u32 len) {
    FjsString *s;
    if (len > FJS_STRING_MAX_LENGTH) {
        return 0;
    }
    if (units_fit_latin1(units, len)) {
        s = alloc_string(vm, len, 1);
        if (s == 0) {
            return 0;
        }
        s->length = len;
        s->cell.flags = STR_LATIN1;
        set_inline_data(s, 1);
        {
            u32 i;
            for (i = 0; i < len; i++) {
                s->u.lat[i] = (u8)units[i];
            }
        }
        return s;
    }
    s = alloc_string(vm, len, 0);
    if (s == 0) {
        return 0;
    }
    s->length = len;
    s->cell.flags = STR_UTF16;
    set_inline_data(s, 0);
    memcpy(s->u.u16, units, (size_t)len * 2);
    return s;
}

FjsString *fjs_string_new_ascii(FjsVM *vm, const char *data, u32 len) {
    return fjs_string_new_latin1(vm, (const u8 *)data, len);
}

FjsString *fjs_string_new_cstr(FjsVM *vm, const char *cstr) {
    return fjs_string_new_latin1(vm, (const u8 *)cstr, (u32)strlen(cstr));
}

JSValue fjs_string_from_cstr(FjsVM *vm, const char *cstr) {
    FjsString *s = fjs_string_new_cstr(vm, cstr);
    return s ? JS_BOX_PTR(s) : JS_EMPTY;
}

JSValue fjs_string_from_ascii(FjsVM *vm, const char *data, u32 len) {
    FjsString *s = fjs_string_new_ascii(vm, data, len);
    return s ? JS_BOX_PTR(s) : JS_EMPTY;
}

JSValue fjs_string_from_latin1(FjsVM *vm, const u8 *data, u32 len) {
    FjsString *s = fjs_string_new_latin1(vm, data, len);
    return s ? JS_BOX_PTR(s) : JS_EMPTY;
}

JSValue fjs_string_from_utf16(FjsVM *vm, const u16 *units, u32 len) {
    FjsString *s = fjs_string_new_utf16(vm, units, len);
    return s ? JS_BOX_PTR(s) : JS_EMPTY;
}

/* Decodes UTF-8; malformed sequences and surrogates become U+FFFD. */
JSValue fjs_string_from_utf8(FjsVM *vm, const u8 *utf8, u32 len) {
    u32 pos = 0;
    u32 cp;
    u16 *units;
    u32 n = 0;
    JSValue result;
    if (len == 0) {
        return fjs_string_from_latin1(vm, 0, 0);
    }
    units = (u16 *)fjs_pal_alloc((unsigned long)len * 2 + 2);
    if (units == 0) {
        return JS_EMPTY;
    }
    while (pos < len) {
        if (fjs_utf8_decode(utf8, len, &pos, &cp)) {
            if (cp >= 0x10000) {
                cp -= 0x10000;
                units[n++] = (u16)(0xd800 + (cp >> 10));
                units[n++] = (u16)(0xdc00 + (cp & 0x3ff));
            } else {
                units[n++] = (u16)cp;
            }
        }
        /* malformed: U+FFFD, pos advanced by one byte */
        else {
            units[n++] = 0xfffd;
        }
    }
    result = fjs_string_from_utf16(vm, units, n);
    fjs_pal_free(units);
    return result;
}

/* ---- flattening ---- */

int fjs_string_is_flat(FjsString *s) {
    return STR_IS_FLAT(s->cell.flags);
}

int fjs_string_is_latin1(FjsString *s) {
    return (s->cell.flags & STR_LATIN1) != 0;
}

/* Fills the (already allocated) flat storage of `s` from its rope children,
 * passed separately: s->u already holds the new buffer. */
static void fill_from_rope(FjsString *s, FjsString *left, FjsString *right, int latin1) {
    u32 pos = 0;
    FjsString *stack[FJS_ROPE_MAX_DEPTH * 2 + 2];
    int sp = 0;
    stack[sp++] = left;
    stack[sp++] = right;
    while (sp > 0) {
        FjsString *cur = stack[--sp];
        if (cur->cell.flags & STR_ROPE) {
            /* children were flattened first (depth is bounded) */
            stack[sp++] = cur->u.rope.left;
            stack[sp++] = cur->u.rope.right;
        } else if (cur->cell.flags & STR_SUBSTRING) {
            FjsString *parent = cur->u.sub.parent;
            u32 off = cur->u.sub.offset;
            u32 i;
            for (i = 0; i < cur->length; i++) {
                u32 cu = fjs_string_char_at(parent, off + i);
                if (latin1) s->u.lat[pos++] = (u8)cu;
                else s->u.u16[pos++] = (u16)cu;
            }
        } else if (cur->cell.flags & STR_LATIN1) {
            u32 i;
            for (i = 0; i < cur->length; i++) {
                u32 cu = cur->u.lat[i];
                if (latin1) s->u.lat[pos++] = (u8)cu;
                else s->u.u16[pos++] = (u16)cu;
            }
        } else {
            u32 i;
            for (i = 0; i < cur->length; i++) {
                u32 cu = cur->u.u16[i];
                if (latin1) s->u.lat[pos++] = (u8)cu;
                else s->u.u16[pos++] = (u16)cu;
            }
        }
    }
}

void fjs_string_flatten(FjsVM *vm, FjsString *s) {
    (void)vm;
    if (STR_IS_FLAT(s->cell.flags)) {
        return;
    }
    if (s->cell.flags & STR_ROPE) {
        int latin1 = 1;
        FjsString *left = s->u.rope.left;
        FjsString *right = s->u.rope.right;
        /* resolve children first (depth bounded by FJS_ROPE_MAX_DEPTH) */
        if (!STR_IS_FLAT(left->cell.flags)) {
            fjs_string_flatten(vm, left);
        }
        if (!STR_IS_FLAT(right->cell.flags)) {
            fjs_string_flatten(vm, right);
        }
        if (!(left->cell.flags & STR_LATIN1) || !(right->cell.flags & STR_LATIN1)) {
            latin1 = 0;
        }
        {
            u32 bytes = latin1 ? s->length : s->length * 2;
            u8 *buf = (u8 *)fjs_pal_alloc(bytes + 1);
            if (buf == 0) {
                fjs_vm_raise_oom(vm);
                return;
            }
            if (latin1) {
                s->u.lat = buf;
            } else {
                s->u.u16 = (u16 *)buf;
            }
            s->cell.flags = (u8)(STR_EXTERNAL | (latin1 ? STR_LATIN1 : STR_UTF16));
            fill_from_rope(s, left, right, latin1);
        }
        return;
    }
    /* substring: copy out of the parent */
    {
        FjsString *parent = s->u.sub.parent;
        u32 off = s->u.sub.offset;
        u32 len = s->length;
        if (parent->cell.flags & STR_LATIN1) {
            u8 *buf = (u8 *)fjs_pal_alloc(len + 1);
            if (buf == 0) {
                fjs_vm_raise_oom(vm);
                return;
            }
            memcpy(buf, parent->u.lat + off, len);
            s->u.lat = buf;
            s->cell.flags = (u8)(STR_EXTERNAL | STR_LATIN1);
        } else {
            u16 *buf = (u16 *)fjs_pal_alloc((size_t)len * 2 + 2);
            if (buf == 0) {
                fjs_vm_raise_oom(vm);
                return;
            }
            memcpy(buf, parent->u.u16 + off, (size_t)len * 2);
            s->u.u16 = buf;
            s->cell.flags = (u8)(STR_EXTERNAL | STR_UTF16);
        }
    }
}

static FjsString *flat(FjsVM *vm, FjsString *s) {
    fjs_string_flatten(vm, s);
    return s;
}

u32 fjs_string_char_at(FjsString *s, u32 i) {
    if (s->cell.flags & STR_LATIN1) {
        return s->u.lat[i];
    }
    return s->u.u16[i];
}

/* ---- hashing ---- */

u32 fjs_string_hash(FjsVM *vm, FjsString *s) {
    if (!(s->cell.flags & STR_HASH_VALID)) {
        u32 h = 2166136261u;
        u32 i;
        flat(vm, s);
        for (i = 0; i < s->length; i++) {
            h ^= fjs_string_char_at(s, i);
            h *= 16777619u;
        }
        if (h == 0) h = 1;
        s->hash = h;
        s->cell.flags |= STR_HASH_VALID;
    }
    return s->hash;
}

/* ---- concatenation ---- */

static FjsString *concat_flat(FjsVM *vm, FjsString *a, FjsString *b) {
    u32 la = a->length, lb = b->length;
    int latin1 = (a->cell.flags & STR_LATIN1) && (b->cell.flags & STR_LATIN1);
    FjsString *s = alloc_string(vm, la + lb, latin1);
    u32 i;
    if (s == 0) {
        return 0;
    }
    s->length = la + lb;
    s->cell.flags = (u8)(latin1 ? STR_LATIN1 : STR_UTF16);
    set_inline_data(s, latin1);
    if (latin1) {
        if (la) memcpy(s->u.lat, a->u.lat, la);
        if (lb) memcpy(s->u.lat + la, b->u.lat, lb);
    } else {
        for (i = 0; i < la; i++) s->u.u16[i] = (u16)fjs_string_char_at(a, i);
        for (i = 0; i < lb; i++) s->u.u16[la + i] = (u16)fjs_string_char_at(b, i);
    }
    return s;
}

JSValue fjs_string_concat(FjsVM *vm, JSValue av, JSValue bv) {
    FjsString *a = (FjsString *)JS_PTR(av);
    FjsString *b = (FjsString *)JS_PTR(bv);
    FjsString *s;
    u32 depth;
    if (a->length == 0) return bv;
    if (b->length == 0) return av;
    if ((u64)a->length + b->length > FJS_STRING_MAX_LENGTH) {
        fjs_throw_range_error(vm, "Invalid string length");
        return JS_EXC;
    }
    flat(vm, a);
    flat(vm, b);
    /* short results are cheaper flat */
    if ((u64)a->length + b->length <= 16) {
        s = concat_flat(vm, a, b);
        return s ? JS_BOX_PTR(s) : JS_EMPTY;
    }
    depth = 1 + (a->depth > b->depth ? a->depth : b->depth);
    if (depth > FJS_ROPE_MAX_DEPTH) {
        s = concat_flat(vm, a, b);
        return s ? JS_BOX_PTR(s) : JS_EMPTY;
    }
    s = (FjsString *)fjs_gc_alloc(vm, FJS_T_STRING, (u32)sizeof(FjsString));
    if (s == 0) {
        return JS_EMPTY;
    }
    s->length = a->length + b->length;
    s->cell.flags = STR_ROPE;
    s->depth = (u8)depth;
    /* the barrier also marks the children of a cell allocated while marking */
    fjs_gc_store_cell(vm, &s->cell, (void **)&s->u.rope.left, &a->cell);
    fjs_gc_store_cell(vm, &s->cell, (void **)&s->u.rope.right, &b->cell);
    return JS_BOX_PTR(s);
}

/* ---- slices ---- */

JSValue fjs_string_substring(FjsVM *vm, JSValue sv, u32 start, u32 end) {
    FjsString *s = (FjsString *)JS_PTR(sv);
    FjsString *r;
    u32 len;
    if (start >= s->length) start = s->length;
    if (end > s->length) end = s->length;
    if (end <= start) {
        return fjs_string_from_latin1(vm, 0, 0);
    }
    len = end - start;
    if (len == s->length) {
        return sv;
    }
    flat(vm, s);
    if (len <= 8) {
        u32 i;
        if (s->cell.flags & STR_LATIN1) {
            return fjs_string_from_latin1(vm, s->u.lat + start, len);
        }
        /* narrow when possible */
        if (units_fit_latin1(s->u.u16 + start, len)) {
            u8 tmp[8];
            for (i = 0; i < len; i++) tmp[i] = (u8)s->u.u16[start + i];
            return fjs_string_from_latin1(vm, tmp, len);
        }
        return fjs_string_from_utf16(vm, s->u.u16 + start, len);
    }
    r = (FjsString *)fjs_gc_alloc(vm, FJS_T_STRING, (u32)sizeof(FjsString));
    if (r == 0) {
        return JS_EMPTY;
    }
    r->length = len;
    r->cell.flags = STR_SUBSTRING;
    fjs_gc_store_cell(vm, &r->cell, (void **)&r->u.sub.parent, &s->cell);
    r->u.sub.offset = start;
    return JS_BOX_PTR(r);
}

/* ---- comparison ---- */

int fjs_string_compare(FjsVM *vm, JSValue av, JSValue bv) {
    FjsString *a = (FjsString *)JS_PTR(av);
    FjsString *b = (FjsString *)JS_PTR(bv);
    u32 n = a->length < b->length ? a->length : b->length;
    u32 i;
    flat(vm, a);
    flat(vm, b);
    if ((a->cell.flags & STR_LATIN1) && (b->cell.flags & STR_LATIN1)) {
        int c = memcmp(a->u.lat, b->u.lat, n);
        if (c) return c < 0 ? -1 : 1;
    } else {
        for (i = 0; i < n; i++) {
            u32 x = fjs_string_char_at(a, i), y = fjs_string_char_at(b, i);
            if (x != y) return x < y ? -1 : 1;
        }
    }
    if (a->length == b->length) return 0;
    return a->length < b->length ? -1 : 1;
}

int fjs_string_equals(FjsVM *vm, JSValue av, JSValue bv) {
    FjsString *a = (FjsString *)JS_PTR(av);
    FjsString *b = (FjsString *)JS_PTR(bv);
    u32 i;
    if (av == bv) return 1;
    if (a->length != b->length) return 0;
    if (a->length == 0) return 1;
    flat(vm, a);
    flat(vm, b);
    if ((a->cell.flags & STR_HASH_VALID) && (b->cell.flags & STR_HASH_VALID) && a->hash != b->hash) return 0;
    if ((a->cell.flags & STR_LATIN1) && (b->cell.flags & STR_LATIN1)) {
        return memcmp(a->u.lat, b->u.lat, a->length) == 0;
    }
    for (i = 0; i < a->length; i++) {
        if (fjs_string_char_at(a, i) != fjs_string_char_at(b, i)) return 0;
    }
    return 1;
}

int fjs_string_equals_ascii(FjsVM *vm, JSValue av, const char *ascii, u32 len) {
    FjsString *a = (FjsString *)JS_PTR(av);
    u32 i;
    if (a->length != len) return 0;
    flat(vm, a);
    for (i = 0; i < len; i++) {
        if (fjs_string_char_at(a, i) != (u8)ascii[i]) return 0;
    }
    return 1;
}

int fjs_string_equals_cstr(FjsVM *vm, JSValue av, const char *ascii) {
    return fjs_string_equals_ascii(vm, av, ascii, (u32)strlen(ascii));
}

/* ---- conversions ---- */

char *fjs_string_to_utf8(FjsVM *vm, JSValue sv, u32 *out_len) {
    FjsString *s = (FjsString *)JS_PTR(sv);
    char *buf = (char *)fjs_pal_alloc((unsigned long)s->length * 4 + 1);
    u32 pos = 0, i;
    if (buf == 0) {
        *out_len = 0;
        return 0;
    }
    flat(vm, s);
    for (i = 0; i < s->length; i++) {
        u32 cp = fjs_string_char_at(s, i);
        if (cp >= 0xd800 && cp <= 0xdbff && i + 1 < s->length) {
            u32 lo = fjs_string_char_at(s, i + 1);
            if (lo >= 0xdc00 && lo <= 0xdfff) {
                cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
                i++;
            }
        }
        if (cp >= 0xd800 && cp <= 0xdfff) cp = 0xfffd;
        pos += (u32)fjs_utf8_encode(cp, (u8 *)buf + pos);
    }
    buf[pos] = 0;
    *out_len = pos;
    return buf;
}

/* Copies the string's code units into a malloc'd buffer. */
u16 *fjs_string_to_utf16(FjsVM *vm, JSValue sv, u32 *out_len) {
    FjsString *s = (FjsString *)JS_PTR(sv);
    u16 *buf = (u16 *)fjs_pal_alloc((unsigned long)s->length * 2 + 2);
    u32 i;
    *out_len = s->length;
    if (buf == 0) {
        return 0;
    }
    flat(vm, s);
    for (i = 0; i < s->length; i++) {
        buf[i] = (u16)fjs_string_char_at(s, i);
    }
    return buf;
}

/* Returns 1 and fills buf (capacity cap) when the string is pure ASCII. */
int fjs_string_to_ascii(FjsVM *vm, JSValue sv, char *buf, u32 cap, u32 *out_len) {
    FjsString *s = (FjsString *)JS_PTR(sv);
    u32 i;
    *out_len = s->length;
    if (s->length > cap) {
        return 0;
    }
    flat(vm, s);
    for (i = 0; i < s->length; i++) {
        u32 c = fjs_string_char_at(s, i);
        if (c > 0x7f) {
            return 0;
        }
        buf[i] = (char)c;
    }
    buf[s->length] = 0;
    return 1;
}

JSValue fjs_string_from_number(FjsVM *vm, double d) {
    char buf[40];
    int n = fjs_number_to_string_buffer(d, buf);
    return fjs_string_from_ascii(vm, buf, (u32)n);
}

JSValue fjs_string_from_int32(FjsVM *vm, int i) {
    char buf[16];
    int n = 0;
    u32 u;
    int neg = i < 0;
    if (i == (int)0x80000000) {
        u = 0x80000000u;
    } else {
        u = neg ? (u32)-i : (u32)i;
    }
    do {
        buf[n++] = (char)('0' + u % 10);
        u /= 10;
    } while (u);
    if (neg) buf[n++] = '-';
    {
        int k;
        for (k = 0; k < n / 2; k++) {
            char t = buf[k];
            buf[k] = buf[n - 1 - k];
            buf[n - 1 - k] = t;
        }
    }
    return fjs_string_from_ascii(vm, buf, (u32)n);
}

JSValue fjs_string_from_int64(FjsVM *vm, long long v) {
    if (v >= -2147483648LL && v <= 2147483647LL) {
        return fjs_string_from_int32(vm, (int)v);
    }
    return fjs_string_from_number(vm, (double)v);
}

/* ---- string builder ---- */

void fjs_sb_init(FjsStrBuilder *sb) {
    sb->lat = 0;
    sb->units = 0;
    sb->len = 0;
    sb->cap = 0;
}

void fjs_sb_free(FjsStrBuilder *sb) {
    fjs_pal_free(sb->lat);
    fjs_pal_free(sb->units);
    fjs_sb_init(sb);
}

static int sb_grow(FjsStrBuilder *sb, u32 extra) {
    u32 need = sb->len + extra + 1;
    u32 ncap;
    if (need <= sb->cap) {
        return 1;
    }
    ncap = sb->cap ? sb->cap * 2 : 32;
    while (ncap < need) ncap *= 2;
    if (sb->units) {
        u16 *nu = (u16 *)fjs_pal_realloc(sb->units, (unsigned long)ncap * 2);
        if (nu == 0) return 0;
        sb->units = nu;
    } else {
        u8 *nl = (u8 *)fjs_pal_realloc(sb->lat, ncap);
        if (nl == 0) return 0;
        sb->lat = nl;
    }
    sb->cap = ncap;
    return 1;
}

static int sb_widen(FjsStrBuilder *sb) {
    u16 *nu;
    u32 i;
    if (sb->units) {
        return 1;
    }
    nu = (u16 *)fjs_pal_alloc((unsigned long)(sb->cap ? sb->cap : 32) * 2);
    if (nu == 0) {
        return 0;
    }
    for (i = 0; i < sb->len; i++) nu[i] = sb->lat[i];
    fjs_pal_free(sb->lat);
    sb->lat = 0;
    sb->units = nu;
    if (sb->cap == 0) sb->cap = 32;
    return 1;
}

int fjs_sb_push_unit(FjsStrBuilder *sb, u32 unit) {
    if (unit > 0xff && sb->units == 0) {
        if (!sb_widen(sb)) return 0;
    }
    if (!sb_grow(sb, 1)) return 0;
    if (sb->units) sb->units[sb->len++] = (u16)unit;
    else sb->lat[sb->len++] = (u8)unit;
    return 1;
}

int fjs_sb_push_units(FjsStrBuilder *sb, const u16 *units, u32 n) {
    u32 i;
    for (i = 0; i < n; i++) {
        if (!fjs_sb_push_unit(sb, units[i])) return 0;
    }
    return 1;
}

int fjs_sb_push_ascii(FjsStrBuilder *sb, const char *s, u32 len) {
    u32 i;
    if (!sb_grow(sb, len)) return 0;
    for (i = 0; i < len; i++) {
        if (sb->units) sb->units[sb->len++] = (u8)s[i];
        else sb->lat[sb->len++] = (u8)s[i];
    }
    return 1;
}

int fjs_sb_push_string(FjsVM *vm, FjsStrBuilder *sb, FjsString *s) {
    u32 i;
    flat(vm, s);
    if ((s->cell.flags & STR_UTF16) && sb->units == 0) {
        if (!sb_widen(sb)) return 0;
    }
    if (!sb_grow(sb, s->length)) return 0;
    for (i = 0; i < s->length; i++) {
        if (sb->units) sb->units[sb->len++] = (u16)fjs_string_char_at(s, i);
        else sb->lat[sb->len++] = (u8)fjs_string_char_at(s, i);
    }
    return 1;
}

JSValue fjs_sb_finish(FjsVM *vm, FjsStrBuilder *sb) {
    JSValue r;
    if (sb->units) {
        r = fjs_string_from_utf16(vm, sb->units, sb->len);
    } else if (sb->lat) {
        r = fjs_string_from_latin1(vm, sb->lat, sb->len);
    } else {
        r = fjs_string_from_latin1(vm, 0, 0);
    }
    fjs_sb_free(sb);
    return r;
}

/* ---- keys ---- */

static u32 key_hash_string(FjsVM *vm, JSValue v) {
    return fjs_string_hash(vm, (FjsString *)JS_PTR(v));
}

static u32 key_hash(FjsVM *vm, JSValue v) {
    if (JS_IS_SYMBOL(v)) {
        return ((FjsSymbol *)JS_PTR(v))->hash;
    }
    return key_hash_string(vm, v);
}

/* "0", "1", ... "4294967294": the canonical array index strings. */
static u32 string_array_index(FjsString *s) {
    u32 i, v = 0;
    if (s->length == 0 || s->length > 10) return FJS_KEY_NOT_INDEX;
    for (i = 0; i < s->length; i++) {
        u32 c = fjs_string_char_at(s, i);
        if (c < '0' || c > '9') return FJS_KEY_NOT_INDEX;
        if (i == 0 && c == '0' && s->length > 1) return FJS_KEY_NOT_INDEX;
        v = v * 10 + (c - '0');
    }
    return v <= FJS_MAX_ARRAY_INDEX ? v : FJS_KEY_NOT_INDEX;
}

u32 fjs_key_index(FjsVM *vm, u32 key) {
    if (key == 0 || key > vm->keys.count) return FJS_KEY_NOT_INDEX;
    return vm->keys.elem_index[key - 1];
}

static void key_table_rehash(FjsVM *vm, u32 ncap) {
    u32 *idx = (u32 *)fjs_pal_alloc((unsigned long)ncap * sizeof(u32));
    u32 i;
    if (idx == 0) {
        fjs_pal_abort("fakejs: out of memory in the key table");
    }
    memset(idx, 0, (size_t)ncap * sizeof(u32));
    fjs_pal_free(vm->keys.index);
    vm->keys.index = idx;
    vm->keys.index_mask = ncap - 1;
    for (i = 0; i < vm->keys.count; i++) {
        u32 h = key_hash(vm, vm->keys.keys[i]) & vm->keys.index_mask;
        while (idx[h]) h = (h + 1) & vm->keys.index_mask;
        idx[h] = i + 1;
    }
}

static void key_table_grow(FjsVM *vm) {
    u32 ncap = vm->keys.capacity ? vm->keys.capacity * 2 : 256;
    JSValue *nk = (JSValue *)fjs_pal_realloc(vm->keys.keys, (unsigned long)ncap * sizeof(JSValue));
    u32 *ne = (u32 *)fjs_pal_realloc(vm->keys.elem_index, (unsigned long)ncap * sizeof(u32));
    if (nk == 0 || ne == 0) {
        fjs_pal_abort("fakejs: out of memory in the key table");
    }
    vm->keys.keys = nk;
    vm->keys.elem_index = ne;
    vm->keys.capacity = ncap;
    /* the index table has twice the room of the key array: a lookup probe
     * must always find an empty bucket */
    key_table_rehash(vm, ncap * 2);
}

/* Inserts a value known to be absent. Returns its key id (1-based). */
static u32 key_insert(FjsVM *vm, JSValue v) {
    u32 h;
    if (vm->keys.count >= vm->keys.capacity) {
        key_table_grow(vm);
    }
    vm->keys.keys[vm->keys.count] = v;
    if (JS_IS_STRING(v)) {
        flat(vm, (FjsString *)JS_PTR(v));
        vm->keys.elem_index[vm->keys.count] = string_array_index((FjsString *)JS_PTR(v));
    } else {
        vm->keys.elem_index[vm->keys.count] = FJS_KEY_NOT_INDEX;
    }
    vm->keys.count++;
    h = key_hash(vm, v) & vm->keys.index_mask;
    while (vm->keys.index[h]) h = (h + 1) & vm->keys.index_mask;
    vm->keys.index[h] = vm->keys.count;
    return vm->keys.count;
}

/* Looks up a string by content. */
static u32 key_lookup_string(FjsVM *vm, JSValue v) {
    u32 h;
    if (vm->keys.index == 0) {
        return 0;
    }
    h = key_hash_string(vm, v) & vm->keys.index_mask;
    while (vm->keys.index[h]) {
        u32 id = vm->keys.index[h];
        JSValue k = vm->keys.keys[id - 1];
        if (!JS_IS_SYMBOL(k) && fjs_string_equals(vm, k, v)) {
            return id;
        }
        h = (h + 1) & vm->keys.index_mask;
    }
    return 0;
}

static u32 key_lookup_ascii(FjsVM *vm, const char *s, u32 len) {
    JSValue v = fjs_string_from_ascii(vm, s, len);
    if (v == JS_EMPTY) {
        return 0;
    }
    return key_lookup_string(vm, v);
}

u32 fjs_key_from_string(FjsVM *vm, JSValue v) {
    FjsString *str;
    u32 id;
    if (!JS_IS_STRING(v)) {
        return 0;
    }
    str = (FjsString *)JS_PTR(v);
    if (str->key_id) {
        return str->key_id;
    }
    id = key_lookup_string(vm, v);
    if (id == 0) {
        id = key_insert(vm, v);
    }
    str->key_id = id;
    return id;
}

u32 fjs_key_from_ascii(FjsVM *vm, const char *s, u32 len) {
    u32 id = key_lookup_ascii(vm, s, len);
    JSValue v;
    if (id) {
        return id;
    }
    v = fjs_string_from_ascii(vm, s, len);
    if (v == JS_EMPTY) {
        return 0;
    }
    id = key_insert(vm, v);
    ((FjsString *)JS_PTR(v))->key_id = id;
    return id;
}

u32 fjs_key_from_cstr(FjsVM *vm, const char *s) {
    return fjs_key_from_ascii(vm, s, (u32)strlen(s));
}

u32 fjs_key_from_symbol(FjsVM *vm, FjsSymbol *sym) {
    u32 h;
    if (sym->key_id) {
        return sym->key_id;
    }
    if (vm->keys.index) {
        h = sym->hash & vm->keys.index_mask;
        while (vm->keys.index[h]) {
            if (vm->keys.keys[vm->keys.index[h] - 1] == JS_BOX_PTR(sym)) {
                sym->key_id = vm->keys.index[h];
                return sym->key_id;
            }
            h = (h + 1) & vm->keys.index_mask;
        }
    }
    sym->key_id = key_insert(vm, JS_BOX_PTR(sym));
    return sym->key_id;
}

JSValue fjs_key_value(FjsVM *vm, u32 key) {
    if (key == 0 || key > vm->keys.count) {
        return JS_EMPTY;
    }
    return vm->keys.keys[key - 1];
}

int fjs_key_is_symbol(FjsVM *vm, u32 key) {
    JSValue v = fjs_key_value(vm, key);
    return JS_IS_SYMBOL(v);
}

int fjs_key_is_private(FjsVM *vm, u32 key) {
    JSValue v = fjs_key_value(vm, key);
    return JS_IS_SYMBOL(v) && ((((FjsSymbol *)JS_PTR(v))->flags & SYM_PRIVATE) != 0);
}

int fjs_key_is_ascii(FjsVM *vm, u32 key, const char *ascii) {
    JSValue v = fjs_key_value(vm, key);
    return JS_IS_STRING(v) && fjs_string_equals_cstr(vm, v, ascii);
}

/* Key id of a property key value (string or symbol); throws TypeError for
 * anything else after ToPropertyKey. */
u32 fjs_key_from_value(FjsVM *vm, JSValue v) {
    if (JS_IS_SYMBOL(v)) {
        return fjs_key_from_symbol(vm, (FjsSymbol *)JS_PTR(v));
    }
    if (JS_IS_STRING(v)) {
        return fjs_key_from_string(vm, v);
    }
    return 0;
}

JSValue fjs_string_empty(FjsVM *vm) {
    return fjs_string_from_latin1(vm, 0, 0);
}

char *fjs_string_to_ascii_alloc(FjsVM *vm, JSValue s, u32 *out_len) {
    FjsString *str = (FjsString *)JS_PTR(s);
    char *buf;
    u32 i;
    flat(vm, str);
    buf = (char *)fjs_pal_alloc((unsigned long)str->length + 1);
    if (buf == 0) {
        return 0;
    }
    for (i = 0; i < str->length; i++) {
        u32 c = fjs_string_char_at(str, i);
        if (c > 0x7f) {
            fjs_pal_free(buf);
            return 0;
        }
        buf[i] = (char)c;
    }
    buf[str->length] = 0;
    *out_len = str->length;
    return buf;
}

void fjs_keys_shutdown(FjsVM *vm) {
    fjs_pal_free(vm->keys.keys);
    fjs_pal_free(vm->keys.index);
    fjs_pal_free(vm->keys.elem_index);
    vm->keys.elem_index = 0;
    vm->keys.keys = 0;
    vm->keys.index = 0;
    vm->keys.count = 0;
    vm->keys.capacity = 0;
}

/* The key of the canonical index string of `index`. Small indices are cached
 * because they are needed for every element of arrays turned into key lists. */
u32 fjs_key_from_index(FjsVM *vm, u32 index) {
    char buf[12];
    u32 len = 0, v = index;
    u32 id;
    if (index < 256) {
        id = vm->keys.small_index[index];
        if (id) {
            return id;
        }
    }
    do {
        buf[len++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    {
        u32 i;
        for (i = 0; i < len / 2; i++) {
            char tmp = buf[i];
            buf[i] = buf[len - 1 - i];
            buf[len - 1 - i] = tmp;
        }
    }
    id = fjs_key_from_ascii(vm, buf, len);
    if (index < 256 && id) {
        vm->keys.small_index[index] = id;
    }
    return id;
}

/* A one-code-unit string holding unit `i` of the flat string `s`. */
JSValue fjs_string_char_at_value(FjsVM *vm, FjsString *s, u32 i) {
    u32 c = fjs_string_char_at(s, i);
    u8 lat;
    u16 unit;
    if (c <= 0xff) {
        lat = (u8)c;
        return fjs_string_from_latin1(vm, &lat, 1);
    }
    unit = (u16)c;
    return fjs_string_from_utf16(vm, &unit, 1);
}
