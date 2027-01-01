/* Host objects: objects whose behaviour is implemented by the embedder
 * through an FjsHostObjectClass. Every callback may be NULL, which means
 * the ordinary object behaviour applies. */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

static FjsHostData *host_data_of(FjsObject *obj) {
    return ((FjsHostObject *)obj)->host;
}

/* [[Get]]: the host callback, else the ordinary lookup. */
static int host_get(FjsVM *vm, FjsObject *obj, u32 key, JSValue receiver, JSValue *out) {
    FjsHostData *hd = host_data_of(obj);
    if (hd->cls->get) {
        fjs_value result = 0;
        int r = hd->cls->get(vm, hd->user_data, fjs_key_value(vm, key), &result);
        if (r == 1) {
            *out = result;
            return FJS_OK;
        }
        if (r != 0) {
            return FJS_EXCEPTION;
        }
    }
    return fjs_ordinary_get(vm, obj, key, receiver, out);
}

static int host_set(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, JSValue receiver) {
    FjsHostData *hd = host_data_of(obj);
    if (hd->cls->set) {
        int r = hd->cls->set(vm, hd->user_data, fjs_key_value(vm, key), value);
        if (r == 1) {
            return 1;
        }
        if (r != 0) {
            return FJS_EXCEPTION;
        }
    }
    return fjs_ordinary_set(vm, obj, key, value, receiver);
}

static int host_has(FjsVM *vm, FjsObject *obj, u32 key) {
    FjsHostData *hd = host_data_of(obj);
    if (hd->cls->has) {
        int r = hd->cls->has(vm, hd->user_data, fjs_key_value(vm, key));
        if (r == 1 || r == 0) {
            return r;
        }
        return FJS_EXCEPTION;
    }
    if (hd->cls->get) {
        JSValue out = JS_UNDEF;
        int r = hd->cls->get(vm, hd->user_data, fjs_key_value(vm, key), &out);
        if (r == 1) {
            return 1;
        }
        if (r != 0) {
            return FJS_EXCEPTION;
        }
    }
    return fjs_ordinary_has(vm, obj, key);
}

static int host_delete(FjsVM *vm, FjsObject *obj, u32 key) {
    FjsHostData *hd = host_data_of(obj);
    if (hd->cls->delete_property) {
        int deleted = 0;
        int r = hd->cls->delete_property(vm, hd->user_data, fjs_key_value(vm, key), &deleted);
        if (r != FJS_OK) {
            return FJS_EXCEPTION;
        }
        if (deleted) {
            return 1;
        }
        /* still an own property? the ordinary delete decides */
    }
    return fjs_ordinary_delete(vm, obj, key);
}

/* Own keys reported by the host come first, then the real properties. */
static int host_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list) {
    FjsHostData *hd = host_data_of(obj);
    u32 i;
    int r = FJS_OK;
    if (hd->cls->own_keys) {
        u32 base = vm->host_keys_count;
        if (hd->cls->own_keys(vm, hd->user_data) != FJS_OK) {
            vm->host_keys_count = base;
            return FJS_EXCEPTION;
        }
        for (i = base; i < vm->host_keys_count && r == FJS_OK; i++) {
            JSValue k = vm->host_keys_buffer[i];
            if (JS_IS_STRING(k) || JS_IS_SYMBOL(k)) {
                u32 key = fjs_key_from_value(vm, k);
                if (key == 0) {
                    fjs_vm_raise_oom(vm);
                    r = FJS_EXCEPTION;
                } else if (fjs_key_list_push(vm, list, key) != FJS_OK) {
                    r = FJS_EXCEPTION;
                }
            } else {
                fjs_throw_type_error(vm, "Host key is not a string or symbol");
                r = FJS_EXCEPTION;
            }
        }
        vm->host_keys_count = base;
    }
    if (r == FJS_OK) {
        r = fjs_ordinary_own_keys(vm, obj, list);
    }
    return r;
}

static int host_get_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    FjsHostData *hd = host_data_of(obj);
    if (hd->cls->get_own_property_descriptor) {
        fjs_value desc_obj = 0;
        int r = hd->cls->get_own_property_descriptor(vm, hd->user_data, fjs_key_value(vm, key), &desc_obj);
        if (r == 1) {
            JSValue d = desc_obj;
            if (!JS_IS_OBJECT(d)) {
                fjs_throw_type_error(vm, "Host property descriptor is not an object");
            return FJS_EXCEPTION;
            }
            return fjs_desc_from_object(vm, d, desc) == FJS_OK ? 1 : FJS_EXCEPTION;
        }
        if (r != 0) {
            return FJS_EXCEPTION;
        }
    }
    return fjs_ordinary_get_own(vm, obj, key, desc);
}

