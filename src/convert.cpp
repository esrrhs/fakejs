/* Abstract operations: conversions between types, typeof, and the equality
 * relations of the specification. Conversions that may run user code
 * (ToPrimitive through valueOf/toString/@@toPrimitive) return JS_EXC after a
 * throw; the pure ones never fail. */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>
#include <math.h>

/* ---- number values ---- */

JSValue fjs_number_from_double(double d) {
    if (d == 0.0) {
        return fjs_box_double(d);   /* keeps -0 */
    }
    if (d >= -2147483648.0 && d <= 2147483647.0 && d == (double)(int)d) {
        return JS_FROM_INT((int)d);
    }
    return fjs_box_double(d);
}

JSValue fjs_number_from_u32(u32 v) {
    if (v <= 0x7fffffffu) {
        return JS_FROM_INT((int)v);
    }
    return fjs_box_double((double)v);
}

JSValue fjs_number_from_i64(long long v) {
    if (v >= -2147483648LL && v <= 2147483647LL) {
        return JS_FROM_INT((int)v);
    }
    return fjs_box_double((double)v);
}

JSValue fjs_number_from_u64(u64 v) {
    if (v <= 0x7fffffffULL) {
        return JS_FROM_INT((int)v);
    }
    return fjs_box_double((double)v);
}

static double value_number(JSValue v) {
    return JS_IS_NUM(v) ? fjs_unbox_double(v) : 0.0;
}

/* ---- predicates ---- */

int fjs_to_boolean(JSValue v) {
    if (JS_IS_UNDEF(v) || JS_IS_NULL(v) || JS_IS_FALSE(v)) {
        return 0;
    }
    if (JS_IS_TRUE(v)) {
        return 1;
    }
    if (JS_IS_NUM(v)) {
        double d = fjs_unbox_double(v);
        return d != 0.0 && d == d;
    }
    if (JS_IS_STRING(v)) {
        return ((FjsString *)JS_PTR(v))->length != 0;
    }
    if (JS_IS_BIGINT(v)) {
        return !fjs_bigint_is_zero(v);
    }
    return 1;
}

int fjs_is_callable(JSValue v) {
    return JS_IS_OBJECT(v) && (FJS_OBJ(v)->flags & OBJ_CALLABLE) != 0;
}

int fjs_is_constructor(JSValue v) {
    return JS_IS_OBJECT(v) && (FJS_OBJ(v)->flags & OBJ_CONSTRUCTOR) != 0;
}

const char *fjs_typeof(JSValue v) {
    if (JS_IS_UNDEF(v)) return "undefined";
    if (JS_IS_BOOL(v)) return "boolean";
    if (JS_IS_NUM(v)) return "number";
    if (JS_IS_STRING(v)) return "string";
    if (JS_IS_SYMBOL(v)) return "symbol";
    if (JS_IS_BIGINT(v)) return "bigint";
    if (JS_IS_OBJECT(v)) {
        return (FJS_OBJ(v)->flags & OBJ_CALLABLE) ? "function" : "object";
    }
    return "undefined";
}

/* ---- equality ---- */

int fjs_strict_equals(JSValue a, JSValue b) {
    if (JS_IS_NUM(a)) {
        return JS_IS_NUM(b) && value_number(a) == value_number(b);
    }
    if (JS_IS_BIGINT(a) || JS_IS_BIGINT(b)) {
        return JS_IS_BIGINT(a) && JS_IS_BIGINT(b) && fjs_bigint_equals(a, b);
    }
    return a == b;
}

int fjs_same_value(JSValue a, JSValue b) {
    double x, y;
    if (!JS_IS_NUM(a) || !JS_IS_NUM(b)) {
        return fjs_strict_equals(a, b);
    }
    x = value_number(a);
    y = value_number(b);
    if (x != y) {
        return x != x && y != y;   /* NaN is NaN */
    }
    return 1.0 / x == 1.0 / y;     /* +0 and -0 differ */
}

int fjs_same_value_zero(JSValue a, JSValue b) {
    double x, y;
    if (!JS_IS_NUM(a) || !JS_IS_NUM(b)) {
        return fjs_strict_equals(a, b);
    }
    x = value_number(a);
    y = value_number(b);
    return x == y || (x != x && y != y);
}

/* ---- ToPrimitive ---- */

static JSValue ordinary_to_primitive(FjsVM *vm, JSValue v, int hint_string) {
    u32 names[2];
    u32 i;
    names[0] = hint_string ? vm->wk[FJS_WK_to_string] : vm->wk[FJS_WK_value_of];
    names[1] = hint_string ? vm->wk[FJS_WK_value_of] : vm->wk[FJS_WK_to_string];
    for (i = 0; i < 2; i++) {
        JSValue method = fjs_get_value(vm, v, names[i]);
        if (method == JS_EXC) {
            return JS_EXC;
        }
        if (fjs_is_callable(method)) {
            JSValue result = fjs_callv(vm, method, v, 0, 0);
            if (result == JS_EXC) {
                return JS_EXC;
            }
            if (!JS_IS_OBJECT(result)) {
                return result;
            }
        }
    }
    fjs_throw_type_error(vm, "Cannot convert object to primitive value");
    return JS_EXC;
}

