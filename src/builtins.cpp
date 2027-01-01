/* Builtin installation: the helpers shared by all builtin files and the
 * order in which the intrinsics come into existence.
 *
 * Registration helpers never throw. When an allocation fails during
 * installation they set vm->init_failed and the engine is not usable;
 * fjs_vm_create then fails as a whole.
 */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

/* In FJS_INTR_SYMBOLS order; NULL for the engine-private symbols. */
static const char *const symbol_descriptions[FJS_SYM_COUNT] = {
    "Symbol.iterator", "Symbol.asyncIterator", "Symbol.toStringTag", "Symbol.hasInstance",
    "Symbol.species", "Symbol.isConcatSpreadable", "Symbol.unscopables", "Symbol.match",
    "Symbol.matchAll", "Symbol.replace", "Symbol.search", "Symbol.split", "Symbol.toPrimitive",
    "Symbol.dispose", "Symbol.asyncDispose",
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

JSValue fjs_symbol_new(FjsVM *vm, const char *description, int flags) {
    FjsSymbol *sym;
    JSValue dv = JS_UNDEF;
    u32 hash;
    if (description) {
        dv = fjs_string_from_cstr(vm, description);
        if (dv == JS_EMPTY) {
            return JS_EMPTY;
        }
        hash = fjs_hash_mix(fjs_hash_cstr(description), (u32)fjs_random_u64(vm));
    } else {
        hash = (u32)fjs_random_u64(vm);
    }
    sym = (FjsSymbol *)fjs_gc_alloc(vm, FJS_T_SYMBOL, (u32)sizeof(FjsSymbol));
    if (sym == 0) {
        fjs_vm_raise_oom(vm);
        return JS_EMPTY;
    }
    sym->hash = hash;
    sym->flags = (u8)flags;
    sym->description = dv;
    return JS_BOX_PTR(sym);
}

/* ---- registration ---- */

static u32 key_of(FjsVM *vm, const char *name) {
    u32 k = fjs_key_from_cstr(vm, name);
    if (k == 0) {
        vm->init_failed = 1;
    }
    return k;
}

JSValue fjs_def_function_key(FjsVM *vm, FjsObject *obj, u32 key, int length, u32 attrs, FjsBuiltin fn, const char *name) {
    JSValue f = fjs_function_new_native(vm, fn, name, length);
    if (f == JS_EMPTY || key == 0) {
        vm->init_failed = 1;
        return JS_EMPTY;
    }
    if (fjs_object_define_data(vm, obj, key, f, (u8)attrs) != FJS_OK) {
        vm->init_failed = 1;
        return JS_EMPTY;
    }
    return f;
}

JSValue fjs_def_function(FjsVM *vm, FjsObject *obj, const char *name, int length, u32 attrs, FjsBuiltin fn) {
    return fjs_def_function_key(vm, obj, key_of(vm, name), length, attrs, fn, name);
}

JSValue fjs_def_method(FjsVM *vm, FjsObject *obj, const char *name, int length, FjsBuiltin fn) {
    return fjs_def_function(vm, obj, name, length, PROP_WRITABLE | PROP_CONFIGURABLE, fn);
}

int fjs_def_value(FjsVM *vm, FjsObject *obj, const char *name, JSValue value, u32 attrs) {
    u32 key = key_of(vm, name);
    if (key == 0 || fjs_object_define_data(vm, obj, key, value, (u8)attrs) != FJS_OK) {
        vm->init_failed = 1;
        return FJS_EXCEPTION;
    }
    return FJS_OK;
}

int fjs_def_int(FjsVM *vm, FjsObject *obj, const char *name, int value) {
    return fjs_def_value(vm, obj, name, JS_FROM_INT(value), PROP_WRITABLE | PROP_ENUMERABLE | PROP_CONFIGURABLE);
}

int fjs_def_double(FjsVM *vm, FjsObject *obj, const char *name, double value) {
    return fjs_def_value(vm, obj, name, fjs_number_from_double(value), PROP_WRITABLE | PROP_ENUMERABLE | PROP_CONFIGURABLE);
}

int fjs_def_magic(FjsVM *vm, FjsObject *obj, const char *name, double value) {
    /* NaN and the infinities are not int-tagged, so box the raw double */
    return fjs_def_value(vm, obj, name, fjs_box_double(value), PROP_WRITABLE | PROP_ENUMERABLE | PROP_CONFIGURABLE);
}

int fjs_def_accessor(FjsVM *vm, FjsObject *obj, const char *name, FjsBuiltin getter, FjsBuiltin setter) {
    u32 key = key_of(vm, name);
    JSValue g = JS_UNDEF;
    JSValue s = JS_UNDEF;
    int r;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &g);
    FJS_HANDLE(vm, &s);
    if (key == 0) {
        vm->init_failed = 1;
        FJS_HANDLE_SCOPE_END(vm);
        return FJS_EXCEPTION;
    }
    if (getter) {
        g = fjs_function_new_native(vm, getter, "get", 0);
    }
    if (setter) {
        s = fjs_function_new_native(vm, setter, "set", 1);
    }
    if ((getter && g == JS_EMPTY) || (setter && s == JS_EMPTY)) {
        vm->init_failed = 1;
        FJS_HANDLE_SCOPE_END(vm);
        return FJS_EXCEPTION;
    }
    r = fjs_object_define_accessor(vm, obj, key, g, s, PROP_CONFIGURABLE);
    if (r != FJS_OK) {
        vm->init_failed = 1;
    }
    FJS_HANDLE_SCOPE_END(vm);
    return r;
}

