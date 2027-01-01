/* Exact conversions between doubles and decimal strings.
 *
 * Neither snprintf("%.17g") nor strtod() can be used: C libraries do not
 * produce the shortest round-trip form JavaScript requires, and the fakecc
 * runtime's printf/strtod are not correctly rounded for hard inputs.
 * Everything here is plain integer arithmetic.
 *
 * Shortest digits follow Burger & Dybvig (scale the value with its rounding
 * interval, emit digits until the truncated candidate lies inside the
 * interval). Both boundaries are inclusive exactly when the mantissa is
 * even (round-to-nearest-even). When both candidates are acceptable the
 * nearer one wins and ties go to the even digit. Fixed / exponential / precision forms are
 * derived from the exact decimal expansion and rounded half up as
 * ECMA-262 requires. String parsing uses Clinger's fast path and an exact
 * big-integer slow path with round-half-even. */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

#define BIG_LIMBS 128
#define BIG_BITS (BIG_LIMBS * 32)

/* Fixed-capacity unsigned bignum used by all conversions below. Kept as a
 * class with inline methods: this file is one translation unit, so the
 * methods are never duplicated across the fakecc package. */
class FjsBig {
public:
    u32 d[BIG_LIMBS];
    int n;       /* used limbs, no leading zero limbs; 0 means the value 0 */

    void zero() {
        memset(this->d, 0, sizeof this->d);
        this->n = 0;
    }

    void copy_from(FjsBig *o) {
        memcpy(this->d, o->d, sizeof this->d);
        this->n = o->n;
    }

    void set_u64(u64 v) {
        this->zero();
        if (v == 0) return;
        this->d[0] = (u32)v;
        this->d[1] = (u32)(v >> 32);
        this->n = this->d[1] ? 2 : 1;
    }

    int is_zero() { return this->n == 0; }
    int fits_u64() { return this->n <= 2; }

    int bitlen() {
        u32 t;
        int b = 0;
        if (this->n == 0) return 0;
        t = this->d[this->n - 1];
        while (t) {
            b++;
            t >>= 1;
        }
        return (this->n - 1) * 32 + b;
    }

    int get_bit(int bit) {
        int limb = bit >> 5;
        if (limb >= this->n) return 0;
        return (int)(this->d[limb] >> (bit & 31)) & 1;
    }

    void set_bit(int bit) {
        int limb = bit >> 5;
        int i;
        for (i = this->n; i <= limb; i++) {
            this->d[i] = 0;
        }
        if (limb >= this->n) this->n = limb + 1;
        this->d[limb] |= (u32)1 << (bit & 31);
    }

    void trim() {
        while (this->n > 0 && this->d[this->n - 1] == 0) {
            this->n--;
        }
    }

    /* this *= m (m < 2^32). Returns 0 on overflow of BIG_BITS. */
    int mul_small(u32 m) {
        u64 carry = 0;
        int i;
        for (i = 0; i < this->n; i++) {
            u64 p = (u64)this->d[i] * m + carry;
            this->d[i] = (u32)p;
            carry = p >> 32;
        }
        if (carry) {
            if (this->n >= BIG_LIMBS) return 0;
            this->d[this->n++] = (u32)carry;
        }
        return 1;
    }

    int add_small(u32 v) {
        u64 carry = v;
        int i;
        for (i = 0; i < this->n && carry; i++) {
            u64 p = (u64)this->d[i] + carry;
            this->d[i] = (u32)p;
            carry = p >> 32;
        }
        if (carry) {
            if (this->n >= BIG_LIMBS) return 0;
            this->d[this->n++] = (u32)carry;
        }
        return 1;
    }

    /* this <<= bits. Returns 0 on overflow. */
    int shl(int bits) {
        int limbs = bits >> 5;
        int rem = bits & 31;
        int i;
        if (this->n == 0) return 1;
        if (rem == 0) {
            if (this->n + limbs > BIG_LIMBS) return 0;
            for (i = this->n - 1; i >= 0; i--) this->d[i + limbs] = this->d[i];
        } else {
            if (this->n + limbs + 1 > BIG_LIMBS) return 0;
            this->d[this->n + limbs] = 0;   /* the limb above the old top is ORed into */
            for (i = this->n - 1; i >= 0; i--) {
                u32 lo = this->d[i] << rem;
                u32 hi = this->d[i] >> (32 - rem);
                this->d[i + limbs] = lo;
                this->d[i + limbs + 1] |= hi;
            }
            this->n++;
        }
        for (i = 0; i < limbs; i++) this->d[i] = 0;
        this->n += limbs;
        this->trim();
        return 1;
    }

    /* this >>= bits. Returns 1 if any dropped bit was set. */
    int shr_sticky(int bits) {
        int limbs = bits >> 5;
        int rem = bits & 31;
        int i;
        u32 dropped = 0;
        if (limbs > this->n) {
            for (i = 0; i < this->n; i++) dropped |= this->d[i];
            this->n = 0;
            return dropped != 0;
        }
        for (i = 0; i < limbs; i++) dropped |= this->d[i];
        if (rem) dropped |= this->d[limbs] & (((u32)1 << rem) - 1);
        for (i = 0; i < this->n - limbs; i++) {
            u32 lo = this->d[i + limbs] >> rem;
            u32 hi = (rem && i + limbs + 1 < this->n) ? (this->d[i + limbs + 1] << (32 - rem)) : 0;
            this->d[i] = lo | hi;
        }
        for (i = this->n - limbs; i < this->n; i++) this->d[i] = 0;
        this->n -= limbs;
        this->trim();
        return dropped != 0;
    }

