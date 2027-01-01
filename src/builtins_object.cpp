/* Object and Function builtins. */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

/* ---- shared define helpers (builtins) ---- */

int fjs_object_define_property_or_throw(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    int r = fjs_object_define_own(vm, obj, key, desc);
    if (r == 1) {
        return FJS_OK;
    }
    if (r == 0) {
        return fjs_throw_cannot_redefine(vm, key);
    }
    return FJS_EXCEPTION;
}

/* ObjectDefineProperties: every descriptor is converted before the first
 * property is defined. */
int fjs_object_define_properties(FjsVM *vm, FjsObject *obj, JSValue properties) {
    JSValue props = JS_UNDEF;
    FjsKeyList list;
    FjsPropDesc *descs = 0;
    u32 *keys = 0;
    u32 i, n = 0;
    int r = FJS_OK;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &props);
    list.keys = 0;
    list.count = 0;
    list.capacity = 0;
    props = fjs_to_object(vm, properties);
    if (props == JS_EXC) {
        r = FJS_EXCEPTION;
    } else if (fjs_object_own_keys(vm, FJS_OBJ(props), &list) != FJS_OK) {
        r = FJS_EXCEPTION;
    } else if (list.count) {
        descs = (FjsPropDesc *)fjs_pal_alloc((unsigned long)list.count * sizeof(FjsPropDesc));
        keys = (u32 *)fjs_pal_alloc((unsigned long)list.count * sizeof(u32));
        if (descs == 0 || keys == 0) {
            fjs_vm_raise_oom(vm);
            r = FJS_EXCEPTION;
        }
    }
    for (i = 0; r == FJS_OK && i < list.count; i++) {
        FjsPropDesc desc;
        int has = fjs_object_get_own(vm, FJS_OBJ(props), list.keys[i], &desc);
        if (has == FJS_EXCEPTION) {
            r = FJS_EXCEPTION;
        } else if (has && desc.enumerable) {
            JSValue desc_obj = fjs_get_value(vm, props, list.keys[i]);
            if (desc_obj == JS_EXC) {
                r = FJS_EXCEPTION;
                break;
            }
            fjs_prop_desc_clear(&descs[n]);
            if (fjs_desc_from_object(vm, desc_obj, &descs[n]) != FJS_OK) {
                r = FJS_EXCEPTION;
                break;
            }
            FJS_HANDLE(vm, &descs[n].value);
            FJS_HANDLE(vm, &descs[n].getter);
            FJS_HANDLE(vm, &descs[n].setter);
            keys[n] = list.keys[i];
            n++;
        }
    }
    for (i = 0; r == FJS_OK && i < n; i++) {
        r = fjs_object_define_property_or_throw(vm, obj, keys[i], &descs[i]);
    }
    fjs_pal_free(descs);
    fjs_pal_free(keys);
    fjs_key_list_free(&list);
    FJS_HANDLE_SCOPE_END(vm);
    return r;
}

/* ---- Object constructor ---- */

static JSValue bi_object(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue value = fjs_arg(argc, argv, 0);
    (void)this_val;
    if (new_target != JS_UNDEF && new_target != JS_BOX_PTR(vm->intr.object_function)) {
        return fjs_create_this(vm, new_target);
    }
    if (JS_IS_UNDEF(value) || JS_IS_NULL(value)) {
        JSValue obj = fjs_object_new(vm, vm->intr.object_prototype);
        if (obj == JS_EMPTY) {
            fjs_vm_raise_oom(vm);
            return JS_EXC;
        }
        return obj;
    }
    return fjs_to_object(vm, value);
}

static JSValue bi_object_assign(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue to = fjs_to_object(vm, fjs_arg(argc, argv, 0));
    int i;
    (void)this_val;
    (void)new_target;
    if (to == JS_EXC) {
        return JS_EXC;
    }
    {
        FJS_HANDLE_SCOPE(vm);
        FJS_HANDLE(vm, &to);
        for (i = 1; i < argc; i++) {
            JSValue next = argv[i];
            FjsKeyList list;
            u32 k;
            int r = FJS_OK;
            if (JS_IS_UNDEF(next) || JS_IS_NULL(next)) {
                continue;
            }
            {
                JSValue from = fjs_to_object(vm, next);
                if (from == JS_EXC) {
                    to = JS_EXC;
                    break;
                }
                list.keys = 0;
                list.count = 0;
                list.capacity = 0;
                if (fjs_object_own_keys(vm, FJS_OBJ(from), &list) != FJS_OK) {
                    r = FJS_EXCEPTION;
                }
                for (k = 0; r == FJS_OK && k < list.count; k++) {
                    FjsPropDesc desc;
                    int has = fjs_object_get_own(vm, FJS_OBJ(from), list.keys[k], &desc);
                    if (has == FJS_EXCEPTION) {
                        r = FJS_EXCEPTION;
                    } else if (has && desc.enumerable) {
                        JSValue v = fjs_get_value(vm, from, list.keys[k]);
                        if (v == JS_EXC || fjs_set_or_throw(vm, to, list.keys[k], v) != FJS_OK) {
                            r = FJS_EXCEPTION;
                        }
                    }
                }
                fjs_key_list_free(&list);
            }
            if (r != FJS_OK) {
                to = JS_EXC;
                break;
            }
        }
        FJS_HANDLE_SCOPE_END(vm);
    }
    return to;
}

