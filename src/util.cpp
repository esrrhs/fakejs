/* Small utilities shared by the engine: hashing, PRNG, UTF-8, formatting. */
#include "fakejs_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stddef.h>

int fjs_streq(const char *a, const char *b) {
    unsigned long i = 0;
    if (a == 0 || b == 0) {
        return 0;
    }
    while (a[i] != 0 && b[i] != 0) {
        if (a[i] != b[i]) {
            return 0;
        }
        i = i + 1;
    }
    return a[i] == b[i];
}

u32 fjs_hash_bytes(const void *data, u32 len) {
    const unsigned char *p = (const unsigned char *)data;
    u32 h = 2166136261u;
    u32 i;
    for (i = 0; i < len; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}

u32 fjs_hash_cstr(const char *s) {
    u32 h = 2166136261u;
    while (*s) {
        h ^= (unsigned char)*s++;
        h *= 16777619u;
    }
    return h;
}

u32 fjs_hash_mix(u32 h, u32 v) {
    h ^= v;
    h *= 16777619u;
    return h ^ (h >> 15);
}

u64 fjs_random_u64(FjsVM *vm) {
    u64 x = vm->random_state;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    vm->random_state = x;
    return x * 2685821657736338717ULL;
}

u32 fjs_round_up_pow2(u32 v) {
    v = v - 1;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1;
}

int fjs_popcount64(u64 v) {
    int n = 0;
    while (v != 0) {
        v &= v - 1;
        n++;
    }
    return n;
}

int fjs_ctz64(u64 v) {
    int n = 0;
    if (v == 0) {
        return 64;
    }
    if ((v & 0xffffffffULL) == 0) {
        n += 32;
        v >>= 32;
    }
    if ((v & 0xffffULL) == 0) {
        n += 16;
        v >>= 16;
    }
    if ((v & 0xffULL) == 0) {
        n += 8;
        v >>= 8;
    }
    if ((v & 0xfULL) == 0) {
        n += 4;
        v >>= 4;
    }
    if ((v & 0x3ULL) == 0) {
        n += 2;
        v >>= 2;
    }
    if ((v & 0x1ULL) == 0) {
        n += 1;
    }
    return n;
}

char *fjs_sprintf_dup(const char *fmt, ...) {
    va_list ap;
    int n;
    char *buf;
    char probe[1];
    va_start(ap, fmt);
    n = vsnprintf(probe, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return 0;
    }
    buf = (char *)fjs_pal_alloc((unsigned long)n + 1);
    if (buf == 0) {
        return 0;
    }
    va_start(ap, fmt);
    vsnprintf(buf, (size_t)n + 1, fmt, ap);
    va_end(ap);
    return buf;
}

int fjs_utf8_encode(u32 cp, u8 *out) {
    if (cp < 0x80) {
        out[0] = (u8)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (u8)(0xc0 | (cp >> 6));
        out[1] = (u8)(0x80 | (cp & 0x3f));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (u8)(0xe0 | (cp >> 12));
        out[1] = (u8)(0x80 | ((cp >> 6) & 0x3f));
        out[2] = (u8)(0x80 | (cp & 0x3f));
        return 3;
    }
    if (cp < 0x110000) {
        out[0] = (u8)(0xf0 | (cp >> 18));
        out[1] = (u8)(0x80 | ((cp >> 12) & 0x3f));
        out[2] = (u8)(0x80 | ((cp >> 6) & 0x3f));
        out[3] = (u8)(0x80 | (cp & 0x3f));
        return 4;
    }
    out[0] = 0xef;
    out[1] = 0xbf;
    out[2] = 0xbd;
    return 3;
}

u32 fjs_utf8_length(u32 cp) {
    if (cp < 0x80) return 1;
    if (cp < 0x800) return 2;
    if (cp < 0x10000) return 3;
    return 4;
}

/* Decodes one code point starting at *pos. Returns 1 on success and stores
 * the code point, 0 on malformed input (stores 0xfffd, advances by one
 * byte). surrogates are rejected like the WHATWG decoder. */
int fjs_utf8_decode(const u8 *s, u32 len, u32 *pos, u32 *out_cp) {
    u32 i = *pos;
    u8 c;
    u32 cp;
    u32 extra;
    u32 min;
    u32 j;
    *out_cp = 0xfffd;
    if (i >= len) {
        return 0;
    }
    c = s[i];
    if (c < 0x80) {
        *pos = i + 1;
        *out_cp = c;
        return 1;
    }
    if (c >= 0xc2 && c <= 0xdf) {
        extra = 1;
        cp = c & 0x1f;
        min = 0x80;
    } else if (c >= 0xe0 && c <= 0xef) {
        extra = 2;
        cp = c & 0x0f;
        min = 0x800;
    } else if (c >= 0xf0 && c <= 0xf4) {
        extra = 3;
        cp = c & 0x07;
        min = 0x10000;
    } else {
        *pos = i + 1;
        return 0;
    }
    if (i + extra >= len + 1) {
        *pos = len;
        return 0;
    }
    for (j = 1; j <= extra; j++) {
        u8 cc = s[i + j];
        if ((cc & 0xc0) != 0x80) {
            *pos = i + 1;
            return 0;
        }
        cp = (cp << 6) | (cc & 0x3f);
    }
    if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) {
        *pos = i + 1;
        return 0;
    }
    *pos = i + extra + 1;
    *out_cp = cp;
    return 1;
}

/* In-place ascending sort (Heapsort: no recursion, no allocation). */
void fjs_sort_u32(u32 *values, u32 count) {
    u32 start, end;
    if (count < 2) {
        return;
    }
    start = count / 2;
    end = count;
    for (;;) {
        u32 root, child;
        if (start > 0) {
            start--;
        } else {
            if (--end == 0) {
                return;
            }
            {
                u32 tmp = values[0];
                values[0] = values[end];
                values[end] = tmp;
            }
        }
        root = start;
        while ((child = root * 2 + 1) < end) {
            if (child + 1 < end && values[child + 1] > values[child]) {
                child++;
            }
            if (values[child] > values[root]) {
                u32 tmp = values[root];
                values[root] = values[child];
                values[child] = tmp;
                root = child;
            } else {
                break;
            }
        }
    }
}