static int host_never(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    (void)obj;
    return 0;
}

const FjsExoticOps fjs_ops_host = {
    host_get_own, fjs_ordinary_define_own, host_get, host_set, host_has, host_delete, host_own_keys,
    fjs_ordinary_get_proto, fjs_ordinary_set_proto, fjs_ordinary_is_extensible, fjs_ordinary_prevent_extensions,
    host_never
};

/* [[Call]] / [[Construct]] of host objects. */
JSValue fjs_host_object_call(FjsVM *vm, FjsObject *obj, JSValue this_arg, int argc, JSValue *argv, JSValue new_target) {
    FjsHostData *hd = host_data_of(obj);
    fjs_value out = 0;
    int is_construct = new_target != JS_UNDEF;
    int r;
    if (is_construct) {
        if (hd->cls->construct == 0) {
            fjs_throw_type_error(vm, "Host object is not a constructor");
            return JS_EXC;
        }
        r = hd->cls->construct(vm, hd->user_data, argc, argv, new_target, &out);
    } else {
        if (hd->cls->call == 0) {
            fjs_throw_type_error(vm, "Host object is not a function");
            return JS_EXC;
        }
        r = hd->cls->call(vm, hd->user_data, this_arg, argc, argv, &out);
    }
    if (r != FJS_OK) {
        if (!vm->pending_exception_set) {
            fjs_throw_error(vm, "Error", "host callback failed");
        }
        return JS_EXC;
    }
    return out;
}

void fjs_host_finalize(FjsVM *vm, FjsObject *obj) {
    FjsHostObject *ho = (FjsHostObject *)obj;
    FjsHostData *hd = ho->host;
    if (hd == 0) {
        return;
    }
    if (hd->cls->finalize) {
        hd->cls->finalize(vm, hd->user_data);
    }
    fjs_pal_free(hd);
    ho->host = 0;
}

JSValue fjs_host_object_new(FjsVM *vm, const FjsHostObjectClass *cls, void *user_data, FjsObject *proto) {
    FjsHostObject *ho = (FjsHostObject *)fjs_object_alloc(vm, FJS_T_HOST, (u32)sizeof(FjsHostObject), 4, proto);
    FjsHostData *hd;
    if (ho == 0) {
        return JS_EMPTY;
    }
    hd = (FjsHostData *)fjs_pal_alloc((unsigned long)sizeof(FjsHostData));
    if (hd == 0) {
        fjs_vm_raise_oom(vm);
        return JS_EMPTY;
    }
    hd->cls = cls;
    hd->user_data = user_data;
    hd->prototype = JS_UNDEF;
    ho->host = hd;
    ho->obj.flags |= OBJ_HOST;
    if (cls->call) {
        ho->obj.flags |= OBJ_CALLABLE;
    }
    if (cls->construct) {
        ho->obj.flags |= OBJ_CONSTRUCTOR;
    }
    vm->host_object_count++;
    return JS_BOX_PTR(ho);
}

void *fjs_host_object_data(FjsObject *obj) {
    return obj->cell.type == FJS_T_HOST && ((FjsHostObject *)obj)->host ? ((FjsHostObject *)obj)->host->user_data : 0;
}

const FjsHostObjectClass *fjs_host_object_class(FjsObject *obj) {
    return obj->cell.type == FJS_T_HOST && ((FjsHostObject *)obj)->host ? ((FjsHostObject *)obj)->host->cls : 0;
}

void fjs_host_push_key(FjsVM *vm, JSValue key) {
    if (vm->host_keys_count >= vm->host_keys_capacity) {
        u32 ncap = vm->host_keys_capacity ? vm->host_keys_capacity * 2 : 16;
        JSValue *nk = (JSValue *)fjs_pal_realloc(vm->host_keys_buffer, (unsigned long)ncap * sizeof(JSValue));
        if (nk == 0) {
            fjs_vm_raise_oom(vm);
            return;
        }
        vm->host_keys_buffer = nk;
        vm->host_keys_capacity = ncap;
    }
    vm->host_keys_buffer[vm->host_keys_count++] = key;
}