static JSValue bi_object_create(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue proto = fjs_arg(argc, argv, 0);
    JSValue obj;
    (void)this_val;
    (void)new_target;
    if (!JS_IS_OBJECT(proto) && !JS_IS_NULL(proto)) {
        fjs_throw_type_error(vm, "Object prototype may only be an Object or null: null");
        return JS_EXC;
    }
    obj = fjs_object_new(vm, JS_IS_OBJECT(proto) ? FJS_OBJ(proto) : 0);
    if (obj == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        return JS_EXC;
    }
    if (argc > 1 && argv[1] != JS_UNDEF) {
        FJS_HANDLE_SCOPE(vm);
        FJS_HANDLE(vm, &obj);
        if (fjs_object_define_properties(vm, FJS_OBJ(obj), argv[1]) != FJS_OK) {
            obj = JS_EXC;
        }
        FJS_HANDLE_SCOPE_END(vm);
    }
    return obj;
}

static JSValue bi_object_define_properties(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue obj = fjs_arg(argc, argv, 0);
    (void)this_val;
    (void)new_target;
    if (fjs_require_object(vm, obj, "Object.defineProperties called on non-object") != FJS_OK) {
        return JS_EXC;
    }
    if (fjs_object_define_properties(vm, FJS_OBJ(obj), fjs_arg(argc, argv, 1)) != FJS_OK) {
        return JS_EXC;
    }
    return obj;
}

static JSValue bi_object_define_property(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue obj = fjs_arg(argc, argv, 0);
    u32 key;
    FjsPropDesc desc;
    int r;
    (void)this_val;
    (void)new_target;
    if (fjs_require_object(vm, obj, "Object.defineProperty called on non-object") != FJS_OK) {
        return JS_EXC;
    }
    if (fjs_to_property_key(vm, fjs_arg(argc, argv, 1), &key) != FJS_OK) {
        return JS_EXC;
    }
    if (fjs_desc_from_object(vm, fjs_arg(argc, argv, 2), &desc) != FJS_OK) {
        return JS_EXC;
    }
    r = fjs_object_define_own(vm, FJS_OBJ(obj), key, &desc);
    if (r == 0) {
        fjs_throw_cannot_redefine(vm, key);
        return JS_EXC;
    }
    return r == FJS_EXCEPTION ? JS_EXC : obj;
}

static JSValue object_set_integrity(FjsVM *vm, int argc, JSValue *argv, int frozen) {
    JSValue o = fjs_arg(argc, argv, 0);
    int r;
    if (!JS_IS_OBJECT(o)) {
        return o;
    }
    r = fjs_set_integrity_level(vm, FJS_OBJ(o), frozen);
    if (r == FJS_EXCEPTION) {
        return JS_EXC;
    }
    if (r == 0) {
        fjs_throw_type_error(vm, "object is not extensible");
        return JS_EXC;
    }
    return o;
}

static JSValue bi_object_freeze(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    (void)new_target;
    return object_set_integrity(vm, argc, argv, 1);
}

static JSValue bi_object_seal(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    (void)new_target;
    return object_set_integrity(vm, argc, argv, 0);
}

static JSValue bi_object_prevent_extensions(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_arg(argc, argv, 0);
    int r;
    (void)this_val;
    (void)new_target;
    if (!JS_IS_OBJECT(o)) {
        return o;
    }
    r = fjs_object_prevent_extensions(vm, FJS_OBJ(o));
    if (r == FJS_EXCEPTION) {
        return JS_EXC;
    }
    if (r == 0) {
        fjs_throw_type_error(vm, "object is not extensible");
        return JS_EXC;
    }
    return o;
}

static JSValue bi_object_is_frozen(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_arg(argc, argv, 0);
    int r;
    (void)this_val;
    (void)new_target;
    if (!JS_IS_OBJECT(o)) {
        return JS_TRUE;
    }
    r = fjs_test_integrity_level(vm, FJS_OBJ(o), 1);
    return r == FJS_EXCEPTION ? JS_EXC : (r ? JS_TRUE : JS_FALSE);
}

