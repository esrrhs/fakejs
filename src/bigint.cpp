/* BigInt values: sign-magnitude with 32-bit digits stored in u64 slots,
 * little endian, without leading zero digits (zero has no digits). */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>
#include <math.h>

#define BIG_DATA FJS_OFFSETOF(FjsBigInt, limbs)
#define BIG_BASE 4294967296.0

static FjsBigInt *big_alloc(FjsVM *vm, u32 n) {
    FjsBigInt *b = (FjsBigInt *)fjs_gc_alloc(vm, FJS_T_BIGINT, BIG_DATA + n * (u32)sizeof(u64));
    if (b == 0) {
        fjs_vm_raise_oom(vm);
        return 0;
    }
    b->n_limbs = n;
    return b;
}

static FjsBigInt *big_trim(FjsBigInt *b) {
    while (b->n_limbs && b->limbs[b->n_limbs - 1] == 0) {
        b->n_limbs--;
    }
    if (b->n_limbs == 0) {
        b->sign = 0;
    }
    return b;
}

/* Magnitude comparison: -1, 0, 1. */
static int mag_cmp(FjsBigInt *a, FjsBigInt *b) {
    u32 i;
    if (a->n_limbs != b->n_limbs) {
        return a->n_limbs < b->n_limbs ? -1 : 1;
    }
    for (i = a->n_limbs; i-- > 0;) {
        if (a->limbs[i] != b->limbs[i]) {
            return a->limbs[i] < b->limbs[i] ? -1 : 1;
        }
    }
    return 0;
}

static JSValue big_make(FjsVM *vm, FjsBigInt *b) {
    (void)vm;
    return JS_BOX_PTR(big_trim(b));
}

JSValue fjs_bigint_from_u64(FjsVM *vm, u64 v) {
    FjsBigInt *b = big_alloc(vm, 2);
    if (b == 0) {
        return JS_EMPTY;
    }
    b->limbs[0] = v & 0xffffffffu;
    b->limbs[1] = v >> 32;
    b->sign = 0;
    return big_make(vm, b);
}

JSValue fjs_bigint_from_i64(FjsVM *vm, long long v) {
    FjsBigInt *b = big_alloc(vm, 2);
    u64 mag;
    if (b == 0) {
        return JS_EMPTY;
    }
    if (v < 0) {
        b->sign = 1;
        mag = (u64)(-(v + 1)) + 1;
    } else {
        b->sign = 0;
        mag = (u64)v;
    }
    b->limbs[0] = mag & 0xffffffffu;
    b->limbs[1] = mag >> 32;
    return big_make(vm, b);
}

/* Number to BigInt: the number must be finite and integral. */
JSValue fjs_bigint_from_double(FjsVM *vm, double d) {
    int e;
    double m;
    u64 mant;
    u32 shift, n, i;
    FjsBigInt *b;
    if (!(d == d && d - d == 0.0)) {
        fjs_throw_range_error(vm, "The number cannot be converted to a BigInt because it is not an integer");
        return JS_EXC;
    }
    if (d < 0.0) {
        JSValue r = fjs_bigint_from_double(vm, -d);
        if (JS_IS_BIGINT(r)) {
            ((FjsBigInt *)JS_PTR(r))->sign = ((FjsBigInt *)JS_PTR(r))->n_limbs ? 1 : 0;
        }
        return r;
    }
    if (d < 9007199254740992.0) {
        if (d != (double)(unsigned long long)d) {
            fjs_throw_range_error(vm, "The number cannot be converted to a BigInt because it is not an integer");
            return JS_EXC;
        }
        return fjs_bigint_from_u64(vm, (u64)d);
    }
    /* d = m * 2^e with m in [0.5, 1): integral, so the low e - 53 bits are zero */
    m = frexp(d, &e);
    mant = (u64)(m * 9007199254740992.0);
    shift = (u32)(e - 53);
    n = 2 + (shift + 31) / 32;
    b = big_alloc(vm, n);
    if (b == 0) {
        return JS_EMPTY;
    }
    b->limbs[0] = mant & 0xffffffffu;
    b->limbs[1] = mant >> 32;
    for (i = 0; i < 2; i++) {
        u64 digit = b->limbs[i];
        u32 idx = i + shift / 32;
        u32 off = shift % 32;
        b->limbs[i] = 0;
        if (off == 0) {
            b->limbs[idx] |= digit;
        } else {
            b->limbs[idx] |= digit << off;
            if (idx + 1 < n) {
                b->limbs[idx + 1] |= digit >> (32 - off);
            }
        }
    }
    b->sign = 0;
    return big_make(vm, b);
}