/* ---- generic builtin helpers ---- */

/* The this value of most Object functions: a TypeError for undefined/null. */
int fjs_require_object_coercible(FjsVM *vm, JSValue v, const char *what) {
    if (JS_IS_UNDEF(v) || JS_IS_NULL(v)) {
        return fjs_throw_type_error(vm, what);
    }
    return FJS_OK;
}

int fjs_require_object(FjsVM *vm, JSValue v, const char *what) {
    if (!JS_IS_OBJECT(v)) {
        return fjs_throw_type_error(vm, what);
    }
    return FJS_OK;
}

int fjs_has_own_property(FjsVM *vm, JSValue obj, u32 key, int *out) {
    JSValue base = JS_UNDEF;
    int r;
    if (JS_IS_OBJECT(obj)) {
        FjsPropDesc desc;
        r = fjs_object_get_own(vm, FJS_OBJ(obj), key, &desc);
        if (r < 0) {
            return FJS_EXCEPTION;
        }
        *out = r;
        return FJS_OK;
    }
    FJS_HANDLE_SCOPE(vm);
    base = fjs_to_object(vm, obj);
    if (base != JS_EXC) {
        FJS_HANDLE(vm, &base);
        {
            FjsPropDesc desc;
            r = fjs_object_get_own(vm, FJS_OBJ(base), key, &desc);
            if (r < 0) {
                r = FJS_EXCEPTION;
            } else {
                *out = r;
                r = FJS_OK;
            }
        }
    } else {
        r = FJS_EXCEPTION;
    }
    FJS_HANDLE_SCOPE_END(vm);
    return r;
}

int fjs_length_of_array_like(FjsVM *vm, JSValue obj, u64 *out) {
    JSValue len = fjs_get_value(vm, obj, vm->wk[FJS_WK_length]);
    if (len == JS_EXC) {
        return FJS_EXCEPTION;
    }
    return fjs_to_length(vm, len, out);
}

/* CreateListFromArrayLike. The list is pushed on the VM stack (it stays a
 * root while the values are used); the caller resets vm->stack_top. With
 * `keys_only` every element must be a String or a Symbol. */