static JSValue bi_object_is_sealed(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_arg(argc, argv, 0);
    int r;
    (void)this_val;
    (void)new_target;
    if (!JS_IS_OBJECT(o)) {
        return JS_TRUE;
    }
    r = fjs_test_integrity_level(vm, FJS_OBJ(o), 0);
    return r == FJS_EXCEPTION ? JS_EXC : (r ? JS_TRUE : JS_FALSE);
}

static JSValue bi_object_is_extensible(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_arg(argc, argv, 0);
    int r;
    (void)this_val;
    (void)new_target;
    if (!JS_IS_OBJECT(o)) {
        return JS_FALSE;
    }
    r = fjs_object_is_extensible(vm, FJS_OBJ(o));
    return r == FJS_EXCEPTION ? JS_EXC : (r ? JS_TRUE : JS_FALSE);
}

static JSValue own_key_list(FjsVM *vm, int argc, JSValue *argv, int want) {
    /* want: 0 all strings, 1 symbols, 2 all keys */
    JSValue o = fjs_to_object(vm, fjs_arg(argc, argv, 0));
    JSValue result = JS_EMPTY;
    FjsKeyList list;
    u32 i;
    int r = FJS_OK;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &o);
    FJS_HANDLE(vm, &result);
    list.keys = 0;
    list.count = 0;
    list.capacity = 0;
    result = fjs_array_new(vm, 8, 0);
    if (result == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        r = FJS_EXCEPTION;
    }
    if (r == FJS_OK && fjs_object_own_keys(vm, FJS_OBJ(o), &list) != FJS_OK) {
        r = FJS_EXCEPTION;
    }
    for (i = 0; r == FJS_OK && i < list.count; i++) {
        int is_sym = fjs_key_is_symbol(vm, list.keys[i]);
        if (want == 2 || is_sym == want) {
            if (fjs_object_array_append(vm, FJS_OBJ(result), fjs_key_value(vm, list.keys[i])) != 1) {
                r = FJS_EXCEPTION;
            }
        }
    }
    fjs_key_list_free(&list);
    FJS_HANDLE_SCOPE_END(vm);
    return r == FJS_OK ? result : JS_EXC;
}

static JSValue bi_object_get_own_property_names(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    (void)new_target;
    return own_key_list(vm, argc, argv, 0);
}

static JSValue bi_object_get_own_property_symbols(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    (void)new_target;
    return own_key_list(vm, argc, argv, 1);
}

static JSValue bi_object_get_own_property_descriptor(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_to_object(vm, fjs_arg(argc, argv, 0));
    JSValue out = JS_UNDEF;
    u32 key;
    FjsPropDesc desc;
    int has;
    (void)this_val;
    (void)new_target;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &o);
    FJS_HANDLE(vm, &out);
    if (fjs_to_property_key(vm, fjs_arg(argc, argv, 1), &key) != FJS_OK) {
        out = JS_EXC;
    } else {
        has = fjs_object_get_own(vm, FJS_OBJ(o), key, &desc);
        if (has == FJS_EXCEPTION) {
            out = JS_EXC;
        } else if (has) {
            out = fjs_desc_to_object(vm, &desc);
            if (out == JS_EMPTY) {
                fjs_vm_raise_oom(vm);
                out = JS_EXC;
            }
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return out;
}

static JSValue bi_object_get_own_property_descriptors(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_to_object(vm, fjs_arg(argc, argv, 0));
    JSValue result = JS_EMPTY;
    FjsKeyList list;
    u32 i;
    int r = FJS_OK;
    (void)this_val;
    (void)new_target;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &o);
    FJS_HANDLE(vm, &result);
    list.keys = 0;
    list.count = 0;
    list.capacity = 0;
    result = fjs_object_new(vm, vm->intr.object_prototype);
    if (result == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        r = FJS_EXCEPTION;
    }
    if (r == FJS_OK && fjs_object_own_keys(vm, FJS_OBJ(o), &list) != FJS_OK) {
        r = FJS_EXCEPTION;
    }
    for (i = 0; r == FJS_OK && i < list.count; i++) {
        FjsPropDesc desc;
        int has = fjs_object_get_own(vm, FJS_OBJ(o), list.keys[i], &desc);
        if (has == FJS_EXCEPTION) {
            r = FJS_EXCEPTION;
        } else if (has) {
            JSValue d = fjs_desc_to_object(vm, &desc);
            if (d == JS_EMPTY || fjs_create_data_property_or_throw(vm, FJS_OBJ(result), list.keys[i], d) != FJS_OK) {
                r = FJS_EXCEPTION;
            }
        }
    }
    fjs_key_list_free(&list);
    FJS_HANDLE_SCOPE_END(vm);
    return r == FJS_OK ? result : JS_EXC;
}