    int cmp(FjsBig *b) {
        int i;
        if (this->n != b->n) return this->n < b->n ? -1 : 1;
        for (i = this->n - 1; i >= 0; i--) {
            if (this->d[i] != b->d[i]) {
                return this->d[i] < b->d[i] ? -1 : 1;
            }
        }
        return 0;
    }

    /* this -= b, requires this >= b */
    void sub(FjsBig *b) {
        u64 borrow = 0;
        int i;
        for (i = 0; i < this->n; i++) {
            u64 bi = (i < b->n) ? b->d[i] : 0;
            u64 p = (u64)this->d[i] - bi - borrow;
            this->d[i] = (u32)p;
            borrow = (p >> 32) & 1;
        }
        this->trim();
    }

    /* this = this + b. Returns 0 on overflow. */
    int add(FjsBig *b) {
        u64 carry = 0;
        int i;
        int n = this->n > b->n ? this->n : b->n;
        for (i = 0; i < n; i++) {
            u64 p = (u64)(i < this->n ? this->d[i] : 0) + (i < b->n ? b->d[i] : 0) + carry;
            if (i >= BIG_LIMBS) return 0;
            this->d[i] = (u32)p;
            carry = p >> 32;
        }
        this->n = n;
        if (carry) {
            if (this->n >= BIG_LIMBS) return 0;
            this->d[this->n++] = (u32)carry;
        }
        return 1;
    }

    /* this /= m, returns the remainder */
    u32 div_small(u32 m) {
        u64 rem = 0;
        int i;
        for (i = this->n - 1; i >= 0; i--) {
            u64 cur = (rem << 32) | this->d[i];
            this->d[i] = (u32)(cur / m);
            rem = cur % m;
        }
        this->trim();
        return (u32)rem;
    }

    /* the low 64 bits (meaningful when fits_u64()) */
    u64 to_u64() {
        u64 v = 0;
        int i;
        for (i = (this->n < 2 ? this->n : 2) - 1; i >= 0; i--) {
            v = (v << 32) | this->d[i];
        }
        return v;
    }
};

static const char DIGIT_CHARS[] = "0123456789abcdefghijklmnopqrstuvwxyz";

/* ---- double decomposition ---- */

static double make_inf(int sign) {
    union { double d; u64 u; } c;
    c.u = ((u64)sign << 63) | 0x7ff0000000000000ULL;
    return c.d;
}

static double make_signed_zero(int sign) {
    union { double d; u64 u; } c;
    c.u = (u64)sign << 63;
    return c.d;
}


typedef struct {
    u64 mantissa;   /* 53 bits, not normalized for subnormals */
    int exponent;   /* value = mantissa * 2^exponent */
    int sign;
    int is_zero;
    int is_finite;
} FjsDoubleParts;

static void double_parts(double v, FjsDoubleParts *p) {
    union { double d; u64 u; } c;
    u64 bits;
    int be;
    c.d = v;
    bits = c.u;
    p->sign = (int)(bits >> 63);
    be = (int)((bits >> 52) & 0x7ff);
    if (be == 0x7ff) {
        p->is_finite = 0;
        p->mantissa = 0;
        p->exponent = 0;
        p->is_zero = 0;
        return;
    }
    p->is_finite = 1;
    if (be == 0) {
        p->mantissa = bits & 0xfffffffffffffULL;
        p->exponent = -1074;
    } else {
        p->mantissa = (bits & 0xfffffffffffffULL) | (1ULL << 52);
        p->exponent = be - 1075;
    }
    p->is_zero = p->mantissa == 0;
}

/* R/S = v, v- = (R - Mm)/S, v+ = (R + Mp)/S, all integers. */
static void setup_scaled(const FjsDoubleParts *p, FjsBig *R, FjsBig *S, FjsBig *Mp, FjsBig *Mm) {
    int e = p->exponent;
    int power_of_two = (p->mantissa == (1ULL << 52));
    if (e >= 0) {
        R->set_u64(p->mantissa);
        R->shl(e + 2);
        S->set_u64(4);
        Mp->set_u64(1);          /* 2^(e+1) / 4 = half an ulp */
        Mp->shl(e + 1);
        Mm->set_u64(1);          /* quarter below a power of two */
        Mm->shl(power_of_two ? e : e + 1);
    } else {
        R->set_u64(p->mantissa);
        R->shl(2);
        S->set_u64(1);
        S->shl(-e + 2);
        Mp->set_u64(2);
        Mm->set_u64(power_of_two ? 1 : 2);
    }
}

/* Multiply a, b, c by 10^k (k >= 0) using 10^9 chunks. Returns 0 on overflow. */
static int mul_pow10_multi(FjsBig *a, FjsBig *b, FjsBig *c, int k) {
    while (k >= 9) {
        if (!a->mul_small(1000000000u)) return 0;
        if (b && !b->mul_small(1000000000u)) return 0;
        if (c && !c->mul_small(1000000000u)) return 0;
        k -= 9;
    }
    while (k > 0) {
        if (!a->mul_small(10)) return 0;
        if (b && !b->mul_small(10)) return 0;
        if (c && !c->mul_small(10)) return 0;
        k--;
    }
    return 1;
}

/* Shortest round-trip digits. digits must hold at least 20 bytes.
 * Returns the count; value = d[0].d[1]... * 10^*out_exp10. v must be
 * finite and positive. */