int fjs_bigint_is_zero(JSValue v) {
    return ((FjsBigInt *)JS_PTR(v))->n_limbs == 0;
}

int fjs_bigint_equals(JSValue a, JSValue b) {
    FjsBigInt *x = (FjsBigInt *)JS_PTR(a);
    FjsBigInt *y = (FjsBigInt *)JS_PTR(b);
    return x->sign == y->sign && mag_cmp(x, y) == 0;
}

int fjs_bigint_compare(JSValue a, JSValue b) {
    FjsBigInt *x = (FjsBigInt *)JS_PTR(a);
    FjsBigInt *y = (FjsBigInt *)JS_PTR(b);
    int c;
    if (x->n_limbs == 0 && y->n_limbs == 0) {
        return 0;
    }
    if (x->sign != y->sign) {
        return x->sign ? -1 : 1;
    }
    c = mag_cmp(x, y);
    return x->sign ? -c : c;
}

/* Number(bigint): exact for small magnitudes; larger ones go through the
 * decimal text and the correctly rounded parser. */
double fjs_bigint_to_number(FjsVM *vm, JSValue v) {
    FjsBigInt *b = (FjsBigInt *)JS_PTR(v);
    double r = 0.0;
    JSValue text;
    u32 len;
    char *utf8;
    if (b->n_limbs == 0) {
        return 0.0;
    }
    if (b->n_limbs <= 2) {
        u64 mag = b->limbs[0] | (b->limbs[1] << 32);
        if (mag <= 9007199254740991ULL) {
            return b->sign ? -(double)mag : (double)mag;
        }
    }
    text = fjs_bigint_to_string(vm, v, 10);
    if (!JS_IS_STRING(text)) {
        fjs_vm_clear_exception(vm);
        return fjs_unbox_double(JS_NAN);
    }
    utf8 = fjs_string_to_utf8(vm, text, &len);
    if (utf8 == 0 || !fjs_strtod_ascii(utf8, len, &r)) {
        r = fjs_unbox_double(JS_NAN);
    }
    fjs_pal_free(utf8);
    return r;
}

int fjs_bigint_fits_i64(JSValue v, long long *out) {
    FjsBigInt *b = (FjsBigInt *)JS_PTR(v);
    u64 mag;
    if (b->n_limbs > 2) {
        return 0;
    }
    mag = (b->n_limbs > 0 ? b->limbs[0] : 0) | (b->n_limbs > 1 ? (b->limbs[1] << 32) : 0);
    if (b->sign) {
        if (mag > 9223372036854775808ULL) {
            return 0;
        }
        *out = mag == 9223372036854775808ULL ? (-0x7fffffffffffffffLL - 1) : -(long long)mag;
    } else {
        if (mag > 9223372036854775807ULL) {
            return 0;
        }
        *out = (long long)mag;
    }
    return 1;
}

static const char radix_digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";

/* BigInt::toString: repeatedly divides by the largest power of the radix
 * below 2^32. */