static JSValue bi_object_get_prototype_of(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_to_object(vm, fjs_arg(argc, argv, 0));
    JSValue proto = JS_NULL;
    (void)this_val;
    (void)new_target;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    if (fjs_object_get_prototype(vm, FJS_OBJ(o), &proto) != FJS_OK) {
        return JS_EXC;
    }
    return proto;
}

static JSValue bi_object_set_prototype_of(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_arg(argc, argv, 0);
    JSValue proto = fjs_arg(argc, argv, 1);
    int r;
    (void)this_val;
    (void)new_target;
    if (fjs_require_object_coercible(vm, o, "Object.setPrototypeOf called on null or undefined") != FJS_OK) {
        return JS_EXC;
    }
    if (!JS_IS_OBJECT(proto) && !JS_IS_NULL(proto)) {
        fjs_throw_type_error(vm, "Object prototype may only be an Object or null: null");
        return JS_EXC;
    }
    if (!JS_IS_OBJECT(o)) {
        return o;
    }
    r = fjs_object_set_prototype(vm, FJS_OBJ(o), proto);
    if (r == FJS_EXCEPTION) {
        return JS_EXC;
    }
    if (r == 0) {
        fjs_throw_type_error(vm, "Immutable prototype object cannot have prototype changed");
        return JS_EXC;
    }
    return o;
}

static JSValue bi_object_is(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)vm;
    (void)this_val;
    (void)new_target;
    return fjs_same_value(fjs_arg(argc, argv, 0), fjs_arg(argc, argv, 1)) ? JS_TRUE : JS_FALSE;
}

static JSValue bi_object_has_own(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_arg(argc, argv, 0);
    u32 key;
    int has = 0;
    (void)this_val;
    (void)new_target;
    if (fjs_to_property_key(vm, fjs_arg(argc, argv, 1), &key) != FJS_OK) {
        return JS_EXC;
    }
    if (fjs_has_own_property(vm, o, key, &has) != FJS_OK) {
        return JS_EXC;
    }
    return has ? JS_TRUE : JS_FALSE;
}

static JSValue object_names(FjsVM *vm, int argc, JSValue *argv, int kind) {
    JSValue out = JS_UNDEF;
    if (fjs_enumerable_own_names(vm, fjs_arg(argc, argv, 0), kind, &out) != FJS_OK) {
        return JS_EXC;
    }
    return out;
}

static JSValue bi_object_keys(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    (void)new_target;
    return object_names(vm, argc, argv, 0);
}

static JSValue bi_object_values(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    (void)new_target;
    return object_names(vm, argc, argv, 1);
}

static JSValue bi_object_entries(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    (void)new_target;
    return object_names(vm, argc, argv, 2);
}

/* ---- Object.prototype ---- */

static JSValue bi_proto_has_own_property(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    u32 key;
    int has = 0;
    (void)new_target;
    if (fjs_to_property_key(vm, fjs_arg(argc, argv, 0), &key) != FJS_OK) {
        return JS_EXC;
    }
    if (fjs_has_own_property(vm, this_val, key, &has) != FJS_OK) {
        return JS_EXC;
    }
    return has ? JS_TRUE : JS_FALSE;
}

static JSValue bi_proto_is_prototype_of(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue v = fjs_arg(argc, argv, 0);
    JSValue o = JS_UNDEF;
    (void)new_target;
    if (!JS_IS_OBJECT(v)) {
        return JS_FALSE;
    }
    {
        FJS_HANDLE_SCOPE(vm);
        FJS_HANDLE(vm, &o);
        o = fjs_to_object(vm, this_val);
        if (o == JS_EXC) {
            FJS_HANDLE_SCOPE_END(vm);
            return JS_EXC;
        }
        for (;;) {
            JSValue p;
            if (fjs_object_get_prototype(vm, FJS_OBJ(v), &p) != FJS_OK) {
                FJS_HANDLE_SCOPE_END(vm);
                return JS_EXC;
            }
            if (!JS_IS_OBJECT(p)) {
                break;
            }
            if (p == o) {
                FJS_HANDLE_SCOPE_END(vm);
                return JS_TRUE;
            }
            v = p;
        }
        FJS_HANDLE_SCOPE_END(vm);
    }
    return JS_FALSE;
}

