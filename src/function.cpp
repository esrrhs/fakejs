/* Function objects, closures, bound functions and environments.
 *
 * A function object is an FjsFunction (an object with extra header fields);
 * native functions carry an FjsBuiltin, ECMAScript functions a code block
 * plus the environment they close over. Bound functions keep their bound
 * arguments inline after the header, so property slots follow them.
 *
 * Environments are cells whose value slots are inline; a shared, reference
 * counted FjsScopeDesc names the slots. Slots hold JS_EMPTY while the
 * binding is in its temporal dead zone.
 */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

/* ---- scope descriptions ---- */

FjsScopeDesc *fjs_scope_desc_new(FjsVM *vm, u32 capacity) {
    FjsScopeDesc *d = (FjsScopeDesc *)fjs_pal_alloc((unsigned long)sizeof(FjsScopeDesc));
    if (d == 0) {
        fjs_vm_raise_oom(vm);
        return 0;
    }
    memset(d, 0, sizeof(FjsScopeDesc));
    d->refcount = 1;
    d->capacity = capacity;
    if (capacity) {
        d->names = (u32 *)fjs_pal_alloc((unsigned long)capacity * sizeof(u32));
        if (d->names == 0) {
            fjs_pal_free(d);
            fjs_vm_raise_oom(vm);
            return 0;
        }
    }
    return d;
}

void fjs_scope_desc_release(FjsScopeDesc *d) {
    if (d == 0) {
        return;
    }
    if (--d->refcount == 0) {
        fjs_pal_free(d->names);
        fjs_pal_free(d);
    }
}

int fjs_scope_desc_push(FjsVM *vm, FjsScopeDesc *d, u32 key) {
    if (d->count >= d->capacity) {
        u32 ncap = d->capacity ? d->capacity * 2 : 8;
        u32 *nn = (u32 *)fjs_pal_realloc(d->names, (unsigned long)ncap * sizeof(u32));
        if (nn == 0) {
            fjs_vm_raise_oom(vm);
            return FJS_EXCEPTION;
        }
        d->names = nn;
        d->capacity = ncap;
    }
    d->names[d->count++] = key;
    return FJS_OK;
}

int fjs_scope_desc_find(FjsScopeDesc *d, u32 key) {
    u32 i;
    for (i = d->count; i-- > 0;) {
        if (d->names[i] == key) {
            return (int)i;
        }
    }
    return -1;
}

/* ---- environments ---- */

FjsEnv *fjs_env_new(FjsVM *vm, int kind, FjsScopeDesc *desc, FjsEnv *parent, u32 n_slots) {
    FjsEnv *env = (FjsEnv *)fjs_gc_alloc(vm, FJS_T_ENV, FJS_OFFSETOF(FjsEnv, inline_slots) + n_slots * (u32)sizeof(JSValue));
    u32 i;
    if (env == 0) {
        fjs_vm_raise_oom(vm);
        return 0;
    }
    env->kind = (u8)kind;
    env->desc = desc;
    if (desc) {
        desc->refcount++;
    }
    env->n_slots = n_slots;
    env->capacity = n_slots;
    env->slots = env->inline_slots;
    env->slots_inline = 1;
    for (i = 0; i < n_slots; i++) {
        env->slots[i] = JS_EMPTY;
    }
    if (parent) {
        fjs_gc_store_cell(vm, &env->cell, (void **)&env->parent, &parent->cell);
    }
    return env;
}

FjsEnv *fjs_env_with(FjsVM *vm, FjsObject *obj, FjsEnv *parent) {
    FjsEnv *env = fjs_env_new(vm, ENV_OBJECT, 0, parent, 0);
    if (env == 0) {
        return 0;
    }
    fjs_gc_store_cell(vm, &env->cell, (void **)&env->with_obj, &obj->cell);
    return env;
}

void fjs_env_free(FjsVM *vm, FjsEnv *env) {
    (void)vm;
    fjs_scope_desc_release(env->desc);
    env->desc = 0;
    if (!env->slots_inline) {
        fjs_pal_free(env->slots);
        env->slots = 0;
    }
}