int fjs_dtoa_shortest(double v, char *digits, int *out_exp10) {
    FjsDoubleParts p;
    FjsBig R, S, Mp, Mm, R10, sum;
    int low_incl, high_incl;
    int k = 0;
    int n = 0;
    double_parts(v, &p);
    *out_exp10 = 0;
    if (!p.is_finite || p.is_zero) {
        digits[0] = '0';
        return 1;
    }
    setup_scaled(&p, &R, &S, &Mp, &Mm);
    /* Round-to-nearest-even: a decimal exactly on a midpoint rounds to
     * v only when the mantissa is even, so both boundaries are inclusive
     * for an even mantissa and exclusive for an odd one. */
    low_incl = (p.mantissa & 1) == 0;
    high_incl = low_incl;
    /* Scale so that 0.1 <= R/S < 1 (k = decimal exponent of the value). */
    if (R.cmp(&S) >= 0) {
        int est = (int)(((double)(R.bitlen() - S.bitlen()) + 0.5) * 0.30102999566398114) + 1;
        int chunk;
        if (est < 9) est = 0;
        chunk = est - (est % 9);
        if (!mul_pow10_multi(&S, 0, 0, chunk)) return 0;
        k += chunk;
        while (R.cmp(&S) >= 0) {
            if (!S.mul_small(10)) return 0;
            k++;
        }
        /* maybe one too far: S/10 > R means k too large */
        while (1) {
            FjsBig t;
            t.copy_from(&S);
            u32 rem = t.div_small(10);
            if (rem != 0) break;
            if (R.cmp(&t) >= 0) break;  /* R >= S/10: one step back is valid */
            S.copy_from(&t);
            k--;
        }
    } else {
        int est = (int)(((double)(S.bitlen() - R.bitlen()) + 0.5) * 0.30102999566398114) + 1;
        int chunk;
        if (est < 9) est = 0;
        chunk = est - (est % 9);
        if (!mul_pow10_multi(&R, &Mp, &Mm, chunk)) return 0;
        k -= chunk;
        /* need R*10 >= S (first digit nonzero) */
        R10.copy_from(&R);
        R10.mul_small(10);
        while (R10.cmp(&S) < 0) {
            R.copy_from(&R10);
            Mp.mul_small(10);
            Mm.mul_small(10);
            k--;
            R10.copy_from(&R);
            R10.mul_small(10);
        }
        /* maybe one too small: R >= S (first digit would be 1 with R/S >= 1) */
        while (R.cmp(&S) >= 0) {
            FjsBig t;
            t.copy_from(&R);
            u32 rem = t.div_small(10);
            FjsBig q;
            u32 r2;
            (void)rem;
            R.copy_from(&t);
            q.copy_from(&Mp);
            r2 = q.div_small(10);
            (void)r2;
            Mp.copy_from(&q);
            q.copy_from(&Mm);
            r2 = q.div_small(10);
            (void)r2;
            Mm.copy_from(&q);
            k++;
        }
    }
    /* Digit generation. */
    for (;;) {
        int d = 0;
        int low, high, c1, c2;
        /* The digit is floor(10R/S); scale the margins with R. */
        Mp.mul_small(10);
        Mm.mul_small(10);
        R10.copy_from(&R);
        R10.mul_small(10);
        while (R10.cmp(&S) >= 0) {
            R10.sub(&S);
            d++;
        }
        c1 = R10.cmp(&Mm);
        sum.copy_from(&R10);
        sum.add(&Mp);
        c2 = sum.cmp(&S);
        low = (c1 < 0) || (low_incl && c1 == 0);
        high = (c2 > 0) || (high_incl && c2 == 0);
        if (!low && !high) {
            if (n >= 17) {
                /* Should not happen; emit what we have rounded. */
                digits[n++] = (char)('0' + d);
                break;
            }
            digits[n++] = (char)('0' + d);
            R.copy_from(&R10);
            continue;
        }
        if (low && !high) {
            digits[n++] = (char)('0' + d);
            break;
        }
        if (high && !low) {
            digits[n++] = (char)('0' + d + 1);
            break;
        }
        /* both: pick the nearer candidate, ties to the even digit */
        sum.copy_from(&R10);
        sum.shl(1);
        c1 = sum.cmp(&S);
        if (c1 < 0) {
            digits[n++] = (char)('0' + d);
        } else if (c1 > 0) {
            digits[n++] = (char)('0' + d + 1);
        } else {
            digits[n++] = (char)('0' + ((d & 1) ? d + 1 : d));
        }
        break;
    }
    /* A 9 rounded up carries: 0.8999 -> 0.9, 0.999 -> 0.1 x 10^(k+1). */
    if (n > 0 && digits[n - 1] == '0' + 10) {
        int i = n - 2;
        while (i >= 0 && digits[i] == '9') {
            digits[i] = '0';
            i--;
        }
        if (i < 0) {
            digits[0] = '1';
            n = 1;
            k++;
        } else {
            digits[i]++;
            n--;
            while (n > 1 && digits[n - 1] == '0') n--;
        }
    }
    *out_exp10 = k - 1;   /* value = d[0].d[1]... * 10^(k-1) */
    return n;
}

/* Exact significant digits of |v| in radix (2..36): the first digit is the
 * most significant nonzero one and value = d[0].d[1]... * radix^*out_exp.
 * Returns the count (0 is returned as "0"). Buffer must hold 1100 bytes.
 * v must be finite. */