static JSValue bi_proto_property_is_enumerable(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = JS_UNDEF;
    JSValue out = JS_FALSE;
    u32 key;
    FjsPropDesc desc;
    int has;
    (void)new_target;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &o);
    if (fjs_to_property_key(vm, fjs_arg(argc, argv, 0), &key) != FJS_OK) {
        out = JS_EXC;
    } else {
        o = fjs_to_object(vm, this_val);
        if (o == JS_EXC) {
            out = JS_EXC;
        } else {
            has = fjs_object_get_own(vm, FJS_OBJ(o), key, &desc);
            if (has == FJS_EXCEPTION) {
                out = JS_EXC;
            } else {
                out = (has && desc.enumerable) ? JS_TRUE : JS_FALSE;
            }
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return out;
}

static JSValue bi_proto_to_locale_string(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_to_object(vm, this_val);
    JSValue f;
    (void)argc;
    (void)argv;
    (void)new_target;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    f = fjs_get_value(vm, o, vm->wk[FJS_WK_to_string]);
    if (f == JS_EXC) {
        return JS_EXC;
    }
    return fjs_callv(vm, f, o, 0, 0);
}

static JSValue bi_proto_to_string(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    const char *builtin_tag = "Object";
    JSValue o = JS_UNDEF;
    JSValue tag = JS_UNDEF;
    JSValue result = JS_UNDEF;
    FjsStrBuilder sb;
    int is_arr = 0;
    (void)argc;
    (void)argv;
    (void)new_target;
    if (JS_IS_UNDEF(this_val)) {
        builtin_tag = "Undefined";
    } else if (JS_IS_NULL(this_val)) {
        builtin_tag = "Null";
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &o);
    FJS_HANDLE(vm, &tag);
    FJS_HANDLE(vm, &result);
    if (JS_IS_UNDEF(this_val) || JS_IS_NULL(this_val)) {
        o = JS_NULL;
    } else {
        o = fjs_to_object(vm, this_val);
        if (o == JS_EXC) {
            FJS_HANDLE_SCOPE_END(vm);
            return JS_EXC;
        }
    }
    if (JS_IS_OBJECT(o)) {
        FjsObject *obj = FJS_OBJ(o);
        if (fjs_is_array_value(vm, o, &is_arr) != FJS_OK) {
            FJS_HANDLE_SCOPE_END(vm);
            return JS_EXC;
        }
        if (is_arr) {
            builtin_tag = "Array";
        } else if (obj->cell.type == FJS_T_PROXY) {
            /* proxies report their target's tag through @@toStringTag below */
        } else if (obj->flags & OBJ_ARGUMENTS) {
            builtin_tag = "Arguments";
        } else if (obj->flags & OBJ_CALLABLE) {
            builtin_tag = "Function";
        } else if (obj->cell.type == FJS_T_WRAPPER && (obj->flags & OBJ_STRING_WRAPPER)) {
            builtin_tag = "String";
        } else if (obj->cell.type == FJS_T_DATE) {
            builtin_tag = "Date";
        } else if (obj->cell.type == FJS_T_REGEXP) {
            builtin_tag = "RegExp";
        }
        tag = fjs_get_value(vm, o, FJS_SYM_KEY(vm, sym_tostringtag));
        if (tag == JS_EXC) {
            FJS_HANDLE_SCOPE_END(vm);
            return JS_EXC;
        }
    }
    if (!JS_IS_STRING(tag)) {
        tag = fjs_string_from_ascii(vm, builtin_tag, (u32)strlen(builtin_tag));
    }
    if (tag == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        result = JS_EXC;
    } else {
        fjs_sb_init(&sb);
        if (fjs_sb_push_ascii(&sb, "[object ", 9)) {
            fjs_sb_push_string(vm, &sb, (FjsString *)JS_PTR(tag));
            fjs_sb_push_ascii(&sb, "]", 1);
            result = fjs_sb_finish(vm, &sb);
        } else {
            fjs_sb_free(&sb);
            fjs_vm_raise_oom(vm);
            result = JS_EXC;
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return result;
}

static JSValue bi_proto_value_of(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)argc;
    (void)argv;
    (void)new_target;
    return fjs_to_object(vm, this_val);
}

/* Annex B: __proto__, __defineGetter__, __defineSetter__, __lookupGetter__,
 * __lookupSetter__ */
static JSValue bi_proto_get_proto(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_to_object(vm, this_val);
    JSValue proto = JS_NULL;
    (void)argc;
    (void)argv;
    (void)new_target;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    if (fjs_object_get_prototype(vm, FJS_OBJ(o), &proto) != FJS_OK) {
        return JS_EXC;
    }
    return proto;
}

static JSValue bi_proto_set_proto(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue proto = fjs_arg(argc, argv, 0);
    int r;
    (void)new_target;
    if (fjs_require_object_coercible(vm, this_val, "__proto__ setter called for null or undefined") != FJS_OK) {
        return JS_EXC;
    }
    if (!JS_IS_OBJECT(proto) && !JS_IS_NULL(proto)) {
        return JS_UNDEF;
    }
    if (!JS_IS_OBJECT(this_val)) {
        return JS_UNDEF;
    }
    r = fjs_object_set_prototype(vm, FJS_OBJ(this_val), proto);
    if (r == FJS_EXCEPTION) {
        return JS_EXC;
    }
    if (r == 0) {
        fjs_throw_type_error(vm, "Cannot set prototype of this object");
        return JS_EXC;
    }
    return JS_UNDEF;
}

/* __defineGetter__ / __defineSetter__ */
static JSValue define_getter_setter(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, int setter) {
    JSValue o = fjs_to_object(vm, this_val);
    JSValue getter = fjs_arg(argc, argv, 1);
    u32 key;
    int r;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    if (fjs_to_property_key(vm, fjs_arg(argc, argv, 0), &key) != FJS_OK) {
        return JS_EXC;
    }
    if (!fjs_is_callable(getter)) {
        fjs_throw_type_error(vm, "Getter must be a function");
        return JS_EXC;
    }
    {
        FJS_HANDLE_SCOPE(vm);
        FJS_HANDLE(vm, &o);
        FJS_HANDLE(vm, &getter);
        r = fjs_object_define_accessor(vm, FJS_OBJ(o), key, setter ? JS_UNDEF : getter, setter ? getter : JS_UNDEF,
                                       PROP_ENUMERABLE | PROP_CONFIGURABLE);
        FJS_HANDLE_SCOPE_END(vm);
    }
    if (r != FJS_OK) {
        return JS_EXC;
    }
    return JS_UNDEF;
}

static JSValue bi_proto_define_getter(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)new_target;
    return define_getter_setter(vm, this_val, argc, argv, 0);
}

/* __lookupGetter__ / __lookupSetter__: the first own property of that
 * name on the prototype chain decides. */
static JSValue lookup_getter_setter(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, int setter) {
    JSValue base;
    JSValue out = JS_UNDEF;
    u32 key;
    if (fjs_to_property_key(vm, fjs_arg(argc, argv, 0), &key) != FJS_OK) {
        return JS_EXC;
    }
    base = fjs_to_object(vm, this_val);
    if (base == JS_EXC) {
        return JS_EXC;
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &base);
    while (JS_IS_OBJECT(base)) {
        FjsPropDesc desc;
        int has = fjs_object_get_own(vm, FJS_OBJ(base), key, &desc);
        if (has == FJS_EXCEPTION) {
            out = JS_EXC;
            break;
        }
        if (has) {
            if (desc.is_accessor) {
                out = setter ? desc.setter : desc.getter;
            }
            break;
        }
        {
            JSValue p;
            if (fjs_object_get_prototype(vm, FJS_OBJ(base), &p) != FJS_OK) {
                out = JS_EXC;
                break;
            }
            base = p;
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return out;
}

static JSValue bi_proto_define_setter(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)new_target;
    return define_getter_setter(vm, this_val, argc, argv, 1);
}

static JSValue bi_proto_lookup_getter(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)new_target;
    return lookup_getter_setter(vm, this_val, argc, argv, 0);
}

static JSValue bi_proto_lookup_setter(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)new_target;
    return lookup_getter_setter(vm, this_val, argc, argv, 1);
}