JSValue fjs_env_get(FjsEnv *env, u32 slot) {
    return env->slots[slot];
}

void fjs_env_set(FjsVM *vm, FjsEnv *env, u32 slot, JSValue v) {
    fjs_gc_store(vm, &env->cell, &env->slots[slot], v);
}

/* Gives `env` its own, larger slot storage when the slots are not inline. */
static int env_grow(FjsVM *vm, FjsEnv *env, u32 ncap) {
    JSValue *ns = (JSValue *)fjs_pal_alloc((unsigned long)ncap * sizeof(JSValue));
    u32 i;
    if (ns == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    if (env->n_slots) {
        memcpy(ns, env->slots, (size_t)env->n_slots * sizeof(JSValue));
    }
    for (i = env->n_slots; i < ncap; i++) {
        ns[i] = JS_EMPTY;
    }
    if (!env->slots_inline) {
        fjs_pal_free(env->slots);
    }
    env->slots = ns;
    env->slots_inline = 0;
    env->capacity = ncap;
    return FJS_OK;
}

int fjs_scope_desc_make_private(FjsVM *vm, FjsEnv *env) {
    FjsScopeDesc *copy;
    if (env->desc == 0 || env->desc->refcount == 1) {
        return FJS_OK;
    }
    copy = fjs_scope_desc_new(vm, env->desc->count ? env->desc->count : 8);
    if (copy == 0) {
        return FJS_EXCEPTION;
    }
    if (env->desc->count) {
        memcpy(copy->names, env->desc->names, (size_t)env->desc->count * sizeof(u32));
    }
    copy->count = env->desc->count;
    copy->is_function_var_scope = env->desc->is_function_var_scope;
    copy->is_global_lex = env->desc->is_global_lex;
    fjs_scope_desc_release(env->desc);
    env->desc = copy;
    return FJS_OK;
}

/* Adds a binding to one environment (var bindings introduced by a direct
 * eval). The slot starts EMPTY; the caller initializes it. */
int fjs_env_add_slot(FjsVM *vm, FjsEnv *env, u32 key, u32 *out_slot) {
    if (env->kind == ENV_OBJECT) {
        return FJS_INVALID_ARGUMENT;
    }
    if (env->desc == 0) {
        env->desc = fjs_scope_desc_new(vm, 4);
        if (env->desc == 0) {
            return FJS_EXCEPTION;
        }
    } else if (fjs_scope_desc_make_private(vm, env) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (env->n_slots >= env->capacity) {
        u32 ncap = env->capacity ? env->capacity * 2 : 8;
        if (env_grow(vm, env, ncap) != FJS_OK) {
            return FJS_EXCEPTION;
        }
    }
    if (fjs_scope_desc_push(vm, env->desc, key) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    env->n_slots++;
    *out_slot = env->desc->count - 1;
    return FJS_OK;
}

int fjs_env_resolve(FjsVM *vm, FjsEnv *env, u32 key, FjsEnv **out_env, u32 *out_slot) {
    (void)vm;
    for (; env; env = env->parent) {
        if (env->kind != ENV_OBJECT && env->desc) {
            int i = fjs_scope_desc_find(env->desc, key);
            if (i >= 0) {
                *out_env = env;
                *out_slot = (u32)i;
                return 1;
            }
        }
    }
    return 0;
}

/* ---- function objects ---- */

static JSValue function_alloc(FjsVM *vm, u32 extra_bytes, FjsObject *proto) {
    FjsFunction *f = (FjsFunction *)fjs_object_alloc(vm, FJS_T_FUNCTION, (u32)sizeof(FjsFunction) + extra_bytes, 4, proto);
    if (f == 0) {
        return JS_EMPTY;
    }
    f->obj.flags |= OBJ_CALLABLE;
    f->home_object = JS_UNDEF;
    f->bound_target = JS_UNDEF;
    f->bound_this = JS_UNDEF;
    f->bound_args = 0;
    return JS_BOX_PTR(f);
}

int fjs_function_set_name(FjsVM *vm, FjsObject *fn, JSValue name) {
    JSValue value = name;
    JSValue boxed = JS_BOX_PTR(fn);
    int r;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &value);
    FJS_HANDLE(vm, &boxed);
    if (JS_IS_SYMBOL(value)) {
        FjsSymbol *sym = (FjsSymbol *)JS_PTR(value);
        FjsStrBuilder sb;
        fjs_sb_init(&sb);
        if (!fjs_sb_push_ascii(&sb, "[", 1)) {
            fjs_sb_free(&sb);
            value = JS_EMPTY;
        } else {
            if (JS_IS_STRING(sym->description)) {
                fjs_sb_push_string(vm, &sb, (FjsString *)JS_PTR(sym->description));
            }
            fjs_sb_push_ascii(&sb, "]", 1);
            value = fjs_sb_finish(vm, &sb);
        }
    }
    if (value == JS_EMPTY) {
        r = FJS_EXCEPTION;
        fjs_vm_raise_oom(vm);
    } else {
        r = fjs_object_define_data(vm, fn, vm->wk[FJS_WK_name], value, PROP_CONFIGURABLE);
    }
    FJS_HANDLE_SCOPE_END(vm);
    return r;
}

int fjs_function_set_name_cstr(FjsVM *vm, FjsObject *fn, const char *name) {
    JSValue nv = fjs_string_from_cstr(vm, name);
    if (nv == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    return fjs_function_set_name(vm, fn, nv);
}

int fjs_function_set_length(FjsVM *vm, FjsObject *fn, int length) {
    return fjs_object_define_data(vm, fn, vm->wk[FJS_WK_length],
                                  length >= 0 ? JS_FROM_INT(length) : fjs_box_double(fjs_unbox_double(JS_POS_INF)),
                                  PROP_CONFIGURABLE);
}

JSValue fjs_function_new_native(FjsVM *vm, FjsBuiltin fn, const char *name, int length) {
    JSValue fv = function_alloc(vm, 0, vm->intr.function_prototype);
    if (fv == JS_EMPTY) {
        return JS_EMPTY;
    }
    ((FjsFunction *)JS_PTR(fv))->native = fn;
    if (fjs_function_set_name_cstr(vm, FJS_OBJ(fv), name) != FJS_OK
        || fjs_function_set_length(vm, FJS_OBJ(fv), length) != FJS_OK) {
        return JS_EMPTY;
    }
    return fv;
}

JSValue fjs_function_new_js(FjsVM *vm, FjsCodeBlock *code, FjsEnv *env, FjsObject *proto) {
    FjsFunction *f;
    JSValue fv = function_alloc(vm, 0, proto ? proto : vm->intr.function_prototype);
    u32 cf;
    if (fv == JS_EMPTY) {
        return JS_EMPTY;
    }
    f = (FjsFunction *)JS_PTR(fv);
    cf = code->flags;
    f->code = code;
    fjs_gc_store_cell(vm, &f->obj.cell, (void **)&f->code, &code->cell);
    fjs_gc_store_cell(vm, &f->obj.cell, (void **)&f->env, env ? &env->cell : 0);
    if (cf & CODE_STRICT) f->fn_flags |= FJS_FN_STRICT;
    if (cf & CODE_ARROW) f->fn_flags |= FJS_FN_ARROW;
    if (cf & CODE_CLASS_CTOR) f->fn_flags |= FJS_FN_CLASS_CTOR;
    if (cf & CODE_ASYNC) f->fn_flags |= FJS_FN_ASYNC;
    if (cf & CODE_GENERATOR) f->fn_flags |= FJS_FN_GENERATOR;
    /* arrow functions, methods, accessors, class field initializers and
     * async/generator functions are not constructors */
    if (!(cf & (CODE_ARROW | CODE_METHOD | CODE_GETTER | CODE_SETTER | CODE_CLASS_FIELD_INIT | CODE_CLASS_STATIC_INIT
                | CODE_ASYNC | CODE_GENERATOR))) {
        f->obj.flags |= OBJ_CONSTRUCTOR;
    }
    if (code->name_key) {
        JSValue nv = fjs_key_value(vm, code->name_key);
        if (fjs_function_set_name(vm, &f->obj, nv) != FJS_OK) {
            return JS_EMPTY;
        }
    }
    if (fjs_function_set_length(vm, &f->obj, code->expected_length > 0x7fffffffu ? -1 : (int)code->expected_length) != FJS_OK) {
        return JS_EMPTY;
    }
    return fv;
}

/* The prototype property created by MakeConstructor. */
int fjs_function_make_constructor(FjsVM *vm, FjsObject *fn, int writable_proto) {
    JSValue proto = fjs_object_new(vm, vm->intr.object_prototype);
    u8 attrs = (u8)(writable_proto ? PROP_WRITABLE : 0);
    int r;
    if (proto == JS_EMPTY) {
        return FJS_EXCEPTION;
    }
    {
        FJS_HANDLE_SCOPE(vm);
        FJS_HANDLE(vm, &proto);
        r = fjs_object_put(vm, FJS_OBJ(proto), vm->wk[FJS_WK_constructor], JS_BOX_PTR(fn));
        if (r == FJS_OK) {
            r = fjs_object_define_data(vm, fn, vm->wk[FJS_WK_prototype], proto, attrs);
        }
        FJS_HANDLE_SCOPE_END(vm);
    }
    if (r != FJS_OK) {
        fjs_vm_raise_oom(vm);
    }
    return r;
}

JSValue fjs_function_new_bound(FjsVM *vm, JSValue target, JSValue this_arg, u32 argc, const JSValue *argv) {
    JSValue fv = JS_EMPTY;
    JSValue target_proto = JS_NULL;
    JSValue name = JS_UNDEF;
    FjsFunction *f;
    FjsFunction *tf = (FjsFunction *)JS_PTR(target);
    FjsPropDesc desc;
    FjsStrBuilder sb;
    double d = 0.0;
    int has_length = 0;
    long long len = 0;
    u32 i;
    int r;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &target);
    FJS_HANDLE(vm, &this_arg);
    FJS_HANDLE(vm, &target_proto);
    FJS_HANDLE(vm, &name);
    FJS_HANDLE(vm, &fv);
    /* proto = target.[[GetPrototypeOf]]() */
    if (fjs_object_get_prototype(vm, &tf->obj, &target_proto) != FJS_OK) {
        fv = JS_EXC;
    } else if ((r = fjs_object_get_own(vm, &tf->obj, vm->wk[FJS_WK_length], &desc)) == FJS_EXCEPTION) {
        fv = JS_EXC;
    } else {
        if (r && !desc.is_accessor && fjs_to_integer_or_inf(vm, desc.value, &d) != FJS_OK) {
            fv = JS_EXC;
        } else if (r && !desc.is_accessor && d < 1e300 && d > -1e300) {
            has_length = 1;
            len = (long long)d - (long long)argc;
            if (len < 0) {
                len = 0;
            }
        }
    }
    if (fv != JS_EXC) {
        /* name = "bound " + target.name */
        JSValue tn = fjs_get_value(vm, target, vm->wk[FJS_WK_name]);
        if (tn == JS_EXC) {
            fv = JS_EXC;
        } else if (JS_IS_STRING(tn)) {
            fjs_sb_init(&sb);
            if (fjs_sb_push_ascii(&sb, "bound ", 6)) {
                fjs_sb_push_string(vm, &sb, (FjsString *)JS_PTR(tn));
                name = fjs_sb_finish(vm, &sb);
            } else {
                fjs_sb_free(&sb);
                name = JS_EMPTY;
            }
            if (name == JS_EMPTY) {
                fv = JS_EMPTY;
            }
        }
    }
    if (fv != JS_EXC && fv != JS_EMPTY) {
        fv = function_alloc(vm, argc * (u32)sizeof(JSValue),
                            JS_IS_OBJECT(target_proto) ? FJS_OBJ(target_proto) : vm->intr.function_prototype);
    }
    if (JS_IS_OBJECT(fv)) {
        f = (FjsFunction *)JS_PTR(fv);
        f->fn_flags |= FJS_FN_BOUND;
        if (tf->obj.flags & OBJ_CONSTRUCTOR) {
            f->obj.flags |= OBJ_CONSTRUCTOR;
        }
        f->bound_this = this_arg;
        f->bound_target = target;
        f->bound_argc = argc;
        f->bound_args = argc ? (JSValue *)((char *)f + sizeof(FjsFunction)) : 0;
        for (i = 0; i < argc; i++) {
            f->bound_args[i] = argv[i];
        }
        r = FJS_OK;
        if (name != JS_UNDEF) {
            r = fjs_function_set_name(vm, &f->obj, name);
        }
        if (r == FJS_OK
            && fjs_object_define_data(vm, &f->obj, vm->wk[FJS_WK_length],
                                      has_length ? fjs_number_from_i64(len) : JS_FROM_INT(0), PROP_CONFIGURABLE) != FJS_OK) {
            r = FJS_EXCEPTION;
        }
        if (r != FJS_OK) {
            fv = JS_EMPTY;
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return fv;
}

/* GetPrototypeFromConstructor (single realm: the fallback is the running
 * realm's intrinsic). */
int fjs_proto_from_ctor(FjsVM *vm, JSValue ctor, FjsObject *default_proto, FjsObject **out) {
    JSValue proto = fjs_get_value(vm, ctor, vm->wk[FJS_WK_prototype]);
    if (proto == JS_EXC) {
        return FJS_EXCEPTION;
    }
    if (JS_IS_OBJECT(proto)) {
        *out = FJS_OBJ(proto);
    } else if (default_proto) {
        *out = default_proto;
    } else {
        *out = vm->intr.object_prototype;
    }
    return FJS_OK;
}

JSValue fjs_create_this(FjsVM *vm, JSValue new_target) {
    FjsObject *proto;
    JSValue obj;
    if (fjs_proto_from_ctor(vm, new_target, vm->intr.object_prototype, &proto) != FJS_OK) {
        return JS_EXC;
    }
    obj = fjs_object_new(vm, proto);
    if (obj == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        return JS_EXC;
    }
    return obj;
}

JSValue fjs_function_name_value(FjsVM *vm, FjsObject *fn) {
    JSValue v;
    if (fjs_object_get_own_data(fn, vm->wk[FJS_WK_name], &v) && JS_IS_STRING(v)) {
        return v;
    }
    return JS_UNDEF;
}

/* ---- wrappers ---- */

JSValue fjs_wrapper_new(FjsVM *vm, int cell_type, JSValue value, FjsObject *proto) {
    FjsPrimitiveWrapper *w = (FjsPrimitiveWrapper *)fjs_object_alloc(vm, cell_type, (u32)sizeof(FjsPrimitiveWrapper), 2, proto);
    if (w == 0) {
        fjs_vm_raise_oom(vm);
        return JS_EXC;
    }
    fjs_gc_store(vm, &w->obj.cell, &w->value, value);
    return JS_BOX_PTR(w);
}

/* ---- GC callbacks ---- */

void fjs_object_free_resources(FjsVM *vm, FjsObject *obj) {
    if (obj->cell.type == FJS_T_OBJECT && (obj->flags & OBJ_SPECIAL_PROTO)) {
        fjs_pal_free(((FjsArgumentsObject *)obj)->slots);
        ((FjsArgumentsObject *)obj)->slots = 0;
    }
    if (obj->cell.type == FJS_T_FUNCTION && ((FjsFunction *)obj)->host_data) {
        fjs_object_free_host_record((FjsFunction *)obj);
    }
    switch (obj->cell.type) {
    case FJS_T_REGEXP:
        fjs_regexp_free_data(vm, obj);
        break;
    case FJS_T_ARRAYBUFFER:
        if (((FjsArrayBuffer *)obj)->buffer) {
            fjs_buffer_release(vm, ((FjsArrayBuffer *)obj)->buffer);
            ((FjsArrayBuffer *)obj)->buffer = 0;
        }
        break;
    case FJS_T_HOST:
        fjs_host_finalize(vm, obj);
        break;
    default:
        break;
    }
}

/* ---- arguments objects (10.4.4) ---- */

#define ARGS_NOT_MAPPED 0xffffffffu

static FjsArgumentsObject *args_of(FjsObject *obj) {
    return (FjsArgumentsObject *)obj;
}

static int args_mapped(FjsObject *obj, u32 index, u32 *slot) {
    FjsArgumentsObject *a = args_of(obj);
    if (!(obj->flags & OBJ_SPECIAL_PROTO) || index >= a->count || a->slots[index] == ARGS_NOT_MAPPED) {
        return 0;
    }
    *slot = a->slots[index];
    return 1;
}

static void args_unmap(FjsObject *obj, u32 index) {
    FjsArgumentsObject *a = args_of(obj);
    if (index < a->count) {
        a->slots[index] = ARGS_NOT_MAPPED;
    }
}

static int args_get_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    int r = fjs_ordinary_get_own(vm, obj, key, desc);
    u32 slot;
    if (r == 1 && args_mapped(obj, fjs_key_index(vm, key), &slot)) {
        desc->value = fjs_env_get(args_of(obj)->env, slot);
    }
    return r;
}

static int args_define_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    u32 slot;
    int is_mapped = args_mapped(obj, fjs_key_index(vm, key), &slot);
    FjsPropDesc copy;
    int allowed;
    copy = *desc;
    if (is_mapped && !desc->is_accessor) {
        if (!desc->has_value && desc->has_writable && !desc->writable) {
            copy.value = fjs_env_get(args_of(obj)->env, slot);
            copy.has_value = 1;
        }
        {
            FJS_HANDLE_SCOPE(vm);
            FJS_HANDLE(vm, &copy.value);
            FJS_HANDLE(vm, &copy.getter);
            FJS_HANDLE(vm, &copy.setter);
            allowed = fjs_ordinary_define_own(vm, obj, key, &copy);
            FJS_HANDLE_SCOPE_END(vm);
        }
        if (allowed != 1) {
            return allowed;
        }
        if (desc->is_accessor) {
            args_unmap(obj, fjs_key_index(vm, key));
        } else {
            if (desc->has_value) {
                fjs_env_set(vm, args_of(obj)->env, slot, desc->value);
            }
            if (desc->has_writable && !desc->writable) {
                args_unmap(obj, fjs_key_index(vm, key));
            }
        }
        return 1;
    }
    return fjs_ordinary_define_own(vm, obj, key, desc);
}

static int args_get(FjsVM *vm, FjsObject *obj, u32 key, JSValue receiver, JSValue *out) {
    u32 slot;
    if (args_mapped(obj, fjs_key_index(vm, key), &slot)) {
        *out = fjs_env_get(args_of(obj)->env, slot);
        return FJS_OK;
    }
    return fjs_ordinary_get(vm, obj, key, receiver, out);
}

static int args_set(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, JSValue receiver) {
    u32 slot;
    if (receiver == JS_BOX_PTR(obj) && args_mapped(obj, fjs_key_index(vm, key), &slot)) {
        fjs_env_set(vm, args_of(obj)->env, slot, value);
    }
    return fjs_ordinary_set(vm, obj, key, value, receiver);
}

static int args_delete(FjsVM *vm, FjsObject *obj, u32 key) {
    int result = fjs_ordinary_delete(vm, obj, key);
    if (result == 1 && (obj->flags & OBJ_SPECIAL_PROTO)) {
        args_unmap(obj, fjs_key_index(vm, key));
    }
    return result;
}

static int args_never_plain(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    (void)obj;
    return 0;
}

const FjsExoticOps fjs_ops_arguments = {
    args_get_own, args_define_own, args_get, args_set, fjs_ordinary_has, args_delete, fjs_ordinary_own_keys,
    fjs_ordinary_get_proto, fjs_ordinary_set_proto, fjs_ordinary_is_extensible, fjs_ordinary_prevent_extensions,
    args_never_plain
};

/* CreateUnmappedArgumentsObject / CreateMappedArgumentsObject. Mapped
 * arguments need the parameters in slots 0..n_params-1 of `frame->env`. */
JSValue fjs_arguments_object_new(FjsVM *vm, FjsCallFrame *frame, int mapped) {
    FjsArgumentsObject *args;
    FjsScopeDesc *desc = mapped && frame->env ? frame->env->desc : 0;
    u32 argc = frame->argc;
    u32 i, n;
    JSValue av;
    args = (FjsArgumentsObject *)fjs_object_alloc(vm, FJS_T_OBJECT, (u32)sizeof(FjsArgumentsObject), 4,
                                                  vm->intr.object_prototype);
    if (args == 0) {
        return JS_EMPTY;
    }
    args->obj.flags |= OBJ_ARGUMENTS;
    args->env = 0;
    args->slots = 0;
    args->count = 0;
    av = JS_BOX_PTR(args);
    n = desc ? frame->code->n_params : 0;
    if (n > argc) {
        n = argc;
    }
    if (n) {
        args->slots = (u32 *)fjs_pal_alloc((unsigned long)n * sizeof(u32));
        if (args->slots == 0) {
            fjs_vm_raise_oom(vm);
            return JS_EMPTY;
        }
        args->count = n;
        for (i = 0; i < n; i++) {
            u32 j;
            int first = 1;
            for (j = 0; j < i; j++) {
                if (desc->names[j] == desc->names[i]) {
                    first = 0;
                }
            }
            args->slots[i] = first ? i : ARGS_NOT_MAPPED;
        }
        args->obj.flags |= OBJ_SPECIAL_PROTO;
        fjs_gc_store_cell(vm, &args->obj.cell, (void **)&args->env, &frame->env->cell);
    }
    {
        FJS_HANDLE_SCOPE(vm);
        FJS_HANDLE(vm, &av);
        u32 attrs = PROP_WRITABLE | PROP_CONFIGURABLE;
        for (i = 0; i < argc; i++) {
            if (fjs_object_set_element(vm, &args->obj, i, frame->args[i]) != 1) {
                av = JS_EMPTY;
                break;
            }
        }
        if (JS_IS_OBJECT(av)
            && fjs_object_define_data(vm, &args->obj, vm->wk[FJS_WK_length], fjs_number_from_u32(argc), attrs) != FJS_OK) {
            av = JS_EMPTY;
        }
        if (JS_IS_OBJECT(av) && vm->intr.array_prototype_values
            && fjs_object_define_data(vm, &args->obj, FJS_SYM_KEY(vm, sym_iterator),
                                      JS_BOX_PTR(vm->intr.array_prototype_values), attrs) != FJS_OK) {
            av = JS_EMPTY;
        }
        if (JS_IS_OBJECT(av)) {
            if (args->obj.flags & OBJ_SPECIAL_PROTO) {
                if (fjs_object_define_data(vm, &args->obj, vm->wk[FJS_WK_callee], JS_BOX_PTR(frame->callee), attrs) != FJS_OK) {
                    av = JS_EMPTY;
                }
            } else if (vm->intr.throw_type_error) {
                JSValue thrower = JS_BOX_PTR(vm->intr.throw_type_error);
                if (fjs_object_define_accessor(vm, &args->obj, vm->wk[FJS_WK_callee], thrower, thrower, 0) != FJS_OK) {
                    av = JS_EMPTY;
                }
            }
        }
        FJS_HANDLE_SCOPE_END(vm);
    }
    return av;
}

int fjs_arguments_is_mapped(FjsObject *obj) {
    return (obj->flags & OBJ_SPECIAL_PROTO) != 0;
}