JSValue fjs_bigint_to_string(FjsVM *vm, JSValue v, int radix) {
    FjsBigInt *b = (FjsBigInt *)JS_PTR(v);
    u32 chunk = 1, per = 0;
    char *buf;
    u32 cap, pos;
    JSValue r = JS_EMPTY;
    FjsStrBuilder sb;
    u32 i;
    if (radix < 2 || radix > 36) {
        radix = 10;
    }
    while ((u64)chunk * (u64)radix < BIG_BASE) {
        chunk *= (u32)radix;
        per++;
    }
    cap = b->n_limbs * 11 + per + 3;
    buf = (char *)fjs_pal_alloc(cap);
    if (buf == 0) {
        fjs_vm_raise_oom(vm);
        return JS_EMPTY;
    }
    pos = cap;
    if (b->n_limbs == 0) {
        buf[--pos] = '0';
    } else {
        /* work on a copy: the digits are consumed by the division */
        u64 *digits = (u64 *)fjs_pal_alloc((unsigned long)b->n_limbs * sizeof(u64));
        u32 n = b->n_limbs;
        if (digits == 0) {
            fjs_pal_free(buf);
            fjs_vm_raise_oom(vm);
            return JS_EMPTY;
        }
        memcpy(digits, b->limbs, (size_t)n * sizeof(u64));
        while (n) {
            u64 rem = 0;
            u32 k;
            for (i = n; i-- > 0;) {
                u64 cur = (rem << 32) | (digits[i] & 0xffffffffu);
                digits[i] = cur / chunk;
                rem = cur % chunk;
            }
            for (k = 0; k < per; k++) {
                buf[--pos] = radix_digits[rem % (u32)radix];
                rem /= (u32)radix;
            }
            while (n && digits[n - 1] == 0) {
                n--;
            }
        }
        while (pos + 1 < cap && buf[pos] == '0') {
            pos++;
        }
        fjs_pal_free(digits);
    }
    fjs_sb_init(&sb);
    if (b->sign && !fjs_sb_push_ascii(&sb, "-", 1)) {
        fjs_sb_free(&sb);
        fjs_pal_free(buf);
        fjs_vm_raise_oom(vm);
        return JS_EMPTY;
    }
    if (!fjs_sb_push_ascii(&sb, buf + pos, cap - pos)) {
        fjs_sb_free(&sb);
        fjs_pal_free(buf);
        fjs_vm_raise_oom(vm);
        return JS_EMPTY;
    }
    fjs_pal_free(buf);
    r = fjs_sb_finish(vm, &sb);
    if (r == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
    }
    return r;
}

static int digit_value(u32 c) {
    if (c >= '0' && c <= '9') return (int)(c - '0');
    if (c >= 'a' && c <= 'z') return (int)(c - 'a') + 10;
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A') + 10;
    return 99;
}

/* StringToBigInt. JS_UNDEF when the text is not a BigInt literal. */
JSValue fjs_bigint_from_string(FjsVM *vm, FjsString *s, int radix) {
    u32 i = 0, end, n_digits = 0;
    u32 sign = 0;
    FjsBigInt *b;
    u32 k, cap;
    u64 *digits;
    int r = radix;
    fjs_string_flatten(vm, s);
    end = s->length;
    while (i < end && fjs_is_js_space(fjs_string_char_at(s, i))) i++;
    while (end > i && fjs_is_js_space(fjs_string_char_at(s, end - 1))) end--;
    if (i < end && (fjs_string_char_at(s, i) == '+' || fjs_string_char_at(s, i) == '-')) {
        sign = fjs_string_char_at(s, i) == '-';
        i++;
    }
    if (i < end && fjs_string_char_at(s, i) == '0' && i + 1 < end
        && fjs_string_char_at(s, i + 1) != 'n') {
        u32 p = fjs_string_char_at(s, i + 1);
        if ((p == 'x' || p == 'X') && (radix == 16 || radix == 0)) {
            r = 16;
            i += 2;
        } else if ((p == 'o' || p == 'O') && (radix == 8 || radix == 0)) {
            r = 8;
            i += 2;
        } else if ((p == 'b' || p == 'B') && (radix == 2 || radix == 0)) {
            r = 2;
            i += 2;
        }
    }
    if (r == 0) {
        r = 10;
    }
    if (i >= end) {
        return JS_UNDEF;
    }
    for (k = i; k < end; k++) {
        if (digit_value(fjs_string_char_at(s, k)) >= r) {
            return JS_UNDEF;
        }
        n_digits++;
    }
    /* enough digits for every input digit in radix 10 (the worst case) */
    cap = (u32)(((u64)n_digits * 4u + 31u) / 32u) + 2;
    b = big_alloc(vm, cap);
    if (b == 0) {
        return JS_EMPTY;
    }
    digits = b->limbs;
    {
        u32 n = 0;   /* digits in use */
        for (k = i; k < end; k++) {
            u64 carry = (u64)digit_value(fjs_string_char_at(s, k));
            u32 j;
            for (j = 0; j < n; j++) {
                carry += digits[j] * (u64)r;
                digits[j] = carry & 0xffffffffu;
                carry >>= 32;
            }
            while (carry) {
                digits[n++] = carry & 0xffffffffu;
                carry >>= 32;
            }
        }
        b->n_limbs = n;
    }
    b->sign = sign;
    return big_make(vm, b);
}