/* ---- Function constructor and Function.prototype methods ---- */

static JSValue bi_function(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    return fjs_compile_function_constructor(vm, argc, argv, new_target);
}

static JSValue bi_function_call(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)new_target;
    if (!fjs_is_callable(this_val)) {
        fjs_throw_type_error(vm, "Function.prototype.call called on non-function");
        return JS_EXC;
    }
    return fjs_callv(vm, this_val, fjs_arg(argc, argv, 0), argc > 1 ? argc - 1 : 0, argc > 1 ? argv + 1 : 0);
}

static JSValue bi_function_apply(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue arg_array = fjs_arg(argc, argv, 1);
    JSValue this_arg = fjs_arg(argc, argv, 0);
    JSValue result = JS_UNDEF;
    u32 list_argc = 0;
    JSValue *list_argv = 0;
    u32 saved_top = vm->stack_top;
    (void)new_target;
    if (!fjs_is_callable(this_val)) {
        fjs_throw_type_error(vm, "Function.prototype.apply called on non-function");
        return JS_EXC;
    }
    if (JS_IS_UNDEF(arg_array) || JS_IS_NULL(arg_array)) {
        return fjs_callv(vm, this_val, this_arg, 0, 0);
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &this_val);
    FJS_HANDLE(vm, &this_arg);
    if (fjs_create_list_from_array_like(vm, arg_array, 0, &list_argc, &list_argv) != FJS_OK) {
        result = JS_EXC;
    } else {
        result = fjs_callv(vm, this_val, this_arg, (int)list_argc, list_argv);
    }
    FJS_HANDLE_SCOPE_END(vm);
    vm->stack_top = saved_top;
    return result;
}