int fjs_dtoa_radix(double v, int radix, char *digits, int *out_exp) {
    FjsDoubleParts p;
    FjsBig ip, num, den;
    char tmp[1200];
    int n = 0;
    int i;
    int int_digits = 0;
    int lead_zeros = 0;
    double_parts(v, &p);
    *out_exp = 0;
    if (!p.is_finite) {
        digits[0] = '0';
        return 1;
    }
    if (p.is_zero) {
        digits[0] = '0';
        *out_exp = 0;
        return 1;
    }
    ip.zero();
    num.zero();
    den.zero();
    if (p.exponent >= 0) {
        ip.set_u64(p.mantissa);
        ip.shl(p.exponent);
    } else if (p.exponent > -53) {
        ip.set_u64(p.mantissa >> (-p.exponent));
        num.set_u64(p.mantissa & ((1ULL << -p.exponent) - 1));
        den.set_u64(1);
        den.shl(-p.exponent);
    } else {
        num.set_u64(p.mantissa);
        den.set_u64(1);
        den.shl(-p.exponent);
    }
    if (!ip.is_zero()) {
        FjsBig a;
            a.copy_from(&ip);
        while (!a.is_zero()) {
            u32 r = a.div_small((u32)radix);
            tmp[n++] = DIGIT_CHARS[r];
        }
        for (i = 0; i < n / 2; i++) {
            char t = tmp[i];
            tmp[i] = tmp[n - 1 - i];
            tmp[n - 1 - i] = t;
        }
        int_digits = n;
        while (!num.is_zero()) {
            int d = 0;
            num.mul_small((u32)radix);
            while (num.cmp(&den) >= 0) {
                num.sub(&den);
                d++;
            }
            tmp[n++] = DIGIT_CHARS[d];
        }
    } else {
        FjsBig a;
            a.copy_from(&num);
        /* Scale until a/den is in [1, radix): lead_zeros is the number of
         * zero digits after the point before the first significant one. */
        while (a.cmp(&den) < 0) {
            a.mul_small((u32)radix);
            lead_zeros++;
        }
        for (;;) {
            int d = 0;
            while (a.cmp(&den) >= 0) {
                a.sub(&den);
                d++;
            }
            tmp[n++] = DIGIT_CHARS[d];
            if (a.is_zero()) break;
            a.mul_small((u32)radix);
        }
    }
    memcpy(digits, tmp, (size_t)n);
    *out_exp = int_digits > 0 ? int_digits - 1 : -lead_zeros;
    return n;
}

/* Exact decimal significant digits (no trailing zeros), value = d[0].d[1].. * 10^exp. */
static int dtoa_exact(double v, char *digits, int *out_exp) {
    int n = fjs_dtoa_radix(v, 10, digits, out_exp);
    while (n > 1 && digits[n - 1] == '0') {
        n--;
    }
    return n;
}

/* Round the digit string half-up keeping `keep` digits (0 <= keep <= n).
 * Returns the new count: keep, keep + 1 (carry out of the first digit),
 * or 1 when keep == 0 rounds up (digits[0] = '1'). */
static int round_half_up(char *digits, int n, int keep) {
    int i;
    if (keep >= n) return n;
    if (digits[keep] < '5') return keep;
    if (keep == 0) {
        digits[0] = '1';
        return 1;
    }
    i = keep - 1;
    while (i >= 0) {
        if (digits[i] != '9') {
            digits[i]++;
            return keep;
        }
        digits[i] = '0';
        i--;
    }
    /* all nines became zeros: 10^keep */
    for (i = keep; i > 0; i--) digits[i] = digits[i - 1];
    digits[0] = '1';
    return keep + 1;
}

/* Number.prototype.toFixed(f) for |v|: returns the length written to buf
 * (no sign), or -1 if v >= 1e21. */
int fjs_dtoa_fixed(double v, int f, char *buf) {
    char digits[1200];
    int n, exp10, int_len, cut, kept, pos = 0, i;
    n = dtoa_exact(v, digits, &exp10);
    /* digits[j] has place 10^(exp10 - j) */
    int_len = exp10 + 1;
    cut = int_len + f;
    if (cut < 0) {
        /* every digit is below the rounding position and preceded by a
         * zero: rounds to zero */
        cut = 0;
        n = 0;
        kept = 0;
    } else if (cut >= n) {
        kept = n;
    } else {
        kept = round_half_up(digits, n, cut);
        if (kept == 1 && cut == 0) {
            /* rounded up to 1 at place 10^-f */
            exp10 = -f;
            int_len = exp10 + 1;
        } else if (kept == cut + 1) {
            /* carry added a leading digit: everything shifts up one place */
            exp10++;
            int_len++;
        }
    }
    if (f > 0 && int_len <= 0) {
        buf[pos++] = '0';
        buf[pos++] = '.';
        for (i = 0; i < -int_len && pos - 2 < f; i++) buf[pos++] = '0';
        for (i = 0; i < kept && pos - 2 < f; i++) buf[pos++] = digits[i];
        while (pos - 2 < f) buf[pos++] = '0';
        return pos;
    }
    if (int_len <= 0) {
        buf[pos++] = '0';
        return pos;
    }
    for (i = 0; i < int_len; i++) {
        buf[pos++] = i < kept ? digits[i] : '0';
    }
    if (f > 0) {
        buf[pos++] = '.';
        for (i = 0; i < f; i++) {
            int idx = int_len + i;
            buf[pos++] = idx < kept ? digits[idx] : '0';
        }
    }
    return pos;
}

/* Number.prototype.toExponential(f) / toPrecision(p) digits for |v|:
 * keeps `keep` significant digits (rounded half-up, zero padded). Returns
 * the count (== keep, or 1 for zero) and sets *exp10 so that
 * value = d[0].d[1]... * 10^exp10. */
int fjs_dtoa_precision(double v, int keep, char *digits, int *out_exp10) {
    int n = fjs_dtoa_radix(v, 10, digits, out_exp10);
    int i;
    /* digits must hold the exact expansion: up to 767 significant digits. */
    if (n == 1 && digits[0] == '0') {
        *out_exp10 = 0;
        digits[0] = '0';
        for (i = 1; i < keep; i++) digits[i] = '0';
        return keep;
    }
    while (n > 1 && digits[n - 1] == '0') n--;
    if (n < keep) {
        for (i = n; i < keep; i++) digits[i] = '0';
        return keep;
    }
    n = round_half_up(digits, n, keep);
    if (n == keep + 1) {
        /* 9.99 -> 10.0: digits are "1" followed by keep - 1 zeros */
        for (i = 1; i < keep; i++) digits[i] = '0';
        *out_exp10 += 1;
    }
    return keep;
}