JSValue fjs_to_primitive(FjsVM *vm, JSValue v, int hint) {
    JSValue exotic;
    JSValue result;
    JSValue hint_arg;
    if (!JS_IS_OBJECT(v)) {
        return v;
    }
    exotic = fjs_get_value(vm, v, FJS_SYM_KEY(vm, sym_to_primitive));
    if (exotic == JS_EXC) {
        return JS_EXC;
    }
    if (exotic != JS_UNDEF) {
        if (!fjs_is_callable(exotic)) {
            fjs_throw_type_error(vm, "Symbol.toPrimitive is not a function");
            return JS_EXC;
        }
        hint_arg = fjs_string_from_ascii(vm, hint == 's' ? "string" : hint == 'n' ? "number" : "default",
                                         hint == 's' ? 6 : hint == 'n' ? 6 : 7);
        if (hint_arg == JS_EMPTY) {
            fjs_vm_raise_oom(vm);
            return JS_EXC;
        }
        result = fjs_callv(vm, exotic, v, 1, &hint_arg);
        if (result == JS_EXC) {
            return JS_EXC;
        }
        if (JS_IS_OBJECT(result)) {
            fjs_throw_type_error(vm, "Cannot convert object to primitive value");
            return JS_EXC;
        }
        return result;
    }
    return ordinary_to_primitive(vm, v, hint == 's');
}

/* ---- ToNumber ---- */

double fjs_string_to_number(FjsVM *vm, FjsString *s) {
    u32 start = 0, end, i;
    char *buf;
    double d;
    fjs_string_flatten(vm, s);
    end = s->length;
    while (start < end && fjs_is_js_space(fjs_string_char_at(s, start))) {
        start++;
    }
    while (end > start && fjs_is_js_space(fjs_string_char_at(s, end - 1))) {
        end--;
    }
    if (end == start) {
        return 0.0;
    }
    for (i = start; i < end; i++) {
        if (fjs_string_char_at(s, i) > 0x7f) {
            return fjs_unbox_double(JS_NAN);
        }
    }
    buf = (char *)fjs_pal_alloc(end - start);
    if (buf == 0) {
        fjs_vm_raise_oom(vm);
        return fjs_unbox_double(JS_NAN);
    }
    for (i = start; i < end; i++) {
        buf[i - start] = (char)fjs_string_char_at(s, i);
    }
    if (!fjs_strtod_ascii(buf, end - start, &d)) {
        d = fjs_unbox_double(JS_NAN);
    }
    fjs_pal_free(buf);
    return d;
}

int fjs_is_js_space(u32 c) {
    return c == 0x09 || c == 0x0a || c == 0x0b || c == 0x0c || c == 0x0d || c == 0x20 || c == 0xa0
        || c == 0x1680 || (c >= 0x2000 && c <= 0x200a) || c == 0x2028 || c == 0x2029 || c == 0x202f
        || c == 0x205f || c == 0x3000 || c == 0xfeff;
}

JSValue fjs_to_num(FjsVM *vm, JSValue v) {
    JSValue prim;
    if (JS_IS_NUM(v)) {
        return v;
    }
    if (JS_IS_UNDEF(v)) {
        return JS_NAN;
    }
    if (JS_IS_NULL(v)) {
        return JS_FROM_INT(0);
    }
    if (JS_IS_BOOL(v)) {
        return JS_FROM_INT(v == JS_TRUE ? 1 : 0);
    }
    if (JS_IS_STRING(v)) {
        return fjs_number_from_double(fjs_string_to_number(vm, (FjsString *)JS_PTR(v)));
    }
    if (JS_IS_BIGINT(v)) {
        fjs_throw_type_error(vm, "Cannot convert a BigInt value to a number");
        return JS_EXC;
    }
    if (JS_IS_SYMBOL(v)) {
        fjs_throw_type_error(vm, "Cannot convert a Symbol value to a number");
        return JS_EXC;
    }
    prim = fjs_to_primitive(vm, v, 'n');
    if (prim == JS_EXC) {
        return JS_EXC;
    }
    return fjs_to_num(vm, prim);
}

JSValue fjs_to_numeric(FjsVM *vm, JSValue v) {
    JSValue prim = fjs_to_primitive(vm, v, 'n');
    if (prim == JS_EXC) {
        return JS_EXC;
    }
    if (JS_IS_BIGINT(prim)) {
        return prim;
    }
    return fjs_to_num(vm, prim);
}

JSValue fjs_to_i32(FjsVM *vm, JSValue v) {
    JSValue n = fjs_to_num(vm, v);
    if (n == JS_EXC) {
        return n;
    }
    return JS_FROM_INT(fjs_int32_from_double(fjs_unbox_double(n)));
}