static JSValue bi_function_bind(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)new_target;
    if (!fjs_is_callable(this_val)) {
        fjs_throw_type_error(vm, "Function.prototype.bind called on non-function");
        return JS_EXC;
    }
    return fjs_function_new_bound(vm, this_val, fjs_arg(argc, argv, 0), argc > 1 ? (u32)(argc - 1) : 0,
                                  argc > 1 ? argv + 1 : 0);
}

static const char native_source[] = "function () { [native code] }";

/* Function.prototype.toString: source text for ECMAScript functions, the
 * native marker for everything else callable. */
static JSValue bi_function_to_string(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    FjsStrBuilder sb;
    JSValue result = JS_UNDEF;
    int ok = 1;
    (void)argc;
    (void)argv;
    (void)new_target;
    if (!fjs_is_callable(this_val)) {
        fjs_throw_type_error(vm, "Function.prototype.toString requires that 'this' be a Function");
        return JS_EXC;
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &this_val);
    fjs_sb_init(&sb);
    if (FJS_CELL_TYPE(this_val) == FJS_T_FUNCTION) {
        FjsFunction *fn = (FjsFunction *)JS_PTR(this_val);
        if (fn->fn_flags & FJS_FN_BOUND) {
            ok = fjs_sb_push_ascii(&sb, native_source, 29);
        } else if (fn->native) {
            JSValue name = fjs_function_name_value(vm, &fn->obj);
            ok = fjs_sb_push_ascii(&sb, "function ", 9);
            if (ok && JS_IS_STRING(name)) {
                ok = fjs_sb_push_string(vm, &sb, (FjsString *)JS_PTR(name));
            }
            if (ok) {
                ok = fjs_sb_push_ascii(&sb, "() { [native code] }", 20);
            }
        } else if (fn->code && fn->code->exec) {
            FjsCodeBlock *code = fn->code;
            u32 start = code->src_start;
            u32 end = code->src_end;
            ok = end >= start && end <= code->exec->source_len;
            if (ok) {
                ok = fjs_sb_push_ascii(&sb, (const char *)code->exec->source + start, end - start);
            }
        } else {
            ok = fjs_sb_push_ascii(&sb, native_source, 29);
        }
    } else {
        ok = fjs_sb_push_ascii(&sb, native_source, 29);
    }
    if (ok) {
        result = fjs_sb_finish(vm, &sb);
        if (result == JS_EMPTY) {
            fjs_vm_raise_oom(vm);
            result = JS_EXC;
        }
    } else {
        fjs_sb_free(&sb);
        fjs_vm_raise_oom(vm);
        result = JS_EXC;
    }
    FJS_HANDLE_SCOPE_END(vm);
    return result;
}

static JSValue bi_function_has_instance(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    int is = 0;
    (void)new_target;
    if (!fjs_is_callable(this_val)) {
        fjs_throw_type_error(vm, "Function.prototype[@@hasInstance] called on non-function");
        return JS_EXC;
    }
    if (fjs_ordinary_has_instance(vm, this_val, fjs_arg(argc, argv, 0), &is) != FJS_OK) {
        return JS_EXC;
    }
    return is ? JS_TRUE : JS_FALSE;
}

/* %ThrowTypeError% */
static JSValue bi_throw_type_error(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    (void)argc;
    (void)argv;
    (void)new_target;
    fjs_throw_type_error(vm, "'caller', 'callee', and 'arguments' properties may not be accessed on strict mode "
                              "functions or the arguments objects for calls to them");
    return JS_EXC;
}

/* ---- installation ---- */

