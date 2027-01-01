/* Public embedding API; see include/fakejs/fakejs.h. */
#include "fakejs/fakejs.h"
#include "fakejs_internal.h"

#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>

const char *fjs_version(void) {
    return FJS_VERSION_STRING;
}

typedef struct FjsBackendInfo {
    int id;
    const char *name;
    const char *description;
    int enabled;
} FjsBackendInfo;

/* `enabled` tells what this build can actually run; the descriptions must
 * not promise more. */
static const FjsBackendInfo backends[] = {
    { FJS_BACKEND_INTERP, "interp", "register bytecode interpreter", 1 },
    { FJS_BACKEND_FAKECC, "fakecc", "C code generation compiled in-process by fakecc (not implemented yet)", 0 },
    { FJS_BACKEND_TCC, "tcc", "C code generation compiled by TCC (not implemented yet)", 0 },
    { FJS_BACKEND_GCC, "gcc", "C code generation compiled by GCC (not implemented yet)", 0 },
    { FJS_BACKEND_LLVM, "llvm", "C code generation compiled by LLVM (not implemented yet)", 0 },
    { FJS_BACKEND_NATIVE, "native", "baseline machine-code JIT for arm64 and x86-64 (not implemented yet)", 0 },
};

#define FJS_BACKEND_COUNT ((int)(sizeof backends / sizeof backends[0]))

const char *fjs_backend_name(int backend) {
    int i;
    for (i = 0; i < FJS_BACKEND_COUNT; i++) {
        if (backends[i].id == backend) {
            return backends[i].name;
        }
    }
    return "unknown";
}