int fjs_create_list_from_array_like(FjsVM *vm, JSValue obj, int keys_only, u32 *out_argc, JSValue **out_argv) {
    u64 len;
    JSValue *buf;
    u32 i;
    if (!JS_IS_OBJECT(obj)) {
        return fjs_throw_type_error(vm, "CreateListFromArrayLike called on non-object");
    }
    if (fjs_length_of_array_like(vm, obj, &len) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (len > 0x7fffffffull) {
        fjs_vm_raise_stack_overflow(vm);
        return FJS_EXCEPTION;
    }
    if (fjs_stack_reserve(vm, (u32)len + 1) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    buf = vm->stack + vm->stack_top;
    vm->stack_top += (u32)len + 1;
    for (i = 0; i < (u32)len; i++) {
        JSValue next = fjs_get_value(vm, obj, fjs_key_from_index(vm, i));
        if (next == JS_EXC) {
            return FJS_EXCEPTION;
        }
        if (keys_only && !JS_IS_STRING(next) && !JS_IS_SYMBOL(next)) {
            fjs_throw_type_error(vm, "CreateListFromArrayLike called on non-object");
            return FJS_EXCEPTION;
        }
        buf[1 + i] = next;
    }
    *out_argc = (u32)len;
    *out_argv = buf + 1;
    return FJS_OK;
}

JSValue fjs_create_array_from_list(FjsVM *vm, u32 argc, const JSValue *argv) {
    JSValue arr = fjs_array_new(vm, argc, 0);
    u32 i;
    if (arr == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        return JS_EXC;
    }
    for (i = 0; i < argc; i++) {
        if (fjs_object_array_append(vm, FJS_OBJ(arr), argv[i]) != 1) {
            return JS_EXC;
        }
    }
    return arr;
}

/* EnumerableOwnPropertyNames: kind 0 keys, 1 values, 2 [key, value] pairs. */
int fjs_enumerable_own_names(FjsVM *vm, JSValue obj, int kind, JSValue *out) {
    JSValue result = JS_EMPTY;
    FjsKeyList list;
    JSValue base = obj;
    u32 i;
    int r = FJS_OK;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &base);
    FJS_HANDLE(vm, &result);
    list.keys = 0;
    list.count = 0;
    list.capacity = 0;
    if (!JS_IS_OBJECT(base)) {
        base = fjs_to_object(vm, base);
        if (base == JS_EXC) {
            r = FJS_EXCEPTION;
        }
    }
    result = fjs_array_new(vm, 8, 0);
    if (result == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        r = FJS_EXCEPTION;
    }
    if (r == FJS_OK && fjs_object_own_keys(vm, FJS_OBJ(base), &list) != FJS_OK) {
        r = FJS_EXCEPTION;
    }
    for (i = 0; r == FJS_OK && i < list.count; i++) {
        u32 key = list.keys[i];
        if (!fjs_key_is_symbol(vm, key)) {
            FjsPropDesc desc;
            int has = fjs_object_get_own(vm, FJS_OBJ(base), key, &desc);
            if (has == FJS_EXCEPTION) {
                r = FJS_EXCEPTION;
                break;
            }
            if (has && desc.enumerable) {
                if (kind == 0) {
                    if (fjs_object_array_append(vm, FJS_OBJ(result), fjs_key_value(vm, key)) != 1) {
                        r = FJS_EXCEPTION;
                        break;
                    }
                } else {
                    JSValue value = fjs_get_value(vm, base, key);
                    if (value == JS_EXC) {
                        r = FJS_EXCEPTION;
                        break;
                    }
                    if (kind == 1) {
                        if (fjs_object_array_append(vm, FJS_OBJ(result), value) != 1) {
                            r = FJS_EXCEPTION;
                            break;
                        }
                    } else {
                        JSValue pair = fjs_array_new(vm, 2, 0);
                        if (pair == JS_EMPTY || fjs_object_array_append(vm, FJS_OBJ(pair), fjs_key_value(vm, key)) != 1
                            || fjs_object_array_append(vm, FJS_OBJ(pair), value) != 1) {
                            r = FJS_EXCEPTION;
                            break;
                        }
                        if (fjs_object_array_append(vm, FJS_OBJ(result), pair) != 1) {
                            r = FJS_EXCEPTION;
                            break;
                        }
                    }
                }
            }
        }
    }
    fjs_key_list_free(&list);
    FJS_HANDLE_SCOPE_END(vm);
    if (r == FJS_OK) {
        *out = result;
    }
    return r;
}

int fjs_set_integrity_level(FjsVM *vm, FjsObject *obj, int frozen) {
    FjsKeyList list;
    FjsPropDesc desc;
    u32 i;
    int r = fjs_object_prevent_extensions(vm, obj);
    if (r != 1) {
        return r == FJS_EXCEPTION ? FJS_EXCEPTION : 0;
    }
    list.keys = 0;
    list.count = 0;
    list.capacity = 0;
    if (fjs_object_own_keys(vm, obj, &list) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    for (i = 0; i < list.count; i++) {
        fjs_prop_desc_clear(&desc);
        desc.has_configurable = 1;
        desc.configurable = 0;
        if (frozen) {
            FjsPropDesc current;
            int has = fjs_object_get_own(vm, obj, list.keys[i], &current);
            if (has == FJS_EXCEPTION) {
                fjs_key_list_free(&list);
                return FJS_EXCEPTION;
            }
            if (has) {
                if (current.is_accessor) {
                    desc.has_writable = 0;
                } else {
                    desc.has_writable = 1;
                    desc.writable = 0;
                }
            } else {
                desc.has_writable = 0;
            }
            if (!has) {
                continue;
            }
        }
        if (fjs_object_define_own(vm, obj, list.keys[i], &desc) != 1) {
            fjs_key_list_free(&list);
            return 0;
        }
    }
    fjs_key_list_free(&list);
    return 1;
}

int fjs_test_integrity_level(FjsVM *vm, FjsObject *obj, int frozen) {
    FjsKeyList list;
    u32 i;
    int extensible = fjs_object_is_extensible(vm, obj);
    if (extensible != 0) {
        return extensible == 1 ? 0 : FJS_EXCEPTION;
    }
    list.keys = 0;
    list.count = 0;
    list.capacity = 0;
    if (fjs_object_own_keys(vm, obj, &list) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    for (i = 0; i < list.count; i++) {
        FjsPropDesc current;
        int has = fjs_object_get_own(vm, obj, list.keys[i], &current);
        if (has == FJS_EXCEPTION) {
            fjs_key_list_free(&list);
            return FJS_EXCEPTION;
        }
        if (has) {
            if (current.configurable || (frozen && !current.is_accessor && current.writable)) {
                fjs_key_list_free(&list);
                return 0;
            }
        }
    }
    fjs_key_list_free(&list);
    return 1;
}

/* IsArray: Array exotic objects and proxies whose target chain ends in one. */
int fjs_is_array_value(FjsVM *vm, JSValue v, int *out) {
    while (JS_IS_OBJECT(v)) {
        FjsObject *o = FJS_OBJ(v);
        if (o->cell.type == FJS_T_ARRAY) {
            *out = 1;
            return FJS_OK;
        }
        if (o->cell.type != FJS_T_PROXY || ((FjsProxy *)o)->revoked) {
            break;
        }
        v = ((FjsProxy *)o)->target;
    }
    *out = 0;
    (void)vm;
    return FJS_OK;
}

/* OrdinaryHasInstance, after honouring @@hasInstance. */
int fjs_instanceof_operator(FjsVM *vm, JSValue value, JSValue ctor, int *out) {
    JSValue method;
    if (!JS_IS_OBJECT(ctor)) {
        return fjs_throw_type_error(vm, "Right-hand side of 'instanceof' is not an object");
    }
    method = fjs_get_value(vm, ctor, FJS_SYM_KEY(vm, sym_has_instance));
    if (method == JS_EXC) {
        return FJS_EXCEPTION;
    }
    if (method != JS_UNDEF) {
        JSValue r = fjs_callv(vm, method, ctor, 1, &value);
        if (r == JS_EXC) {
            return FJS_EXCEPTION;
        }
        *out = fjs_to_boolean(r);
        return FJS_OK;
    }
    return fjs_ordinary_has_instance(vm, ctor, value, out);
}

/* OrdinaryHasInstance: the prototype chain of `value` must contain
 * ctor.prototype. */
int fjs_ordinary_has_instance(FjsVM *vm, JSValue ctor, JSValue value, int *out) {
    JSValue proto;
    FjsObject *o;
    if (!fjs_is_callable(ctor)) {
        return fjs_throw_type_error(vm, "Right-hand side of 'instanceof' is not callable");
    }
    if (!JS_IS_OBJECT(value)) {
        *out = 0;
        return FJS_OK;
    }
    proto = fjs_get_value(vm, ctor, vm->wk[FJS_WK_prototype]);
    if (proto == JS_EXC) {
        return FJS_EXCEPTION;
    }
    if (!JS_IS_OBJECT(proto)) {
        return fjs_throw_type_error(vm, "Function has non-object prototype in instanceof check");
    }
    o = FJS_OBJ(value);
    for (;;) {
        JSValue p;
        if (fjs_object_get_prototype(vm, o, &p) != FJS_OK) {
            return FJS_EXCEPTION;
        }
        if (!JS_IS_OBJECT(p)) {
            *out = 0;
            return FJS_OK;
        }
        if (p == proto) {
            *out = 1;
            return FJS_OK;
        }
        o = FJS_OBJ(p);
    }
}

/* ---- intrinsic creation ---- */

/* Object.prototype, Function.prototype, the well-known symbols, the global
 * object and the string singletons: everything else is built on these. */
static int init_core(FjsVM *vm) {
    FjsObject *object_proto = (FjsObject *)fjs_object_alloc(vm, FJS_T_OBJECT, (u32)sizeof(FjsObject), 8, 0);
    FjsObject *function_proto;
    FjsFunction *fp;
    JSValue g;
    u32 i;
    if (object_proto == 0) {
        return FJS_EXCEPTION;
    }
    vm->intr.object_prototype = object_proto;
    vm->intr.object_prototype->flags &= (u32)~OBJ_EXTENSIBLE;   /* restored once populated */
    /* %Function.prototype% is a callable object with %Object.prototype% */
    function_proto = (FjsObject *)fjs_object_alloc(vm, FJS_T_FUNCTION, (u32)sizeof(FjsFunction), 4, object_proto);
    if (function_proto == 0) {
        return FJS_EXCEPTION;
    }
    fp = (FjsFunction *)function_proto;
    fp->obj.flags |= OBJ_CALLABLE;
    fp->native = bi_function_prototype;
    fp->home_object = JS_UNDEF;
    fp->bound_target = JS_UNDEF;
    fp->bound_this = JS_UNDEF;
    vm->intr.function_prototype = function_proto;
    if (fjs_function_set_name_cstr(vm, function_proto, "") != FJS_OK
        || fjs_function_set_length(vm, function_proto, 0) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    for (i = 0; i < FJS_SYM_COUNT; i++) {
        const char *desc = symbol_descriptions[i];
        JSValue sym = fjs_symbol_new(vm, desc, desc ? SYM_WELLKNOWN : SYM_PRIVATE);
        FjsSymbol *sp;
        if (!JS_IS_SYMBOL(sym)) {
            return FJS_EXCEPTION;
        }
        sp = (FjsSymbol *)JS_PTR(sym);
        vm->intr.sym_keys[i] = fjs_key_from_symbol(vm, sp);
        if (vm->intr.sym_keys[i] == 0) {
            return FJS_EXCEPTION;
        }
        switch (i) {
#define FJS_SYM_STORE(name) case FJS_SYM_##name: vm->intr.name = sp; break;
            FJS_INTR_SYMBOLS(FJS_SYM_STORE)
#undef FJS_SYM_STORE
        default:
            break;
        }
    }
    /* the global object */
    g = fjs_object_new_inline(vm, object_proto, 32);
    if (g == JS_EMPTY) {
        return FJS_EXCEPTION;
    }
    vm->global_object = FJS_OBJ(g);
    vm->s_empty_string = fjs_string_from_utf8(vm, (const u8 *)"", 0);
    vm->s_undefined = fjs_string_from_ascii(vm, "undefined", 9);
    vm->s_null = fjs_string_from_ascii(vm, "null", 4);
    vm->s_true = fjs_string_from_ascii(vm, "true", 4);
    vm->s_false = fjs_string_from_ascii(vm, "false", 5);
    if (vm->s_empty_string == JS_EMPTY || vm->s_undefined == JS_EMPTY || vm->s_null == JS_EMPTY
        || vm->s_true == JS_EMPTY || vm->s_false == JS_EMPTY) {
        return FJS_EXCEPTION;
    }
    return FJS_OK;
}

/* %Function.prototype% itself: a function that returns undefined. */
JSValue bi_function_prototype(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)vm;
    (void)this_val;
    (void)argc;
    (void)argv;
    (void)new_target;
    return JS_UNDEF;
}

int fjs_builtins_init(FjsVM *vm) {
    if (init_core(vm) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (fjs_init_object(vm) != FJS_OK || vm->init_failed) {
        return FJS_EXCEPTION;
    }
    if (fjs_init_function(vm) != FJS_OK || vm->init_failed) {
        return FJS_EXCEPTION;
    }
    if (fjs_init_errors(vm) != FJS_OK || vm->init_failed) {
        return FJS_EXCEPTION;
    }
    {
        FjsScopeDesc *desc = fjs_scope_desc_new(vm, 16);
        if (desc == 0) {
            return FJS_EXCEPTION;
        }
        desc->is_global_lex = 1;
        vm->global_lex_env = fjs_env_new(vm, ENV_GLOBAL_LEX, desc, 0, 0);
        if (vm->global_lex_env == 0) {
            fjs_scope_desc_release(desc);
            return FJS_EXCEPTION;
        }
    }
    if (fjs_def_value(vm, vm->global_object, "globalThis", JS_BOX_PTR(vm->global_object),
                      PROP_WRITABLE | PROP_CONFIGURABLE) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    vm->intr.object_prototype->flags |= OBJ_EXTENSIBLE;
    return vm->init_failed ? FJS_EXCEPTION : FJS_OK;
}