int fjs_init_object(FjsVM *vm) {
    FjsObject *proto = vm->intr.object_prototype;
    FjsObject *ctor;
    u32 attrs = PROP_WRITABLE | PROP_CONFIGURABLE;
    JSValue c = fjs_def_function(vm, vm->global_object, "Object", 1, attrs, bi_object);
    if (c == JS_EMPTY) {
        return FJS_EXCEPTION;
    }
    ctor = FJS_OBJ(c);
    ctor->flags |= OBJ_CONSTRUCTOR;
    vm->intr.object_function = ctor;
    /* the "prototype" property is %Object.prototype% itself */
    fjs_def_value(vm, ctor, "prototype", JS_BOX_PTR(proto), PROP_WRITABLE);
    fjs_def_value(vm, proto, "constructor", c, attrs);
    fjs_def_function(vm, ctor, "assign", 2, attrs, bi_object_assign);
    fjs_def_function(vm, ctor, "create", 2, attrs, bi_object_create);
    fjs_def_function(vm, ctor, "defineProperties", 2, attrs, bi_object_define_properties);
    fjs_def_function(vm, ctor, "defineProperty", 3, attrs, bi_object_define_property);
    fjs_def_function(vm, ctor, "freeze", 1, attrs, bi_object_freeze);
    fjs_def_function(vm, ctor, "getOwnPropertyDescriptor", 2, attrs, bi_object_get_own_property_descriptor);
    fjs_def_function(vm, ctor, "getOwnPropertyDescriptors", 1, attrs, bi_object_get_own_property_descriptors);
    fjs_def_function(vm, ctor, "getOwnPropertyNames", 1, attrs, bi_object_get_own_property_names);
    fjs_def_function(vm, ctor, "getOwnPropertySymbols", 1, attrs, bi_object_get_own_property_symbols);
    fjs_def_function(vm, ctor, "getPrototypeOf", 1, attrs, bi_object_get_prototype_of);
    fjs_def_function(vm, ctor, "hasOwn", 2, attrs, bi_object_has_own);
    fjs_def_function(vm, ctor, "is", 2, attrs, bi_object_is);
    fjs_def_function(vm, ctor, "isExtensible", 1, attrs, bi_object_is_extensible);
    fjs_def_function(vm, ctor, "isFrozen", 1, attrs, bi_object_is_frozen);
    fjs_def_function(vm, ctor, "isSealed", 1, attrs, bi_object_is_sealed);
    fjs_def_function(vm, ctor, "keys", 1, attrs, bi_object_keys);
    fjs_def_function(vm, ctor, "preventExtensions", 1, attrs, bi_object_prevent_extensions);
    fjs_def_function(vm, ctor, "seal", 1, attrs, bi_object_seal);
    fjs_def_function(vm, ctor, "setPrototypeOf", 2, attrs, bi_object_set_prototype_of);
    fjs_def_function(vm, ctor, "values", 1, attrs, bi_object_values);
    fjs_def_function(vm, ctor, "entries", 1, attrs, bi_object_entries);

    fjs_def_method(vm, proto, "hasOwnProperty", 1, bi_proto_has_own_property);
    fjs_def_method(vm, proto, "isPrototypeOf", 1, bi_proto_is_prototype_of);
    fjs_def_method(vm, proto, "propertyIsEnumerable", 1, bi_proto_property_is_enumerable);
    fjs_def_method(vm, proto, "toLocaleString", 0, bi_proto_to_locale_string);
    fjs_def_method(vm, proto, "toString", 0, bi_proto_to_string);
    fjs_def_method(vm, proto, "valueOf", 0, bi_proto_value_of);
    fjs_def_method(vm, proto, "__defineGetter__", 2, bi_proto_define_getter);
    fjs_def_method(vm, proto, "__defineSetter__", 2, bi_proto_define_setter);
    fjs_def_method(vm, proto, "__lookupGetter__", 1, bi_proto_lookup_getter);
    fjs_def_method(vm, proto, "__lookupSetter__", 1, bi_proto_lookup_setter);
    fjs_def_accessor(vm, proto, "__proto__", bi_proto_get_proto, bi_proto_set_proto);
    return FJS_OK;
}

int fjs_init_function(FjsVM *vm) {
    FjsObject *fp = vm->intr.function_prototype;
    FjsObject *ctor;
    JSValue c;
    JSValue tte;
    u32 attrs = PROP_WRITABLE | PROP_CONFIGURABLE;
    c = fjs_def_function(vm, vm->global_object, "Function", 1, attrs, bi_function);
    if (c == JS_EMPTY) {
        return FJS_EXCEPTION;
    }
    ctor = FJS_OBJ(c);
    ctor->flags |= OBJ_CONSTRUCTOR;
    vm->intr.function_function = ctor;
    fjs_def_value(vm, ctor, "prototype", JS_BOX_PTR(fp), PROP_WRITABLE);
    fjs_def_value(vm, fp, "constructor", c, attrs);
    fjs_def_method(vm, fp, "call", 1, bi_function_call);
    fjs_def_method(vm, fp, "apply", 2, bi_function_apply);
    fjs_def_method(vm, fp, "bind", 1, bi_function_bind);
    fjs_def_method(vm, fp, "toString", 0, bi_function_to_string);
    fjs_def_function_key(vm, fp, FJS_SYM_KEY(vm, sym_has_instance), 1, 0, bi_function_has_instance,
                          "[Symbol.hasInstance]");
    tte = fjs_function_new_native(vm, bi_throw_type_error, "", 0);
    if (tte == JS_EMPTY) {
        return FJS_EXCEPTION;
    }
    FJS_OBJ(tte)->flags &= (u32)~OBJ_EXTENSIBLE;
    vm->intr.throw_type_error = FJS_OBJ(tte);
    return FJS_OK;
}
