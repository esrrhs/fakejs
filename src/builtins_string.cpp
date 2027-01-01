/* String exotic objects (StringCreate and their internal methods). The
 * String constructor and prototype methods are installed alongside. */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

/* StringGetOwnProperty: the real own property, else the code unit at an
 * index below the string length. */
static int string_virtual_desc(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    FjsPrimitiveWrapper *w = (FjsPrimitiveWrapper *)obj;
    FjsString *s;
    u32 index = fjs_key_index(vm, key);
    if (index == FJS_KEY_NOT_INDEX || !JS_IS_STRING(w->value)) {
        return 0;
    }
    s = (FjsString *)JS_PTR(w->value);
    fjs_string_flatten(vm, s);
    if (index >= s->length) {
        return 0;
    }
    fjs_desc_fill(desc, fjs_string_char_at_value(vm, s, index), PROP_ENUMERABLE, 0);
    return 1;
}

static int string_get_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    int has = fjs_ordinary_ops()->get_own(vm, obj, key, desc);
    if (has) {
        return has;
    }
    return string_virtual_desc(vm, obj, key, desc);
}

static int string_define_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    FjsPropDesc virt;
    if (string_virtual_desc(vm, obj, key, &virt)) {
        return fjs_desc_is_compatible(desc, &virt);
    }
    return fjs_ordinary_ops()->define_own(vm, obj, key, desc);
}

/* indices below the length, then other index properties, then strings and
 * symbols in creation order */
static int string_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list) {
    FjsPrimitiveWrapper *w = (FjsPrimitiveWrapper *)obj;
    FjsString *s = (FjsString *)JS_PTR(w->value);
    FjsKeyList rest;
    u32 i;
    int r = FJS_OK;
    rest.keys = 0;
    rest.count = 0;
    rest.capacity = 0;
    for (i = 0; i < s->length; i++) {
        if (fjs_key_list_push(vm, list, fjs_key_from_index(vm, i)) != FJS_OK) {
            return FJS_EXCEPTION;
        }
    }
    if (fjs_ordinary_ops()->own_keys(vm, obj, &rest) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    /* the ordinary list repeats the indices: keep those >= length first,
     * then the named properties in their original order */
    for (i = 0; i < rest.count && r == FJS_OK; i++) {
        u32 index = fjs_key_index(vm, rest.keys[i]);
        if (index != FJS_KEY_NOT_INDEX && index >= s->length && fjs_key_list_push(vm, list, rest.keys[i]) != FJS_OK) {
            r = FJS_EXCEPTION;
        }
    }
    for (i = 0; i < rest.count && r == FJS_OK; i++) {
        if (fjs_key_index(vm, rest.keys[i]) == FJS_KEY_NOT_INDEX && fjs_key_list_push(vm, list, rest.keys[i]) != FJS_OK) {
            r = FJS_EXCEPTION;
        }
    }
    fjs_key_list_free(&rest);
    return r;
}

static int never_plain(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    (void)obj;
    return 0;
}

const FjsExoticOps fjs_ops_string = {
    string_get_own, string_define_own, fjs_ordinary_get, fjs_ordinary_set, fjs_ordinary_has,
    fjs_ordinary_delete, string_own_keys, fjs_ordinary_get_proto, fjs_ordinary_set_proto,
    fjs_ordinary_is_extensible, fjs_ordinary_prevent_extensions, never_plain
};

JSValue fjs_string_object_new(FjsVM *vm, JSValue string_value) {
    FjsObject *proto = vm->intr.string_prototype ? vm->intr.string_prototype : vm->intr.object_prototype;
    JSValue obj = fjs_wrapper_new(vm, FJS_T_WRAPPER, string_value, proto);
    FjsString *s = (FjsString *)JS_PTR(string_value);
    if (obj == JS_EXC) {
        return JS_EXC;
    }
    FJS_OBJ(obj)->flags |= OBJ_STRING_WRAPPER;
    fjs_string_flatten(vm, s);
    if (fjs_object_define_data(vm, FJS_OBJ(obj), vm->wk[FJS_WK_length], fjs_number_from_u32(s->length), 0) != FJS_OK) {
        fjs_vm_raise_oom(vm);
        return JS_EXC;
    }
    return obj;
}