JSValue fjs_to_u32(FjsVM *vm, JSValue v) {
    JSValue n = fjs_to_num(vm, v);
    if (n == JS_EXC) {
        return n;
    }
    return fjs_number_from_u32(fjs_uint32_from_double(fjs_unbox_double(n)));
}

/* ToIntegerOrInfinity: NaN becomes 0, otherwise truncated toward zero. */
int fjs_to_integer_or_inf(FjsVM *vm, JSValue v, double *out) {
    JSValue n = fjs_to_num(vm, v);
    double d;
    if (n == JS_EXC) {
        return FJS_EXCEPTION;
    }
    d = fjs_unbox_double(n);
    if (d != d || d == 0.0) {
        d = 0.0;
    } else if (d < 0.0 && d > -1.0) {
        d = -0.0;
    } else if (d >= -9007199254740992.0 && d <= 9007199254740992.0) {
        d = (double)(long long)d;
    }
    *out = d;
    return FJS_OK;
}

int fjs_to_length(FjsVM *vm, JSValue v, u64 *out) {
    double d;
    if (fjs_to_integer_or_inf(vm, v, &d) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (d <= 0.0) {
        *out = 0;
    } else if (!(d < 9007199254740991.0)) {
        *out = 9007199254740991ULL;
    } else {
        *out = (u64)d;
    }
    return FJS_OK;
}

int fjs_to_index(FjsVM *vm, JSValue v, u64 *out) {
    double d;
    if (fjs_to_integer_or_inf(vm, v, &d) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (!(d >= 0.0 && d < 9007199254740992.0)) {
        return fjs_throw_range_error(vm, "Invalid index");
    }
    *out = (u64)d;
    return FJS_OK;
}

/* ---- ToString ---- */

JSValue fjs_to_str(FjsVM *vm, JSValue v) {
    JSValue prim;
    if (JS_IS_STRING(v)) {
        return v;
    }
    if (JS_IS_UNDEF(v)) {
        return vm->s_undefined ? vm->s_undefined : fjs_string_from_ascii(vm, "undefined", 9);
    }
    if (JS_IS_NULL(v)) {
        return vm->s_null ? vm->s_null : fjs_string_from_ascii(vm, "null", 4);
    }
    if (JS_IS_TRUE(v)) {
        return vm->s_true ? vm->s_true : fjs_string_from_ascii(vm, "true", 4);
    }
    if (JS_IS_FALSE(v)) {
        return vm->s_false ? vm->s_false : fjs_string_from_ascii(vm, "false", 5);
    }
    if (JS_IS_NUM(v)) {
        return fjs_string_from_number(vm, fjs_unbox_double(v));
    }
    if (JS_IS_SYMBOL(v)) {
        fjs_throw_type_error(vm, "Cannot convert a Symbol value to a string");
        return JS_EXC;
    }
    if (JS_IS_BIGINT(v)) {
        return fjs_bigint_to_string(vm, v, 10);
    }
    prim = fjs_to_primitive(vm, v, 's');
    if (prim == JS_EXC) {
        return JS_EXC;
    }
    if (JS_IS_OBJECT(prim)) {
        fjs_throw_type_error(vm, "Cannot convert object to primitive value");
        return JS_EXC;
    }
    return fjs_to_str(vm, prim);
}

/* ---- ToObject, ToPropertyKey ---- */

JSValue fjs_to_object(FjsVM *vm, JSValue v) {
    FjsObject *proto;
    int type = FJS_T_WRAPPER;
    if (JS_IS_OBJECT(v)) {
        return v;
    }
    if (JS_IS_UNDEF(v) || JS_IS_NULL(v)) {
        fjs_throw_type_error(vm, JS_IS_UNDEF(v) ? "Cannot convert undefined to object" : "Cannot convert null to object");
        return JS_EXC;
    }
    if (JS_IS_STRING(v)) {
        return fjs_string_object_new(vm, v);
    }
    if (JS_IS_BOOL(v)) {
        proto = vm->intr.boolean_prototype;
    } else if (JS_IS_NUM(v)) {
        proto = vm->intr.number_prototype;
    } else if (JS_IS_SYMBOL(v)) {
        proto = vm->intr.symbol_prototype;
    } else if (JS_IS_BIGINT(v)) {
        proto = vm->intr.bigint_prototype;
    } else {
        proto = 0;
    }
    return fjs_wrapper_new(vm, type, v, proto);
}

int fjs_to_property_key(FjsVM *vm, JSValue key, u32 *out_key) {
    JSValue prim = fjs_to_primitive(vm, key, 's');
    JSValue str;
    u32 k;
    if (prim == JS_EXC) {
        return FJS_EXCEPTION;
    }
    if (JS_IS_SYMBOL(prim)) {
        k = fjs_key_from_symbol(vm, (FjsSymbol *)JS_PTR(prim));
    } else {
        str = fjs_to_str(vm, prim);
        if (str == JS_EXC) {
            return FJS_EXCEPTION;
        }
        k = fjs_key_from_string(vm, str);
    }
    if (k == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    *out_key = k;
    return FJS_OK;
}