/* ====================================================================== */
/* String to double                                                       */
/* ====================================================================== */

/* Round N/D * 2^-s (N, D bignums, D may be 1) to the nearest double. */
static double big_to_double(int sign, FjsBig *N, FjsBig *D, int s, int extra_sticky) {
    FjsBig q, r;
    int bn, bd, b, sticky, round_bit, E;
    u64 m, bits;
    union { double d; u64 u; } c;
    if (N->is_zero()) {
        c.u = (u64)sign << 63;
        return c.d;
    }
    if (D->is_zero()) {
        c.u = ((u64)sign << 63) | 0x7ff0000000000000ULL;
        return c.d;
    }
    bn = N->bitlen();
    bd = D->bitlen();
    if (bn - bd < 56) {
        int sh = 56 - (bn - bd);
        if (!N->shl(sh)) {
            /* N is huge: D must be huge too; fall back to the division */
            sh = 0;
        }
        s += sh;   /* q = N*2^sh/D, so value = q * 2^-(s+sh) */
    }
    if (D->n == 1 && D->d[0] == 1) {
        q.copy_from(N);
        r.zero();
    } else {
        int i;
        int nb = N->bitlen();
        q.zero();
        r.zero();
        for (i = nb - 1; i >= 0; i--) {
            r.shl(1);
            if (N->get_bit(i)) r.add_small(1);
            if (r.cmp(D) >= 0) {
                r.sub(D);
                q.set_bit(i);
            }
        }
    }
    b = q.bitlen();
    if (b == 0) {
        c.u = (u64)sign << 63;
        return c.d;
    }
    while (b < 54) {
        q.shl(1);
        s--;
        b++;
    }
    E = b - 1 - s;   /* unbiased exponent estimate */
    sticky = !r.is_zero() || extra_sticky;
    if (E < -1022) {
        /* subnormal: unit is 2^-1074 */
        int shift = s - 1074;
        if (shift < 0) {
            q.shl(-shift);
            shift = 0;
            round_bit = 0;
        } else if (shift > 0) {
            round_bit = q.get_bit(shift - 1);
            sticky |= q.shr_sticky(shift);
        } else {
            round_bit = 0;
        }
        m = q.to_u64();
        if (round_bit && (sticky || (m & 1))) m++;
        if (m >= (1ULL << 52)) {
            /* smallest normal */
            bits = 1ULL << 52;
        } else {
            bits = m;
        }
        c.u = ((u64)sign << 63) | bits;
        return c.d;
    }
    round_bit = q.get_bit(b - 54);
    sticky |= q.shr_sticky(b - 54);
    m = q.to_u64();    /* 54 bits: 2^53 <= m < 2^54 */
    if (round_bit && (sticky || ((m >> 1) & 1))) m++;
    if (m == (1ULL << 54)) {
        m >>= 1;
        E++;
    }
    if (E > 1023) {
        c.u = ((u64)sign << 63) | 0x7ff0000000000000ULL;
        return c.d;
    }
    bits = ((u64)(E + 1023) << 52) | ((m >> 1) & 0xfffffffffffffULL);
    c.u = ((u64)sign << 63) | bits;
    return c.d;
}

static const u32 POW10_U32[10] = {
    1u, 10u, 100u, 1000u, 10000u, 100000u, 1000000u, 10000000u, 100000000u, 1000000000u
};

static const double POW10_FAST[23] = {
    1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12,
    1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
};

/* Convert significand digits + decimal exponent to a double, correctly
 * rounded. digits: ASCII digits, n > 0, exp10: value = digits * 10^exp10. */
double fjs_digits_to_double(int sign, const char *digits, int n, int exp10) {
    u64 m = 0;
    int i = 0;
    int nd = 0;
    int extra_sticky = 0;
    int e = exp10;
    /* strip leading zeros */
    while (n > 0 && digits[0] == '0') {
        digits++;
        n--;
    }
    if (n == 0) {
        return make_signed_zero(sign);
    }
    /* strip trailing zeros (they only shift the exponent) */
    while (n > 1 && digits[n - 1] == '0') {
        n--;
        e++;
    }
    nd = n;
    if (nd > 800) {
        /* Digits beyond 800 cannot change a correctly rounded result unless
         * they are all zero, which a sticky flag represents exactly. */
        int j;
        for (j = 800; j < nd; j++) {
            if (digits[j] != '0') {
                extra_sticky = 1;
                break;
            }
        }
        nd = 800;
    }
    if (nd <= 15 && !extra_sticky) {
        /* Clinger fast path: m < 2^53 and 10^e exact for |e| <= 22 */
        for (i = 0; i < nd; i++) m = m * 10 + (u64)(digits[i] - '0');
        if (e >= -22 && e <= 22) {
            double d = (double)m;
            if (e >= 0) d *= POW10_FAST[e];
            else d /= POW10_FAST[-e];
            if (sign) d = -d;
            return d;
        }
    }
    {
        FjsBig N, D;
        N.zero();
        D.zero();
        /* N = significand (all digits) */
        i = 0;
        while (i < nd) {
            int chunk = nd - i;
            u32 v = 0;
            if (chunk > 9) chunk = 9;
            {
                int j;
                for (j = 0; j < chunk; j++) v = v * 10 + (u32)(digits[i + j] - '0');
            }
            N.mul_small(POW10_U32[chunk]);
            N.add_small(v);
            i += chunk;
        }
        if (e >= 0) {
            if (e > 400) {
                union { double d; u64 u; } c;
                c.u = ((u64)sign << 63) | 0x7ff0000000000000ULL;
                return c.d;
            }
            mul_pow10_multi(&N, 0, 0, e);
            D.set_u64(1);
            return big_to_double(sign, &N, &D, 0, extra_sticky);
        }
        /* value < 10^(e + nd - 1); below 10^-325 it rounds to zero and the
         * bound also keeps D within BIG_BITS (10^1123 < 2^3730). */
        if (e + nd - 1 < -324) {
            return make_signed_zero(sign);
        }
        D.set_u64(1);
        mul_pow10_multi(&D, 0, 0, -e);
        return big_to_double(sign, &N, &D, 0, extra_sticky);
    }
}