int fjs_parse_backend(const char *name, int *out) {
    int i;
    if (name == 0 || out == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    for (i = 0; i < FJS_BACKEND_COUNT; i++) {
        if (strcmp(backends[i].name, name) == 0) {
            *out = backends[i].id;
            return FJS_OK;
        }
    }
    return FJS_INVALID_ARGUMENT;
}

int fjs_backend_count(void) {
    return FJS_BACKEND_COUNT;
}

int fjs_backend_enabled(int backend) {
    int i;
    for (i = 0; i < FJS_BACKEND_COUNT; i++) {
        if (backends[i].id == backend) {
            return backends[i].enabled;
        }
    }
    return 0;
}

const char *fjs_backend_description(int backend) {
    int i;
    for (i = 0; i < FJS_BACKEND_COUNT; i++) {
        if (backends[i].id == backend) {
            return backends[i].description;
        }
    }
    return "unknown backend";
}

/* ---- engine ---- */

FjsEngine *fjs_engine_create(int backend, unsigned long heap_limit_bytes) {
    if (!fjs_backend_enabled(backend)) {
        return 0;
    }
    return fjs_vm_create(backend, heap_limit_bytes);
}

void fjs_engine_destroy(FjsEngine *engine) {
    if (engine) {
        fjs_vm_destroy(engine);
    }
}

int fjs_engine_backend(const FjsEngine *engine) {
    return engine ? engine->backend : FJS_INVALID_ARGUMENT;
}

/* Maps an evaluation status to the C ABI, naming the preallocated errors. */
static int eval_status(FjsVM *vm, int status) {
    if (status == FJS_NOT_IMPLEMENTED || status == FJS_OK || status == FJS_INVALID_ARGUMENT) {
        return status;
    }
    if (vm->pending_exception_set) {
        if (vm->pending_exception == vm->stack_overflow_error) {
            return FJS_STACK_OVERFLOW;
        }
        if (vm->pending_exception == vm->oom_error) {
            return FJS_OUT_OF_MEMORY;
        }
        if (vm->pending_exception == vm->interrupt_error) {
            return FJS_INTERRUPTED;
        }
    }
    fjs_error_info_update(vm);
    return status;
}

int fjs_eval_kind(FjsEngine *engine, const char *source, unsigned long length, const char *filename, int kind) {
    FjsVM *vm = engine;
    JSValue result = JS_UNDEF;
    int status;
    if (vm == 0 || source == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    if (length == 0 || length > 0xffffffffull) {
        if (length != 0) {
            return FJS_INVALID_ARGUMENT;
        }
    }
    fjs_vm_clear_exception(vm);
    vm->result_value = JS_UNDEF;
    status = fjs_compile_and_run(vm, (const u8 *)source, (u32)length, filename ? filename : "<anonymous>", kind, &result);
    if (status == FJS_OK) {
        vm->result_value = result;
    }
    return eval_status(vm, status);
}

int fjs_eval(FjsEngine *engine, const char *source, unsigned long length, const char *filename) {
    return fjs_eval_kind(engine, source, length, filename, FJS_EVAL_SCRIPT);
}

fjs_value fjs_get_result(FjsEngine *engine) {
    return engine ? engine->result_value : fjs_undefined();
}

fjs_value fjs_get_exception(FjsEngine *engine) {
    if (engine == 0) {
        return fjs_undefined();
    }
    if (engine->pending_exception_set) {
        return engine->pending_exception;
    }
    return engine->uncaught_exception;
}

const FjsErrorInfo *fjs_get_error_info(FjsEngine *engine) {
    static FjsErrorInfo empty = { "Error", "", "", 0, 0, 0 };
    if (engine == 0) {
        return &empty;
    }
    fjs_error_info_update(engine);
    engine->error_info.name = engine->error_name ? engine->error_name : "Error";
    engine->error_info.message = engine->error_message ? engine->error_message : "";
    engine->error_info.stack = engine->error_stack ? engine->error_stack : "";
    engine->error_info.filename = engine->error_filename;
    engine->error_info.line = engine->error_line;
    engine->error_info.column = engine->error_column;
    return &engine->error_info;
}

void fjs_clear_exception(FjsEngine *engine) {
    if (engine) {
        fjs_vm_clear_exception(engine);
        engine->uncaught_exception = JS_UNDEF;
    }
}

/* ---- values ---- */

int fjs_is_undefined(fjs_value v) { return JS_IS_UNDEF(v); }
int fjs_is_null(fjs_value v) { return JS_IS_NULL(v); }
int fjs_is_boolean(fjs_value v) { return JS_IS_BOOL(v); }
int fjs_is_number(fjs_value v) { return JS_IS_NUM(v); }
int fjs_is_int32(fjs_value v) { return JS_IS_INT(v); }
int fjs_is_string(fjs_value v) { return JS_IS_STRING(v); }
int fjs_is_symbol(fjs_value v) { return JS_IS_SYMBOL(v); }
int fjs_is_bigint(fjs_value v) { return JS_IS_BIGINT(v); }
int fjs_is_object(fjs_value v) { return JS_IS_OBJECT(v); }
int fjs_is_function(fjs_value v) { return JS_IS_OBJECT(v) && (FJS_OBJ(v)->flags & OBJ_CALLABLE) != 0; }
int fjs_is_array(fjs_value v) { return JS_IS_OBJECT(v) && FJS_OBJ(v)->cell.type == FJS_T_ARRAY; }
int fjs_is_error(fjs_value v) { return JS_IS_OBJECT(v) && FJS_OBJ(v)->cell.type == FJS_T_ERROR; }
int fjs_is_promise(fjs_value v) { return JS_IS_OBJECT(v) && FJS_OBJ(v)->cell.type == FJS_T_PROMISE; }

fjs_value fjs_undefined(void) { return JS_UNDEF; }
fjs_value fjs_null(void) { return JS_NULL; }
fjs_value fjs_true(void) { return JS_TRUE; }
fjs_value fjs_false(void) { return JS_FALSE; }
fjs_value fjs_exception_marker(void) { return JS_EXC; }
fjs_value fjs_new_number(double d) { return fjs_number_from_double(d); }
fjs_value fjs_new_int32(int i) { return JS_FROM_INT(i); }
fjs_value fjs_new_bool(int b) { return b ? JS_TRUE : JS_FALSE; }
double fjs_as_number(fjs_value v) { return JS_IS_NUM(v) ? fjs_unbox_double(v) : 0.0; }
int fjs_as_int32(fjs_value v) { return JS_IS_INT(v) ? JS_INT(v) : fjs_int32_from_double(fjs_as_number(v)); }
int fjs_as_bool(fjs_value v) { return fjs_to_boolean(v); }

int fjs_get_int32(fjs_value v, int *out) {
    if (JS_IS_INT(v)) {
        *out = JS_INT(v);
        return 1;
    }
    return 0;
}

int fjs_to_number(FjsEngine *engine, fjs_value v, double *out) {
    JSValue n = fjs_to_num(engine, v);
    if (n == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = fjs_unbox_double(n);
    return FJS_OK;
}

int fjs_to_int32(FjsEngine *engine, fjs_value v, int *out) {
    JSValue n = fjs_to_i32(engine, v);
    if (n == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = JS_INT(n);
    return FJS_OK;
}

int fjs_to_int64(FjsEngine *engine, fjs_value v, long long *out) {
    double d;
    if (fjs_to_integer_or_inf(engine, v, &d) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (!(d >= -9223372036854775808.0 && d < 9223372036854775808.0)) {
        fjs_throw_range_error(engine, "Value is outside the int64 range");
        return FJS_EXCEPTION;
    }
    *out = (long long)d;
    return FJS_OK;
}

int fjs_to_string(FjsEngine *engine, fjs_value v, fjs_value *out) {
    JSValue s = fjs_to_str(engine, v);
    if (s == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = s;
    return FJS_OK;
}

int fjs_to_string_utf8(FjsEngine *engine, fjs_value v, const char **out_utf8, unsigned long *out_length) {
    JSValue s = fjs_to_str(engine, v);
    u32 len;
    char *text;
    if (s == JS_EXC) {
        return FJS_EXCEPTION;
    }
    text = fjs_string_to_utf8(engine, s, &len);
    if (text == 0) {
        fjs_vm_raise_oom(engine);
        return FJS_EXCEPTION;
    }
    fjs_pal_free(engine->string_buffer);
    engine->string_buffer = text;
    engine->string_buffer_capacity = len + 1;
    *out_utf8 = text;
    *out_length = len;
    return FJS_OK;
}

fjs_value fjs_new_string_utf8(FjsEngine *engine, const char *utf8, unsigned long length) {
    JSValue s = fjs_string_from_utf8(engine, (const u8 *)utf8, (u32)length);
    if (s == JS_EMPTY) {
        fjs_vm_raise_oom(engine);
    }
    return s;
}

fjs_value fjs_new_string_utf16(FjsEngine *engine, const unsigned short *utf16, unsigned long length) {
    JSValue s = fjs_string_from_utf16(engine, (const u16 *)utf16, (u32)length);
    if (s == JS_EMPTY) {
        fjs_vm_raise_oom(engine);
    }
    return s;
}

unsigned long fjs_string_length(FjsEngine *engine, fjs_value v) {
    (void)engine;
    return JS_IS_STRING(v) ? ((FjsString *)JS_PTR(v))->length : 0;
}

int fjs_string_get_utf8(FjsEngine *engine, fjs_value v, const char **out_utf8, unsigned long *out_length) {
    u32 len;
    char *text;
    if (!JS_IS_STRING(v)) {
        return FJS_TYPE_ERROR;
    }
    text = fjs_string_to_utf8(engine, v, &len);
    if (text == 0) {
        fjs_vm_raise_oom(engine);
        return FJS_EXCEPTION;
    }
    fjs_pal_free(engine->string_buffer);
    engine->string_buffer = text;
    engine->string_buffer_capacity = len + 1;
    *out_utf8 = text;
    *out_length = len;
    return FJS_OK;
}

int fjs_string_get_utf16(FjsEngine *engine, fjs_value v, const unsigned short **out_utf16, unsigned long *out_length) {
    u32 len;
    u16 *units;
    if (!JS_IS_STRING(v)) {
        return FJS_TYPE_ERROR;
    }
    units = fjs_string_to_utf16(engine, v, &len);
    if (units == 0) {
        fjs_vm_raise_oom(engine);
        return FJS_EXCEPTION;
    }
    fjs_pal_free(engine->utf16_buffer);
    engine->utf16_buffer = units;
    engine->utf16_buffer_capacity = len;
    *out_utf16 = (const unsigned short *)units;
    *out_length = len;
    return FJS_OK;
}

fjs_value fjs_pin(FjsEngine *engine, fjs_value v) {
    return fjs_persistent_add(engine, v);
}

void fjs_unpin(FjsEngine *engine, fjs_value v) {
    fjs_persistent_remove(engine, v);
}

/* ---- objects ---- */

fjs_value fjs_new_object(FjsEngine *engine) {
    JSValue obj = fjs_object_new(engine, engine->intr.object_prototype);
    if (obj == JS_EMPTY) {
        fjs_vm_raise_oom(engine);
    }
    return obj;
}

fjs_value fjs_new_array(FjsEngine *engine) {
    JSValue arr = fjs_array_new(engine, 0, 0);
    if (arr == JS_EMPTY) {
        fjs_vm_raise_oom(engine);
    }
    return arr;
}

fjs_value fjs_new_symbol(FjsEngine *engine, const char *description_utf8) {
    JSValue desc = JS_UNDEF;
    JSValue sym;
    if (description_utf8) {
        desc = fjs_string_from_utf8(engine, (const u8 *)description_utf8, (u32)strlen(description_utf8));
        if (desc == JS_EMPTY) {
            fjs_vm_raise_oom(engine);
            return JS_EXC;
        }
    }
    sym = fjs_symbol_new(engine, 0, 0);
    if (!JS_IS_SYMBOL(sym)) {
        return sym;
    }
    ((FjsSymbol *)JS_PTR(sym))->description = desc;
    return sym;
}

fjs_value fjs_get_global_object(FjsEngine *engine) {
    return JS_BOX_PTR(engine->global_object);
}

fjs_value fjs_get_prototype_of(FjsEngine *engine, fjs_value obj) {
    JSValue proto = JS_NULL;
    JSValue base = JS_UNDEF;
    FJS_HANDLE_SCOPE(engine);
    base = fjs_to_object(engine, obj);
    if (base == JS_EXC || fjs_object_get_prototype(engine, FJS_OBJ(base), &proto) != FJS_OK) {
        proto = JS_EXC;
    }
    FJS_HANDLE_SCOPE_END(engine);
    return proto;
}

int fjs_set_prototype_of(FjsEngine *engine, fjs_value obj, fjs_value proto) {
    int r;
    if (!JS_IS_OBJECT(proto) && !JS_IS_NULL(proto)) {
        fjs_throw_type_error(engine, "Object prototype may only be an Object or null");
        return FJS_TYPE_ERROR;
    }
    if (!JS_IS_OBJECT(obj)) {
        return FJS_TYPE_ERROR;
    }
    r = fjs_object_set_prototype(engine, FJS_OBJ(obj), proto);
    return r == 1 ? FJS_OK : (r == 0 ? FJS_TYPE_ERROR : FJS_EXCEPTION);
}

static u32 key_from_utf8(FjsEngine *engine, const char *key_utf8) {
    JSValue k = fjs_string_from_utf8(engine, (const u8 *)key_utf8, key_utf8 ? (u32)strlen(key_utf8) : 0);
    if (k == JS_EMPTY) {
        fjs_vm_raise_oom(engine);
        return 0;
    }
    return fjs_key_from_string(engine, k);
}

int fjs_get_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, fjs_value *out) {
    u32 key = key_from_utf8(engine, key_utf8);
    JSValue v;
    if (key == 0) {
        return FJS_EXCEPTION;
    }
    v = fjs_get_value(engine, obj, key);
    if (v == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = v;
    return FJS_OK;
}

int fjs_set_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, fjs_value value) {
    u32 key = key_from_utf8(engine, key_utf8);
    if (key == 0) {
        return FJS_EXCEPTION;
    }
    return fjs_set_or_throw(engine, obj, key, value);
}

int fjs_has_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, int *out) {
    u32 key = key_from_utf8(engine, key_utf8);
    int r;
    if (key == 0) {
        return FJS_EXCEPTION;
    }
    r = fjs_has_value(engine, obj, key);
    if (r == FJS_EXCEPTION) {
        return FJS_EXCEPTION;
    }
    *out = r;
    return FJS_OK;
}

int fjs_delete_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, int *out) {
    u32 key = key_from_utf8(engine, key_utf8);
    int r;
    if (key == 0) {
        return FJS_EXCEPTION;
    }
    r = fjs_delete_value(engine, obj, key, 1);
    if (r == FJS_EXCEPTION) {
        return FJS_EXCEPTION;
    }
    *out = r;
    return FJS_OK;
}

int fjs_get_property_value(FjsEngine *engine, fjs_value obj, fjs_value key, fjs_value *out) {
    JSValue v = fjs_get_property_key(engine, obj, key);
    if (v == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = v;
    return FJS_OK;
}

int fjs_set_property_value(FjsEngine *engine, fjs_value obj, fjs_value key, fjs_value value) {
    return fjs_set_property_key(engine, obj, key, value);
}

int fjs_define_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, fjs_value value,
                        int writable, int enumerable, int configurable) {
    u32 key = key_from_utf8(engine, key_utf8);
    u8 attrs = (u8)((writable ? PROP_WRITABLE : 0) | (enumerable ? PROP_ENUMERABLE : 0) | (configurable ? PROP_CONFIGURABLE : 0));
    FjsPropDesc desc;
    int r;
    if (key == 0) {
        return FJS_EXCEPTION;
    }
    if (!JS_IS_OBJECT(obj)) {
        fjs_throw_type_error(engine, "Object.defineProperty called on non-object");
        return FJS_TYPE_ERROR;
    }
    fjs_prop_desc_clear(&desc);
    desc.has_value = 1;
    desc.value = value;
    desc.has_writable = 1;
    desc.writable = (u8)(writable != 0);
    desc.has_enumerable = 1;
    desc.enumerable = (u8)(enumerable != 0);
    desc.has_configurable = 1;
    desc.configurable = (u8)(configurable != 0);
    r = fjs_object_define_own(engine, FJS_OBJ(obj), key, &desc);
    (void)attrs;
    return r == 1 ? FJS_OK : (r == 0 ? FJS_TYPE_ERROR : FJS_EXCEPTION);
}

int fjs_get_array_length(FjsEngine *engine, fjs_value array, unsigned long *out) {
    int is_array = 0;
    if (fjs_is_array_value(engine, array, &is_array) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (is_array) {
        *out = fjs_array_get_length(FJS_OBJ(array));
        return FJS_OK;
    }
    {
        u64 len;
        if (fjs_length_of_array_like(engine, array, &len) != FJS_OK) {
            return FJS_EXCEPTION;
        }
        *out = (unsigned long)len;
    }
    return FJS_OK;
}

int fjs_array_get(FjsEngine *engine, fjs_value array, unsigned long index, fjs_value *out) {
    JSValue v = fjs_get_value(engine, array, fjs_key_from_index(engine, (u32)index));
    if (v == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = v;
    return FJS_OK;
}

int fjs_array_set(FjsEngine *engine, fjs_value array, unsigned long index, fjs_value value) {
    if (index > 0xfffffffeull || !JS_IS_OBJECT(array)) {
        return FJS_TYPE_ERROR;
    }
    return fjs_set_or_throw(engine, array, fjs_key_from_index(engine, (u32)index), value);
}

int fjs_array_push(FjsEngine *engine, fjs_value array, fjs_value value) {
    int r;
    if (!JS_IS_OBJECT(array)) {
        return FJS_TYPE_ERROR;
    }
    r = fjs_object_array_append(engine, FJS_OBJ(array), value);
    if (r == 1) {
        return FJS_OK;
    }
    {
        u64 len;
        JSValue len_value;
        if (fjs_length_of_array_like(engine, array, &len) != FJS_OK) {
            return FJS_EXCEPTION;
        }
        len_value = fjs_number_from_u64(len);
        if (fjs_set_or_throw(engine, array, fjs_key_from_index(engine, (u32)len), value) != FJS_OK) {
            return FJS_EXCEPTION;
        }
        if (fjs_set_or_throw(engine, array, engine->wk[FJS_WK_length], len_value) != FJS_OK) {
            return FJS_EXCEPTION;
        }
    }
    return FJS_OK;
}

/* ---- calls ---- */

int fjs_call(FjsEngine *engine, fjs_value callee, fjs_value this_val, const fjs_value *argv, int argc, fjs_value *out) {
    JSValue r = fjs_callv(engine, callee, this_val, argc, argv);
    if (r == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = r;
    return FJS_OK;
}

int fjs_construct(FjsEngine *engine, fjs_value callee, const fjs_value *argv, int argc, fjs_value *out) {
    JSValue r = fjs_constructv(engine, callee, JS_UNDEF, argc, argv);
    if (r == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = r;
    return FJS_OK;
}

int fjs_instanceof(FjsEngine *engine, fjs_value value, fjs_value ctor, int *out) {
    return fjs_instanceof_operator(engine, value, ctor, out) == FJS_OK ? FJS_OK : FJS_EXCEPTION;
}

/* ---- exceptions ---- */

int fjs_throw_errorf(FjsEngine *engine, const char *error_name, const char *format, ...) {
    va_list ap;
    const char *message;
    int r;
    va_start(ap, format);
    message = fjs_vformat(engine, format, ap);
    va_end(ap);
    r = fjs_throw_native_error(engine, fjs_error_index_from_name(error_name), message);
    return r;
}

/* ---- host functions ---- */

typedef struct FjsHostFnRecord {
    FjsHostFunction fn;
    void *user_data;
    const FjsHostObjectClass *cls;   /* for class constructors */
    void *class_data;
} FjsHostFnRecord;

static JSValue host_trampoline(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    FjsHostFnRecord *rec = (FjsHostFnRecord *)((FjsFunction *)JS_PTR(vm->current_native_callee))->host_data;
    fjs_value r;
    (void)new_target;
    r = rec->fn(vm, this_val, argc, argv, rec->user_data);
    return r;
}

/* Constructor of a registered host class: creates the instance, then lets
 * the class's construct callback initialise it. */
static JSValue host_class_construct(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    FjsFunction *ctor = (FjsFunction *)JS_PTR(vm->current_native_callee);
    FjsHostFnRecord *rec = (FjsHostFnRecord *)ctor->host_data;
    FjsObject *proto;
    void *data;
    JSValue instance;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &instance);
    (void)this_val;
    if (new_target == JS_UNDEF) {
        fjs_throw_type_error(vm, "Host class constructor cannot be called without 'new'");
        instance = JS_EXC;
    } else if (fjs_proto_from_ctor(vm, new_target, vm->intr.object_prototype, &proto) != FJS_OK) {
        instance = JS_EXC;
    } else {
        data = rec->cls->construct_data ? rec->cls->construct_data(vm, argc, argv) : rec->class_data;
        instance = fjs_host_object_new(vm, rec->cls, data, proto);
        if (instance == JS_EMPTY) {
            fjs_vm_raise_oom(vm);
            instance = JS_EXC;
        } else if (JS_IS_OBJECT(instance) && rec->cls->construct) {
            fjs_value out = 0;
            if (rec->cls->construct(vm, data, argc, argv, new_target, &out) != FJS_OK) {
                if (!vm->pending_exception_set) {
                    fjs_throw_error(vm, "Error", "host constructor failed");
                }
                instance = JS_EXC;
            } else if (JS_IS_OBJECT(out)) {
                instance = out;
            }
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return instance;
}

void fjs_object_free_host_record(FjsFunction *fn) {
    if (fn->native == host_trampoline || fn->native == host_class_construct) {
        fjs_pal_free(fn->host_data);
        fn->host_data = 0;
    }
}

static JSValue new_host_function(FjsVM *vm, FjsBuiltin trampoline, FjsHostFnRecord *rec, const char *name, int length) {
    FjsFunction *fn;
    JSValue fv = fjs_function_new_native(vm, trampoline, name, length);
    if (!JS_IS_OBJECT(fv)) {
        fjs_pal_free(rec);
        fjs_vm_raise_oom(vm);
        return JS_EXC;
    }
    fn = (FjsFunction *)JS_PTR(fv);
    fn->host_data = rec;
    return fv;
}

fjs_value fjs_new_function(FjsEngine *engine, const char *name_utf8, int length, FjsHostFunction fn, void *user_data) {
    FjsHostFnRecord *rec = (FjsHostFnRecord *)fjs_pal_alloc((unsigned long)sizeof(FjsHostFnRecord));
    if (rec == 0) {
        fjs_vm_raise_oom(engine);
        return JS_EXC;
    }
    rec->fn = fn;
    rec->user_data = user_data;
    rec->cls = 0;
    rec->class_data = 0;
    return new_host_function(engine, host_trampoline, rec, name_utf8 ? name_utf8 : "", length);
}

int fjs_set_global_function(FjsEngine *engine, const char *name_utf8, int length, FjsHostFunction fn, void *user_data) {
    JSValue f = fjs_new_function(engine, name_utf8, length, fn, user_data);
    if (!JS_IS_OBJECT(f)) {
        return FJS_EXCEPTION;
    }
    return fjs_create_data_property_or_throw(engine, engine->global_object, fjs_key_from_cstr(engine, name_utf8), f) == FJS_OK
               ? FJS_OK : FJS_EXCEPTION;
}

int fjs_set_property_function(FjsEngine *engine, fjs_value obj, const char *name_utf8, int length, FjsHostFunction fn, void *user_data) {
    JSValue f;
    if (!JS_IS_OBJECT(obj)) {
        return FJS_TYPE_ERROR;
    }
    f = fjs_new_function(engine, name_utf8, length, fn, user_data);
    if (!JS_IS_OBJECT(f)) {
        return FJS_EXCEPTION;
    }
    return fjs_create_data_property_or_throw(engine, FJS_OBJ(obj), fjs_key_from_cstr(engine, name_utf8), f) == FJS_OK
               ? FJS_OK : FJS_EXCEPTION;
}

/* ---- host objects ---- */

fjs_value fjs_new_host_object_with_proto(FjsEngine *engine, const FjsHostObjectClass *cls, void *user_data, fjs_value prototype) {
    if (cls == 0 || !JS_IS_OBJECT(prototype)) {
        return JS_EXC;
    }
    JSValue obj = fjs_host_object_new(engine, cls, user_data, FJS_OBJ(prototype));
    if (obj == JS_EMPTY) {
        fjs_vm_raise_oom(engine);
        return JS_EXC;
    }
    return obj;
}

fjs_value fjs_new_host_object(FjsEngine *engine, const FjsHostObjectClass *cls, void *user_data) {
    JSValue obj;
    if (cls == 0) {
        return JS_EXC;
    }
    obj = fjs_host_object_new(engine, cls, user_data, engine->intr.object_prototype);
    if (obj == JS_EMPTY) {
        fjs_vm_raise_oom(engine);
        return JS_EXC;
    }
    return obj;
}

void *fjs_get_host_data(FjsEngine *engine, fjs_value obj) {
    (void)engine;
    return JS_IS_OBJECT(obj) ? fjs_host_object_data(FJS_OBJ(obj)) : 0;
}

const FjsHostObjectClass *fjs_get_host_class(FjsEngine *engine, fjs_value obj) {
    (void)engine;
    return JS_IS_OBJECT(obj) ? fjs_host_object_class(FJS_OBJ(obj)) : 0;
}

fjs_value fjs_register_host_class(FjsEngine *engine, const char *name_utf8, const FjsHostObjectClass *cls,
                                  fjs_value prototype, void *user_data) {
    FjsHostFnRecord *rec;
    JSValue ctor;
    if (cls == 0 || !JS_IS_OBJECT(prototype)) {
        return JS_EXC;
    }
    rec = (FjsHostFnRecord *)fjs_pal_alloc((unsigned long)sizeof(FjsHostFnRecord));
    if (rec == 0) {
        fjs_vm_raise_oom(engine);
        return JS_EXC;
    }
    rec->fn = 0;
    rec->user_data = 0;
    rec->cls = cls;
    rec->class_data = user_data;
    ctor = new_host_function(engine, host_class_construct, rec, name_utf8, 0);
    if (!JS_IS_OBJECT(ctor)) {
        return JS_EXC;
    }
    FJS_OBJ(ctor)->flags |= OBJ_CONSTRUCTOR;
    if (fjs_object_define_data(engine, FJS_OBJ(ctor), engine->wk[FJS_WK_prototype], prototype, PROP_WRITABLE) != FJS_OK) {
        return JS_EXC;
    }
    if (fjs_object_define_data(engine, FJS_OBJ(prototype), engine->wk[FJS_WK_constructor], ctor,
                               PROP_WRITABLE | PROP_CONFIGURABLE) != FJS_OK) {
        return JS_EXC;
    }
    return ctor;
}

void fjs_host_class_push_key(FjsEngine *engine, fjs_value key) {
    fjs_host_push_key(engine, key);
}

/* ---- garbage collection ---- */

int fjs_collect_garbage(FjsEngine *engine) {
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    fjs_gc_collect(engine, 1);
    return FJS_OK;
}

int fjs_gc_stats(FjsEngine *engine, FjsGcStats *out) {
    if (engine == 0 || out == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    out->heap_bytes = (unsigned long)engine->heap_bytes;
    out->heap_bytes_limit = engine->heap_limit_bytes;
    out->live_objects = (unsigned long)engine->live_cells;
    out->total_allocations = (unsigned long)engine->bytes_allocated_total;
    out->minor_collections = (unsigned long)engine->minor_collections;
    out->major_collections = (unsigned long)engine->major_collections;
    out->last_major_marked = (unsigned long)engine->last_major_marked;
    out->last_major_freed_bytes = (unsigned long)engine->last_major_freed_bytes;
    out->last_major_ns = (unsigned long)engine->last_major_ns;
    out->last_minor_ns = (unsigned long)engine->last_minor_ns;
    return FJS_OK;
}

void fjs_set_gc_stress(FjsEngine *engine, int every_n_allocations) {
    if (engine) {
        engine->stress_every_n = every_n_allocations > 0 ? (u32)every_n_allocations : 0;
    }
}

/* ---- jobs and event loop ---- */

static void microtask_job(FjsVM *vm, FjsJob *job) {
    JSValue r = fjs_callv(vm, job->a, JS_UNDEF, 0, 0);
    (void)r;
}

int fjs_queue_microtask(FjsEngine *engine, fjs_value function) {
    if (!fjs_is_callable(function)) {
        return FJS_TYPE_ERROR;
    }
    return fjs_enqueue_job(engine, microtask_job, function, JS_UNDEF, JS_UNDEF, JS_UNDEF) == FJS_OK ? FJS_OK : FJS_EXCEPTION;
}

int fjs_run_microtasks(FjsEngine *engine) {
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    return fjs_run_jobs(engine) == FJS_OK ? FJS_OK : FJS_EXCEPTION;
}

int fjs_has_pending_jobs(FjsEngine *engine) {
    return engine && (engine->job_head || engine->task_head) ? 1 : 0;
}

int fjs_step_event_loop(FjsEngine *engine) {
    FjsMacrotask *task;
    int r;
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    task = engine->task_head;
    if (task) {
        engine->task_head = task->next;
        if (engine->task_tail == task) {
            engine->task_tail = 0;
        }
        task->callback(engine, task->user_data);
        fjs_pal_free(task);
        if (engine->pending_exception_set) {
            fjs_report_uncaught(engine);
        }
    }
    r = fjs_run_jobs(engine);
    return r == FJS_OK ? FJS_OK : FJS_EXCEPTION;
}

int fjs_enqueue_macrotask(FjsEngine *engine, FjsTaskCallback callback, void *user_data) {
    FjsMacrotask *task;
    if (engine == 0 || callback == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    task = (FjsMacrotask *)fjs_pal_alloc((unsigned long)sizeof(FjsMacrotask));
    if (task == 0) {
        fjs_vm_raise_oom(engine);
        return FJS_EXCEPTION;
    }
    task->callback = callback;
    task->user_data = user_data;
    task->next = 0;
    if (engine->task_tail) {
        engine->task_tail->next = task;
    } else {
        engine->task_head = task;
    }
    engine->task_tail = task;
    return FJS_OK;
}

/* ---- interrupt ---- */

int fjs_interrupt(FjsEngine *engine) {
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    engine->interrupted = 1;
    return FJS_OK;
}

void fjs_clear_interrupt(FjsEngine *engine) {
    if (engine) {
        engine->interrupted = 0;
    }
}

void fjs_set_interrupt_poll(FjsEngine *engine, int (*should_interrupt)(void *user_data), void *user_data) {
    if (engine) {
        engine->should_interrupt = should_interrupt;
        engine->interrupt_data = user_data;
    }
}

/* ---- modules ---- */

void fjs_set_module_loader(FjsEngine *engine, FjsModuleLoader loader, void *user_data) {
    if (engine) {
        engine->module_loader = loader;
        engine->module_loader_data = user_data;
    }
}

int fjs_module_instantiate(FjsEngine *engine, const char *resolved_name) {
    (void)engine;
    (void)resolved_name;
    return FJS_NOT_IMPLEMENTED;
}

/* ---- hooks and options ---- */

void fjs_set_uncaught_handler(FjsEngine *engine, FjsUncaughtHandler handler, void *user_data) {
    if (engine) {
        engine->uncaught_handler = handler;
        engine->uncaught_handler_data = user_data;
    }
}

static long option_number(const char *value, long fallback) {
    long r = 0;
    int neg = 0;
    if (value == 0) {
        return fallback;
    }
    while (*value == ' ' || *value == '\t') {
        value++;
    }
    if (*value == '-') {
        neg = 1;
        value++;
    }
    if (*value < '0' || *value > '9') {
        return fallback;
    }
    while (*value >= '0' && *value <= '9') {
        r = r * 10 + (*value - '0');
        value++;
    }
    return neg ? -r : r;
}

void fjs_set_option(FjsEngine *engine, const char *name, const char *value) {
    long n;
    if (engine == 0 || name == 0) {
        return;
    }
    n = option_number(value, -1);
    if (strcmp(name, "gc_stress") == 0) {
        fjs_set_gc_stress(engine, n > 0 ? (int)n : 0);
    } else if (strcmp(name, "stack_trace_limit") == 0) {
        engine->stack_trace_limit = n >= 0 ? (u32)n : FJS_DEFAULT_TRACE_LIMIT;
    } else if (strcmp(name, "trace_gc") == 0) {
        engine->trace_gc = n != 0;
    } else if (strcmp(name, "dump_bytecode") == 0) {
        engine->dump_bytecode = n != 0;
    } else if (strcmp(name, "heap_limit_mb") == 0 && n > 0) {
        engine->heap_limit_bytes = (unsigned long)n * 1024ul * 1024ul;
    } else if (strcmp(name, "report_uncaught") == 0) {
        engine->option_flags = (engine->option_flags & ~1u) | (n != 0 ? 1u : 0u);
    }
}