/* ====================================================================== */
/* Number to string per ECMA-262 Number::toString                         */
/* ====================================================================== */

int fjs_is_js_space_ascii(int c) {
    return c == ' ' || c == '\t' || c == 0x0b || c == 0x0c || c == '\n' || c == '\r';
}

static int append_str(char *buf, int pos, const char *s) {
    while (*s) buf[pos++] = *s++;
    return pos;
}

static int append_u32(char *buf, int pos, u32 v) {
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n) buf[pos++] = tmp[--n];
    return pos;
}

/* Number::toString(x, 10) of a finite nonzero |x| into buf; returns length. */
int fjs_number_to_string_abs(double v, char *buf) {
    char digits[32];
    int n, exp10, k, sn, pos = 0, i;
    n = fjs_dtoa_shortest(v, digits, &exp10);
    k = n;
    sn = exp10 + 1;
    if (k <= sn && sn <= 21) {
        for (i = 0; i < n; i++) buf[pos++] = digits[i];
        for (i = 0; i < sn - k; i++) buf[pos++] = '0';
    } else if (0 < sn && sn <= 21) {
        for (i = 0; i < sn; i++) buf[pos++] = digits[i];
        buf[pos++] = '.';
        for (i = sn; i < n; i++) buf[pos++] = digits[i];
    } else if (-6 < sn && sn <= 0) {
        buf[pos++] = '0';
        buf[pos++] = '.';
        for (i = 0; i < -sn; i++) buf[pos++] = '0';
        for (i = 0; i < n; i++) buf[pos++] = digits[i];
    } else {
        int e = sn - 1;
        buf[pos++] = digits[0];
        if (n > 1) {
            buf[pos++] = '.';
            for (i = 1; i < n; i++) buf[pos++] = digits[i];
        }
        buf[pos++] = 'e';
        buf[pos++] = e >= 0 ? '+' : '-';
        pos = append_u32(buf, pos, e >= 0 ? (u32)e : (u32)-e);
    }
    (void)append_str;
    return pos;
}

/* Full Number::toString(10), including sign, NaN, Infinity and -0. */
int fjs_number_to_string_buffer(double v, char *buf) {
    if (v != v) {
        return append_str(buf, 0, "NaN");
    }
    if (v == 0) {
        buf[0] = '0';
        return 1;
    }
    if (v > 1.7976931348623157e308) {
        return append_str(buf, 0, "Infinity");
    }
    if (v < -1.7976931348623157e308) {
        return append_str(buf, 0, "-Infinity");
    }
    if (v < 0) {
        buf[0] = '-';
        return 1 + fjs_number_to_string_abs(-v, buf + 1);
    }
    return fjs_number_to_string_abs(v, buf);
}

/* Number::toString(x, radix) for radix 2..36, finite nonzero |x|. */
int fjs_number_to_radix_abs(double v, int radix, char *buf) {
    char digits[1200];
    int n, exp_r, pos = 0, i;
    n = fjs_dtoa_radix(v, radix, digits, &exp_r);
    if (exp_r >= n - 1) {
        for (i = 0; i < n; i++) buf[pos++] = digits[i];
        for (i = 0; i < exp_r - (n - 1); i++) buf[pos++] = '0';
    } else if (exp_r >= 0) {
        for (i = 0; i <= exp_r; i++) buf[pos++] = digits[i];
        buf[pos++] = '.';
        for (i = exp_r + 1; i < n; i++) buf[pos++] = digits[i];
    } else {
        buf[pos++] = '0';
        buf[pos++] = '.';
        for (i = 0; i < -exp_r - 1; i++) buf[pos++] = '0';
        for (i = 0; i < n; i++) buf[pos++] = digits[i];
    }
    return pos;
}

/* toFixed with sign; returns -2 if v >= 1e21 (caller falls back to
 * toString), -1 if v is not finite. */
int fjs_number_to_fixed(double v, int f, char *buf) {
    int pos = 0;
    int n;
    if (v != v) return append_str(buf, 0, "NaN");
    if (v > 1.7976931348623157e308 || v < -1.7976931348623157e308) return append_str(buf, 0, "Infinity");
    if (v >= 1e21 || v <= -1e21) return -2;
    if (v < 0) {
        buf[pos++] = '-';
        v = -v;
    }
    n = fjs_dtoa_fixed(v, f, buf + pos);
    return pos + n;
}

/* toExponential with exactly f fraction digits; "e" part included. */
int fjs_number_to_exponential(double v, int f, char *buf) {
    char digits[1100];
    int n, exp10, pos = 0, i;
    if (v != v) return append_str(buf, 0, "NaN");
    if (v > 1.7976931348623157e308 || v < -1.7976931348623157e308) return append_str(buf, 0, "Infinity");
    if (v < 0) {
        buf[pos++] = '-';
        v = -v;
    }
    n = fjs_dtoa_precision(v, f + 1, digits, &exp10);
    buf[pos++] = digits[0];
    if (f > 0) {
        buf[pos++] = '.';
        for (i = 1; i < n; i++) buf[pos++] = digits[i];
    }
    buf[pos++] = 'e';
    buf[pos++] = exp10 >= 0 ? '+' : '-';
    pos = append_u32(buf, pos, exp10 >= 0 ? (u32)exp10 : (u32)-exp10);
    return pos;
}

/* toPrecision with p significant digits; returns -2 if v is not finite
 * or p is out of range (caller handles). */
int fjs_number_to_precision(double v, int p, char *buf) {
    char digits[1100];
    int n, exp10, e, pos = 0, i;
    if (v != v) return append_str(buf, 0, "NaN");
    if (v > 1.7976931348623157e308 || v < -1.7976931348623157e308) return append_str(buf, 0, "Infinity");
    if (v < 0) {
        buf[pos++] = '-';
        v = -v;
    }
    n = fjs_dtoa_precision(v, p, digits, &exp10);
    e = exp10;
    if (e < -6 || e >= p) {
        buf[pos++] = digits[0];
        if (p > 1) {
            buf[pos++] = '.';
            for (i = 1; i < n; i++) buf[pos++] = digits[i];
        }
        buf[pos++] = 'e';
        buf[pos++] = e >= 0 ? '+' : '-';
        pos = append_u32(buf, pos, e >= 0 ? (u32)e : (u32)-e);
    } else if (e >= n - 1) {
        for (i = 0; i < n; i++) buf[pos++] = digits[i];
        for (i = 0; i < e - (n - 1); i++) buf[pos++] = '0';
    } else if (e >= 0) {
        for (i = 0; i <= e; i++) buf[pos++] = digits[i];
        buf[pos++] = '.';
        for (i = e + 1; i < n; i++) buf[pos++] = digits[i];
    } else {
        buf[pos++] = '0';
        buf[pos++] = '.';
        for (i = 0; i < -e - 1; i++) buf[pos++] = '0';
        for (i = 0; i < n; i++) buf[pos++] = digits[i];
    }
    return pos;
}

/* ====================================================================== */
/* JS numeric literal grammars                                            */
/* ====================================================================== */

static int hex_value(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Parse digits in a power-of-two radix starting at s[*pi] until the end of
 * the string; returns 1 on success. */
static int parse_radix_integer(const char *s, u32 start, u32 len, int radix, int sign, double *out) {
    FjsBig N;
    u64 m = 0;
    u32 i = start;
    int overflow = 0;
    int any = 0;
    N.zero();
    while (i < len) {
        int d = hex_value((unsigned char)s[i]);
        if (d < 0 || d >= radix) return 0;
        any = 1;
        if (!overflow) {
            if (N.n != 0 || !N.fits_u64()) {
                if (!N.mul_small((u32)radix)) {
                    overflow = 1;
                } else if (!N.add_small((u32)d)) {
                    overflow = 1;
                }
            } else {
                /* still in u64 range? */
                if (m > (0xffffffffffffffffULL - (u64)d) / (u64)radix) {
                    N.set_u64(m);
                    if (!N.mul_small((u32)radix)) overflow = 1;
                    else if (!N.add_small((u32)d)) overflow = 1;
                    m = 0;
                } else {
                    m = m * (u64)radix + (u64)d;
                }
            }
        }
        i++;
    }
    if (!any) return 0;
    if (overflow) {
        *out = make_inf(sign);
        return 1;
    }
    if (N.n != 0) {
        {
            FjsBig one;
            one.set_u64(1);
            *out = big_to_double(sign, &N, &one, 0, 0);
        }
    } else {
        *out = sign ? -(double)m : (double)m;
    }
    return 1;
}

/* ToNumber(string) for an ASCII string: the whole string must be a numeric
 * literal after trimming whitespace. Returns 1 and sets *out, or 0 (NaN). */
int fjs_strtod_ascii(const char *s, u32 len, double *out) {
    u32 i = 0, dstart, dend;
    int sign = 0;
    char digits[1000];
    int nd = 0, exp10 = 0, extra = 0;
    while (i < len && fjs_is_js_space_ascii((unsigned char)s[i])) i++;
    while (len > i && fjs_is_js_space_ascii((unsigned char)s[len - 1])) len--;
    if (i >= len) {
        *out = 0.0;
        return 1;
    }
    if (s[i] == '+' || s[i] == '-') {
        sign = s[i] == '-';
        i++;
    }
    if (len - i == 8 && memcmp(s + i, "Infinity", 8) == 0) {
        *out = make_inf(sign);
        return 1;
    }
    if (len - i > 1 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
        return parse_radix_integer(s, i + 2, len, 16, sign, out);
    }
    if (len - i > 1 && s[i] == '0' && (s[i + 1] == 'o' || s[i + 1] == 'O')) {
        return parse_radix_integer(s, i + 2, len, 8, sign, out);
    }
    if (len - i > 1 && s[i] == '0' && (s[i + 1] == 'b' || s[i + 1] == 'B')) {
        return parse_radix_integer(s, i + 2, len, 2, sign, out);
    }
    /* StrDecimalLiteral */
    dstart = i;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        if (nd == 0 && s[i] == '0') {
            /* leading zero: no digit */
        } else if (nd < 1000) {
            digits[nd++] = s[i];
        } else {
            extra |= s[i] != '0';
        }
        i++;
    }
    if (i < len && s[i] == '.') {
        i++;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            if (nd == 0 && s[i] == '0') {
                /* leading zero after the point: only shifts the exponent */
                exp10--;
            } else if (nd < 1000) {
                digits[nd++] = s[i];
                exp10--;
            } else {
                extra |= s[i] != '0';
            }
            i++;
        }
    }
    dend = i;
    /* at least one digit on one side of the point */
    if (dend == dstart || (dend == dstart + 1 && s[dstart] == '.')) return 0;
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        int esign = 0;
        long ev = 0;
        u32 estart;
        i++;
        if (i < len && (s[i] == '+' || s[i] == '-')) {
            esign = s[i] == '-';
            i++;
        }
        estart = i;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            if (ev < 1000000) ev = ev * 10 + (s[i] - '0');
            i++;
        }
        if (i == estart) return 0;
        exp10 += esign ? -(int)ev : (int)ev;
    }
    if (i != len) return 0;
    {
        FjsBig N, D;
        int j;
        double r;
        /* strip leading zeros of digits */
        j = 0;
        while (j < nd && digits[j] == '0') j++;
        memmove(digits, digits + j, (size_t)(nd - j));
        nd -= j;
        if (nd == 0 && !extra) {
            *out = make_signed_zero(sign);
            return 1;
        }
        if (nd == 0) {
            /* 0.000...001 with >1000 zeros: rounds to 0 */
            *out = make_signed_zero(sign);
            return 1;
        }
        if (extra) {
            /* digits buffer full: treat like a long input */
        }
        (void)N;
        (void)D;
        r = fjs_digits_to_double(sign, digits, nd, exp10);
        if (extra) {
            /* The dropped tail is below 10^(exp10 - nd); it cannot change a
             * correctly rounded result unless the parsed part is exactly a
             * midpoint, which the tail then breaks upward: nudge via the
             * exact slow path. */
            FjsBig Nn, Dd;
            int ok = 1;
            Nn.zero();
            for (j = 0; j < nd && ok; j++) {
                ok = Nn.mul_small(10) && Nn.add_small((u32)(digits[j] - '0'));
            }
            if (ok) {
                if (exp10 >= 0) {
                    if (exp10 > 400) {
                        r = make_inf(sign);
                    } else {
                        mul_pow10_multi(&Nn, 0, 0, exp10);
                        Dd.set_u64(1);
                        r = big_to_double(sign, &Nn, &Dd, 0, 1);
                    }
                } else if (exp10 + nd - 1 < -324) {
                    r = make_signed_zero(sign);
                } else {
                    Dd.set_u64(1);
                    mul_pow10_multi(&Dd, 0, 0, -exp10);
                    r = big_to_double(sign, &Nn, &Dd, 0, 1);
                }
            }
        }
        *out = r;
        return 1;
    }
}

/* parseFloat: longest valid prefix of StrDecimalLiteral. Returns 1 and sets
 * *out and *consumed, or 0 if no valid prefix (NaN). */
int fjs_parse_float_prefix(const char *s, u32 len, double *out, u32 *consumed) {
    u32 i = 0, dstart;
    int sign = 0;
    char digits[1000];
    int nd = 0, exp10 = 0;
    while (i < len && fjs_is_js_space_ascii((unsigned char)s[i])) i++;
    if (i < len && (s[i] == '+' || s[i] == '-')) {
        sign = s[i] == '-';
        i++;
    }
    if (len - i >= 8 && memcmp(s + i, "Infinity", 8) == 0) {
        *out = make_inf(sign);
        *consumed = i + 8;
        return 1;
    }
    dstart = i;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        if (nd < 1000) digits[nd++] = s[i];
        i++;
    }
    if (i < len && s[i] == '.') {
        i++;
        while (i < len && s[i] >= '0' && s[i] <= '9') {
            if (nd < 1000) {
                digits[nd++] = s[i];
                exp10--;
            }
            i++;
        }
    }
    if (i == dstart) return 0;
    *consumed = i;
    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        u32 save = i;
        int esign = 0;
        long ev = 0;
        i++;
        if (i < len && (s[i] == '+' || s[i] == '-')) {
            esign = s[i] == '-';
            i++;
        }
        if (i < len && s[i] >= '0' && s[i] <= '9') {
            while (i < len && s[i] >= '0' && s[i] <= '9') {
                if (ev < 1000000) ev = ev * 10 + (s[i] - '0');
                i++;
            }
            exp10 += esign ? -(int)ev : (int)ev;
            *consumed = i;
        } else {
            i = save;
        }
    }
    *out = fjs_digits_to_double(sign, digits, nd, exp10);
    return 1;
}

/* parseInt(string, radix): returns 1 and sets *out, or 0 (NaN). */
int fjs_parse_int_radix(const char *s, u32 len, int radix, double *out) {
    u32 i = 0;
    int sign = 0, any = 0, overflow = 0;
    u64 m = 0;
    FjsBig N;
    N.zero();
    while (i < len && fjs_is_js_space_ascii((unsigned char)s[i])) i++;
    if (i < len && (s[i] == '+' || s[i] == '-')) {
        sign = s[i] == '-';
        i++;
    }
    if ((radix == 16 || radix == 0) && len - i > 1 && s[i] == '0' && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
        i += 2;
        radix = 16;
    }
    if (radix == 0) radix = 10;
    while (i < len) {
        int d = hex_value((unsigned char)s[i]);
        if (d < 0 || d >= radix) break;
        any = 1;
        if (!overflow) {
            if (N.n != 0) {
                if (!N.mul_small((u32)radix)) overflow = 1;
                else if (!N.add_small((u32)d)) overflow = 1;
            } else if (m > (0xffffffffffffffffULL - (u64)d) / (u64)radix) {
                N.set_u64(m);
                if (!N.mul_small((u32)radix)) overflow = 1;
                else if (!N.add_small((u32)d)) overflow = 1;
            } else {
                m = m * (u64)radix + (u64)d;
            }
        }
        i++;
    }
    if (!any) return 0;
    if (overflow) {
        *out = make_inf(sign);
        return 1;
    }
    if (N.n != 0) {
        FjsBig one;
        one.set_u64(1);
        *out = big_to_double(sign, &N, &one, 0, 0);
    } else {
        *out = sign ? -(double)m : (double)m;
    }
    return 1;
}
