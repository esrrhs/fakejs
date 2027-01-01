/* Virtual machine core: engine lifetime, the value stack, exceptions and
 * error objects, root marking, calls and the job queue.
 *
 * Registers of all active frames live in one contiguous value stack and the
 * frame records in a parallel array; both are roots up to their high-water
 * marks. The interpreter pushes and pops frames iteratively, so calls
 * between ECMAScript functions do not consume C stack. Only native code that
 * calls back into ECMAScript (getters, callbacks, the embedding API) nests,
 * through fjs_interp_enter, bounded by FJS_MAX_NATIVE_DEPTH.
 */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>

#define FJS_DEFAULT_HEAP_LIMIT (256u * 1024 * 1024)
#define FJS_DEFAULT_STACK_SLOTS (512u * 1024)
#define FJS_MAX_FRAMES 200000u
#define FJS_INITIAL_FRAMES 256
#define FJS_MAX_NATIVE_DEPTH 1500

static const char *const error_names[FJS_ERR_COUNT] = {
    "Error", "TypeError", "RangeError", "ReferenceError", "SyntaxError",
    "EvalError", "URIError", "AggregateError", "InternalError"
};

static const char *const wk_text[FJS_WK_COUNT] = {
#define FJS_WK_TEXT(name, text) text,
    FJS_WELL_KNOWN_KEYS(FJS_WK_TEXT)
#undef FJS_WK_TEXT
};

static char *dup_cstr(const char *s) {
    unsigned long n = (unsigned long)strlen(s) + 1;
    char *p = (char *)fjs_pal_alloc(n);
    if (p) {
        memcpy(p, s, (size_t)n);
    }
    return p;
}

static void set_cstr(char **slot, const char *text) {
    fjs_pal_free(*slot);
    *slot = text ? dup_cstr(text) : 0;
}

const char *fjs_error_name(int error_index) {
    if (error_index < 0 || error_index >= FJS_ERR_COUNT) {
        return "Error";
    }
    return error_names[error_index];
}

int fjs_error_index_from_name(const char *name) {
    int i;
    for (i = 0; i < FJS_ERR_COUNT; i++) {
        if (strcmp(name, error_names[i]) == 0) {
            return i;
        }
    }
    return FJS_ERR_ERROR;
}

const char *fjs_type_desc(JSValue v) {
    if (JS_IS_OBJECT(v)) {
        FjsObject *o = FJS_OBJ(v);
        if (o->flags & OBJ_CALLABLE) {
            return "function";
        }
        if (o->cell.type == FJS_T_ARRAY) {
            return "Array";
        }
        return "object";
    }
    if (JS_IS_UNDEF(v)) return "undefined";
    if (JS_IS_NULL(v)) return "null";
    if (JS_IS_BOOL(v)) return "boolean";
    if (JS_IS_NUM(v)) return "number";
    if (JS_IS_STRING(v)) return "string";
    if (JS_IS_SYMBOL(v)) return "symbol";
    if (JS_IS_BIGINT(v)) return "bigint";
    return "value";
}

int fjs_is_error_object(JSValue v) {
    return JS_IS_OBJECT(v) && FJS_CELL_TYPE(v) == FJS_T_ERROR;
}

/* ---- lifetime ---- */

static int vm_init(FjsVM *vm) {
    u32 i;
    vm->stack = (JSValue *)fjs_pal_alloc((unsigned long)FJS_DEFAULT_STACK_SLOTS * sizeof(JSValue));
    vm->frames = (FjsCallFrame *)fjs_pal_alloc((unsigned long)FJS_INITIAL_FRAMES * sizeof(FjsCallFrame));
    vm->frames_capacity = FJS_INITIAL_FRAMES;
    vm->stack_size = FJS_DEFAULT_STACK_SLOTS;
    vm->empty_shape = fjs_shape_new_empty(vm);
    if (vm->stack == 0 || vm->frames == 0 || vm->empty_shape == 0) {
        return FJS_EXCEPTION;
    }
    for (i = 0; i < FJS_WK_COUNT; i++) {
        vm->wk[i] = fjs_key_from_cstr(vm, wk_text[i]);
        if (vm->wk[i] == 0) {
            return FJS_EXCEPTION;
        }
    }
    if (fjs_builtins_init(vm) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    vm->oom_error = fjs_error_new_cstr(vm, FJS_ERR_RANGE, "FakeJS engine: out of memory");
    vm->stack_overflow_error = fjs_error_new_cstr(vm, FJS_ERR_RANGE, "Maximum call stack size exceeded");
    vm->interrupt_error = fjs_error_new_cstr(vm, FJS_ERR_ERROR, "FakeJS engine: execution interrupted");
    if (!JS_IS_OBJECT(vm->oom_error) || !JS_IS_OBJECT(vm->stack_overflow_error)
        || !JS_IS_OBJECT(vm->interrupt_error)) {
        return FJS_EXCEPTION;
    }
    return FJS_OK;
}

FjsVM *fjs_vm_create(int backend, unsigned long heap_limit_bytes) {
    FjsVM *vm = (FjsVM *)fjs_pal_alloc((unsigned long)sizeof(FjsVM));
    if (vm == 0) {
        return 0;
    }
    memset(vm, 0, sizeof(FjsVM));
    vm->backend = backend;
    vm->heap_limit_bytes = heap_limit_bytes ? heap_limit_bytes : FJS_DEFAULT_HEAP_LIMIT;
    vm->limit_bytes_soft = vm->heap_limit_bytes / 2;
    if (vm->limit_bytes_soft < 4u * 1024 * 1024) {
        vm->limit_bytes_soft = 4u * 1024 * 1024;
    }
    vm->gc_nursery_limit = 1024 * 1024;
    vm->gc_incremental = 1;
    vm->stack_trace_limit = FJS_DEFAULT_TRACE_LIMIT;
    vm->jit_threshold = 1000;
    vm->random_state = 0x9e3779b97f4a7c15ULL ^ (u64)fjs_pal_monotonic_ns();
    vm->random_state |= 1;
    vm->time_origin_ms = (double)fjs_pal_wall_time_ms();
    if (vm_init(vm) != FJS_OK) {
        fjs_vm_destroy(vm);
        return 0;
    }
    return vm;
}

void fjs_vm_destroy(FjsVM *vm) {
    fjs_vm_shutdown(vm);
    fjs_pal_free(vm);
}

void fjs_vm_shutdown(FjsVM *vm) {
    fjs_gc_shutdown(vm);
    fjs_keys_shutdown(vm);
    fjs_shape_release(vm, vm->empty_shape);
    vm->empty_shape = 0;
    fjs_pal_free(vm->stack);
    fjs_pal_free(vm->frames);
    fjs_pal_free(vm->grey_stack);
    fjs_pal_free(vm->weak_objects);
    fjs_pal_free(vm->pending_cleanup_registries);
    fjs_pal_free(vm->pending_cleanup_records);
    fjs_pal_free(vm->keep_alive);
    fjs_pal_free(vm->handles);
    fjs_pal_free(vm->host_keys_buffer);
    fjs_pal_free(vm->string_buffer);
    fjs_pal_free(vm->format_buffer);
    fjs_pal_free(vm->persistents);
    vm->stack = 0;
    vm->frames = 0;
    vm->grey_stack = 0;
    vm->weak_objects = 0;
    vm->pending_cleanup_registries = 0;
    vm->pending_cleanup_records = 0;
    vm->keep_alive = 0;
    vm->handles = 0;
    vm->host_keys_buffer = 0;
    vm->string_buffer = 0;
    vm->format_buffer = 0;
    vm->persistents = 0;
    vm->pending_cleanup_count = 0;
    vm->handle_count = 0;
    vm->handle_capacity = 0;
    vm->keep_alive_count = 0;
    vm->frames_capacity = 0;
    vm->frame_count = 0;
    vm->top_frame = 0;
    vm->stack_size = 0;
    vm->stack_top = 0;
    set_cstr(&vm->error_name, 0);
    set_cstr(&vm->error_message, 0);
    set_cstr(&vm->error_stack, 0);
    set_cstr(&vm->error_filename, 0);
}

/* ---- stack ---- */

int fjs_stack_reserve(FjsVM *vm, u32 slots) {
    if ((u64)vm->stack_top + slots > vm->stack_size) {
        fjs_vm_raise_stack_overflow(vm);
        return FJS_EXCEPTION;
    }
    return FJS_OK;
}

/* A free frame record, growing the parallel array. 0 after a stack overflow. */
static FjsCallFrame *frame_alloc(FjsVM *vm) {
    if (vm->frame_count >= vm->frames_capacity) {
        FjsCallFrame *nf;
        u32 ncap;
        if (vm->frame_count >= FJS_MAX_FRAMES) {
            fjs_vm_raise_stack_overflow(vm);
            return 0;
        }
        ncap = vm->frames_capacity * 2;
        if (ncap > FJS_MAX_FRAMES) {
            ncap = FJS_MAX_FRAMES;
        }
        nf = (FjsCallFrame *)fjs_pal_realloc(vm->frames, (unsigned long)ncap * sizeof(FjsCallFrame));
        if (nf == 0) {
            fjs_vm_raise_oom(vm);
            return 0;
        }
        vm->frames = nf;
        vm->frames_capacity = ncap;
    }
    return &vm->frames[vm->frame_count];
}

/* ---- error objects ---- */

static FjsObject *error_prototype(FjsVM *vm, int error_index) {
    if (error_index >= 0 && error_index < FJS_ERR_COUNT && vm->intr.error_prototypes[error_index]) {
        return vm->intr.error_prototypes[error_index];
    }
    if (vm->intr.error_prototypes[FJS_ERR_ERROR]) {
        return vm->intr.error_prototypes[FJS_ERR_ERROR];
    }
    return vm->intr.object_prototype;
}

/* Records the call chain of the moment, innermost frame first. The list
 * is linked into the error as soon as its first node exists, and each
 * further node is appended with a barriered store, so allocating the next
 * node cannot collect the ones made before. */
void fjs_error_capture_stack(FjsVM *vm, FjsObject *error) {
    FjsErrorObject *err = (FjsErrorObject *)error;
    FjsCallFrame *f;
    FjsStackTrace *tail = 0;
    u32 n = 0;
    u32 limit = vm->stack_trace_limit;
    if (error->cell.type != FJS_T_ERROR) {
        return;
    }
    for (f = vm->top_frame; f != 0 && n < limit; f = f->caller, n++) {
        FjsStackTrace *t = (FjsStackTrace *)fjs_gc_alloc(vm, FJS_T_STACK_TRACE, (u32)sizeof(FjsStackTrace));
        FjsCodeBlock *code = f->code;
        if (t == 0) {
            break;
        }
        t->next = 0;
        t->function_name = JS_UNDEF;
        t->filename = JS_UNDEF;
        t->line = 0;
        t->column = 0;
        if (tail) {
            fjs_gc_store_cell(vm, &tail->cell, (void **)&tail->next, (FjsCell *)t);
        } else {
            fjs_gc_store_cell(vm, &error->cell, (void **)&err->stack_trace, (FjsCell *)t);
        }
        tail = t;
        if (code != 0 && code->exec != 0) {
            if (f->callee) {
                fjs_gc_store(vm, &t->cell, &t->function_name, fjs_function_name_value(vm, &f->callee->obj));
            }
            fjs_code_position(code, (u32)(f->pc - code->bytes), &t->line, &t->column);
            if (code->exec->filename) {
                u32 fk = fjs_key_from_cstr(vm, code->exec->filename);
                if (fk) {
                    fjs_gc_store(vm, &t->cell, &t->filename, fjs_key_value(vm, fk));
                }
            }
        }
    }
}

static JSValue error_create(FjsVM *vm, int error_index, JSValue message, int has_message) {
    FjsObject *proto = error_prototype(vm, error_index);
    FjsErrorObject *err = (FjsErrorObject *)fjs_object_alloc(vm, FJS_T_ERROR, (u32)sizeof(FjsErrorObject), 0, proto);
    JSValue ev;
    FJS_HANDLE_SCOPE(vm);
    if (err == 0) {
        return JS_EMPTY;
    }
    ev = JS_BOX_PTR(err);
    FJS_HANDLE(vm, &ev);
    if (has_message && message != JS_UNDEF) {
        JSValue str = fjs_to_str(vm, message);
        if (str == JS_EXC) {
            ev = JS_EXC;
        } else if (fjs_object_define_data(vm, &err->obj, vm->wk[FJS_WK_message], str,
                                          PROP_WRITABLE | PROP_CONFIGURABLE) != FJS_OK) {
            ev = JS_EMPTY;
        }
    }
    if (JS_IS_OBJECT(ev)) {
        fjs_error_capture_stack(vm, &err->obj);
    }
    FJS_HANDLE_SCOPE_END(vm);
    return ev;
}

JSValue fjs_error_new(FjsVM *vm, int error_index, JSValue message) {
    return error_create(vm, error_index, message, 1);
}

JSValue fjs_error_new_cstr(FjsVM *vm, int error_index, const char *message) {
    JSValue mv = fjs_string_from_cstr(vm, message ? message : "");
    JSValue r;
    if (mv == JS_EMPTY) {
        return JS_EMPTY;
    }
    {
        FJS_HANDLE_SCOPE(vm);
        FJS_HANDLE(vm, &mv);
        r = error_create(vm, error_index, mv, 1);
        FJS_HANDLE_SCOPE_END(vm);
    }
    return r;
}

/* ---- throwing ---- */

int fjs_throw_value(FjsVM *vm, JSValue v) {
    vm->pending_exception = v;
    vm->pending_exception_set = 1;
    return FJS_EXCEPTION;
}

void fjs_vm_raise_oom(FjsVM *vm) {
    vm->pending_exception = vm->oom_error;
    vm->pending_exception_set = 1;
}

void fjs_vm_raise_stack_overflow(FjsVM *vm) {
    vm->pending_exception = vm->stack_overflow_error;
    vm->pending_exception_set = 1;
}

void fjs_vm_raise_interrupt(FjsVM *vm) {
    vm->pending_exception = vm->interrupt_error;
    vm->pending_exception_set = 1;
}

int fjs_vm_has_exception(FjsVM *vm) {
    return (int)vm->pending_exception_set;
}

void fjs_vm_clear_exception(FjsVM *vm) {
    vm->pending_exception = JS_UNDEF;
    vm->pending_exception_set = 0;
}

int fjs_throw_error_value(FjsVM *vm, int error_index, JSValue message) {
    JSValue e;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &message);
    e = error_create(vm, error_index, message, 1);
    FJS_HANDLE_SCOPE_END(vm);
    if (e == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    if (e == JS_EXC) {
        return FJS_EXCEPTION;
    }
    return fjs_throw_value(vm, e);
}

int fjs_throw_native_error(FjsVM *vm, int error_index, const char *message) {
    JSValue mv = fjs_string_from_cstr(vm, message ? message : "");
    if (mv == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    return fjs_throw_error_value(vm, error_index, mv);
}

int fjs_throw_error(FjsVM *vm, const char *error_name, const char *message) {
    return fjs_throw_native_error(vm, fjs_error_index_from_name(error_name), message);
}

int fjs_throw_type_error(FjsVM *vm, const char *message) {
    return fjs_throw_native_error(vm, FJS_ERR_TYPE, message);
}

int fjs_throw_range_error(FjsVM *vm, const char *message) {
    return fjs_throw_native_error(vm, FJS_ERR_RANGE, message);
}

int fjs_throw_reference_error(FjsVM *vm, const char *message) {
    return fjs_throw_native_error(vm, FJS_ERR_REFERENCE, message);
}

int fjs_throw_syntax_error(FjsVM *vm, const char *message) {
    return fjs_throw_native_error(vm, FJS_ERR_SYNTAX, message);
}

int fjs_throw_uri_error(FjsVM *vm, const char *message) {
    return fjs_throw_native_error(vm, FJS_ERR_URI, message);
}

const char *fjs_vformat(FjsVM *vm, const char *fmt, va_list ap) {
    u32 cap = vm->format_buffer_capacity ? vm->format_buffer_capacity : 256;
    for (;;) {
        int n;
        if (cap > vm->format_buffer_capacity) {
            char *nb = (char *)fjs_pal_realloc(vm->format_buffer, cap);
            if (nb == 0) {
                return fmt;
            }
            vm->format_buffer = nb;
            vm->format_buffer_capacity = cap;
        }
        n = vsnprintf(vm->format_buffer, cap, fmt, ap);
        if (n < 0) {
            return fmt;
        }
        if ((u32)n < cap) {
            return vm->format_buffer;
        }
        cap = (u32)n + 1;
    }
}

int fjs_throw_errorf(FjsVM *vm, int error_index, const char *fmt, ...) {
    va_list ap;
    const char *msg;
    va_start(ap, fmt);
    msg = fjs_vformat(vm, fmt, ap);
    va_end(ap);
    return fjs_throw_native_error(vm, error_index, msg);
}

/* The text of a property key for messages: the string itself, or
 * "Symbol(description)" for symbols. */
JSValue fjs_key_display_value(FjsVM *vm, u32 key) {
    JSValue k = fjs_key_value(vm, key);
    if (!JS_IS_SYMBOL(k)) {
        return k;
    }
    {
        FjsSymbol *sym = (FjsSymbol *)JS_PTR(k);
        FjsStrBuilder sb;
        JSValue r;
        fjs_sb_init(&sb);
        if (!fjs_sb_push_ascii(&sb, "Symbol(", 7) || !fjs_sb_push_string(vm, &sb, 0)) {
            fjs_sb_free(&sb);
            return JS_EMPTY;
        }
        if (JS_IS_STRING(sym->description)) {
            fjs_sb_push_string(vm, &sb, (FjsString *)JS_PTR(sym->description));
        }
        fjs_sb_push_ascii(&sb, ")", 1);
        r = fjs_sb_finish(vm, &sb);
        return r;
    }
}

JSValue fjs_message_with_key(FjsVM *vm, const char *before, u32 key, const char *after) {
    FjsStrBuilder sb;
    JSValue kv = fjs_key_display_value(vm, key);
    JSValue r;
    fjs_sb_init(&sb);
    if (!fjs_sb_push_ascii(&sb, before, (u32)strlen(before))) {
        fjs_sb_free(&sb);
        return JS_EMPTY;
    }
    if (JS_IS_STRING(kv)) {
        fjs_sb_push_string(vm, &sb, (FjsString *)JS_PTR(kv));
    }
    if (!fjs_sb_push_ascii(&sb, after, (u32)strlen(after))) {
        fjs_sb_free(&sb);
        return JS_EMPTY;
    }
    r = fjs_sb_finish(vm, &sb);
    return r;
}

static int throw_key_error(FjsVM *vm, int error_index, const char *before, u32 key, const char *after) {
    JSValue m = fjs_message_with_key(vm, before, key, after);
    if (m == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    return fjs_throw_error_value(vm, error_index, m);
}

int fjs_throw_cannot_define(FjsVM *vm, u32 key) {
    return throw_key_error(vm, FJS_ERR_TYPE, "Cannot define property '", key, "', object is not extensible");
}

int fjs_throw_read_only(FjsVM *vm, u32 key) {
    return throw_key_error(vm, FJS_ERR_TYPE, "Cannot assign to read only property '", key, "' of object");
}

int fjs_throw_not_a_function(FjsVM *vm, u32 key) {
    return throw_key_error(vm, FJS_ERR_TYPE, "", key, " is not a function");
}

int fjs_throw_cannot_redefine(FjsVM *vm, u32 key) {
    return throw_key_error(vm, FJS_ERR_TYPE, "Cannot redefine property: ", key, "");
}

int fjs_throw_cannot_delete(FjsVM *vm, u32 key) {
    return throw_key_error(vm, FJS_ERR_TYPE, "Cannot delete property '", key, "'");
}

/* "Cannot read properties of undefined (reading 'x')" */
int fjs_throw_no_base(FjsVM *vm, JSValue base, u32 key, int is_set) {
    FjsStrBuilder sb;
    JSValue kv = fjs_key_display_value(vm, key);
    JSValue m;
    fjs_sb_init(&sb);
    if (!fjs_sb_push_ascii(&sb, is_set ? "Cannot set properties of " : "Cannot read properties of ", 27)
        || !fjs_sb_push_ascii(&sb, JS_IS_NULL(base) ? "null" : "undefined", JS_IS_NULL(base) ? 4 : 9)
        || !fjs_sb_push_ascii(&sb, is_set ? " (setting '" : " (reading '", 11)) {
        fjs_sb_free(&sb);
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    if (JS_IS_STRING(kv)) {
        fjs_sb_push_string(vm, &sb, (FjsString *)JS_PTR(kv));
    }
    fjs_sb_push_ascii(&sb, "')", 2);
    m = fjs_sb_finish(vm, &sb);
    if (m == JS_EMPTY) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    return fjs_throw_error_value(vm, FJS_ERR_TYPE, m);
}

void fjs_vm_set_compile_error(FjsVM *vm, int error_index, const char *message, const char *filename,
                              int line, int column) {
    JSValue e = fjs_error_new_cstr(vm, error_index, message);
    if (!JS_IS_OBJECT(e)) {
        fjs_vm_raise_oom(vm);
        return;
    }
    {
        FjsErrorObject *err = (FjsErrorObject *)FJS_OBJ(e);
        FjsStackTrace *t = (FjsStackTrace *)fjs_gc_alloc(vm, FJS_T_STACK_TRACE, (u32)sizeof(FjsStackTrace));
        if (t != 0) {
            t->next = 0;
            t->function_name = JS_UNDEF;
            t->filename = JS_UNDEF;
            t->line = (u32)line;
            t->column = (u32)column;
            if (filename) {
                u32 fk = fjs_key_from_cstr(vm, filename);
                if (fk) {
                    fjs_gc_store(vm, &t->cell, &t->filename, fjs_key_value(vm, fk));
                }
            }
            fjs_gc_store_cell(vm, &err->obj.cell, (void **)&err->stack_trace, (FjsCell *)t);
        }
        fjs_throw_value(vm, e);
    }
}

/* Converts `v` to UTF-8 for the error info; never leaves an exception
 * behind. Uses a VM-owned buffer. */
static char *info_text(FjsVM *vm, JSValue v, int *threw) {
    JSValue s = fjs_to_str(vm, v);
    char *r;
    if (s == JS_EXC) {
        *threw = 1;
        return 0;
    }
    {
        u32 len;
        r = fjs_string_to_utf8(vm, s, &len);
    }
    if (r == 0) {
        r = dup_cstr("");
    }
    return r;
}

/* Fills the FjsErrorInfo fields for the pending (or last uncaught)
 * exception. */
void fjs_error_info_update(FjsVM *vm) {
    JSValue exc = vm->pending_exception_set ? vm->pending_exception : vm->uncaught_exception;
    JSValue name = JS_UNDEF;
    JSValue message = JS_UNDEF;
    JSValue stack = JS_UNDEF;
    char *tn = 0;
    char *tm = 0;
    char *ts = 0;
    int threw = 0;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &name);
    FJS_HANDLE(vm, &message);
    FJS_HANDLE(vm, &stack);
    if (JS_IS_UNDEF(exc) || exc == JS_EMPTY) {
        set_cstr(&vm->error_name, "Error");
        set_cstr(&vm->error_message, "");
        set_cstr(&vm->error_stack, "");
        set_cstr(&vm->error_filename, 0);
        vm->error_line = 0;
        vm->error_column = 0;
    } else if (fjs_is_error_object(exc)) {
        FjsErrorObject *err = (FjsErrorObject *)FJS_OBJ(exc);
        name = fjs_get_value(vm, exc, vm->wk[FJS_WK_name]);
        if (name == JS_EXC) {
            name = JS_UNDEF;
            threw = 1;
        }
        message = fjs_get_value(vm, exc, vm->wk[FJS_WK_message]);
        if (message == JS_EXC) {
            message = JS_UNDEF;
            threw = 1;
        }
        stack = fjs_error_stack_string(vm, exc);
        if (stack == JS_EXC || stack == JS_EMPTY) {
            stack = JS_UNDEF;
            threw = (stack == JS_EXC);
        }
        if (err->stack_trace != 0) {
            FjsStackTrace *t = err->stack_trace;
            vm->error_line = (int)t->line;
            vm->error_column = (int)t->column;
            if (JS_IS_STRING(t->filename)) {
                u32 len;
                char *f = fjs_string_to_utf8(vm, t->filename, &len);
                set_cstr(&vm->error_filename, f);
                fjs_pal_free(f);
            } else {
                set_cstr(&vm->error_filename, 0);
            }
        }
    } else {
        /* thrown primitives and plain objects: name/message properties when
         * they are strings, the value itself otherwise */
        if (JS_IS_OBJECT(exc)) {
            name = fjs_get_value(vm, exc, vm->wk[FJS_WK_name]);
            if (name == JS_EXC) {
                name = JS_UNDEF;
                threw = 1;
            }
            message = fjs_get_value(vm, exc, vm->wk[FJS_WK_message]);
            if (message == JS_EXC) {
                message = JS_UNDEF;
                threw = 1;
            }
        }
        if (!JS_IS_STRING(name) && !JS_IS_STRING(message)) {
            name = JS_UNDEF;
            message = exc;
        }
        if (!JS_IS_STRING(name)) {
            name = JS_UNDEF;
        }
        if (!JS_IS_STRING(message)) {
            message = JS_UNDEF;
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    if (threw && vm->pending_exception != exc) {
        vm->pending_exception = exc;
    }
    if (JS_IS_STRING(name)) {
        tn = info_text(vm, name, &threw);
    }
    if (JS_IS_STRING(message)) {
        tm = info_text(vm, message, &threw);
    }
    if (JS_IS_STRING(stack)) {
        ts = info_text(vm, stack, &threw);
    }
    if (threw && vm->pending_exception != exc) {
        vm->pending_exception = exc;
    }
    set_cstr(&vm->error_name, tn ? tn : "Error");
    set_cstr(&vm->error_message, tm ? tm : "");
    set_cstr(&vm->error_stack, ts ? ts : "");
    fjs_pal_free(tn);
    fjs_pal_free(tm);
    fjs_pal_free(ts);
}

/* ---- roots ---- */

void fjs_vm_mark_roots(FjsVM *vm) {
    u32 i;
    FjsCallFrame *f;
    FjsExecutable *ex;
    FjsModuleRecord *m;
    FjsJob *j;
    if (vm->stack != 0) {
        for (i = 0; i < vm->stack_top; i++) {
            fjs_gc_mark_value(vm, vm->stack[i]);
        }
    }
    fjs_gc_mark_value(vm, vm->pending_exception);
    fjs_gc_mark_value(vm, vm->uncaught_exception);
    fjs_gc_mark_value(vm, vm->result_value);
    fjs_gc_mark_value(vm, vm->oom_error);
    fjs_gc_mark_value(vm, vm->stack_overflow_error);
    fjs_gc_mark_value(vm, vm->interrupt_error);
    fjs_gc_mark_cell(vm, vm->global_object);
    fjs_gc_mark_cell(vm, vm->global_lex_env);
#define FJS_MARK_INTR(name) fjs_gc_mark_cell(vm, vm->intr.name);
    FJS_INTR_OBJECTS(FJS_MARK_INTR)
    FJS_INTR_SYMBOLS(FJS_MARK_INTR)
#undef FJS_MARK_INTR
    for (i = 0; i < FJS_ERR_COUNT; i++) {
        fjs_gc_mark_cell(vm, vm->intr.error_functions[i]);
        fjs_gc_mark_cell(vm, vm->intr.error_prototypes[i]);
    }
    for (i = 0; i < 13; i++) {
        fjs_gc_mark_cell(vm, vm->intr.typedarray_prototypes[i]);
        fjs_gc_mark_cell(vm, vm->intr.typedarray_functions[i]);
    }
    for (i = 0; i < vm->keys.count; i++) {
        fjs_gc_mark_value(vm, vm->keys.keys[i]);
    }
    for (i = 0; i < vm->host_keys_count; i++) {
        fjs_gc_mark_value(vm, vm->host_keys_buffer[i]);
    }
    for (i = 0; i < vm->frame_count; i++) {
        f = &vm->frames[i];
        fjs_gc_mark_cell(vm, f->callee);
        fjs_gc_mark_cell(vm, f->code);
        fjs_gc_mark_cell(vm, f->env);
        fjs_gc_mark_cell(vm, f->storage);
        fjs_gc_mark_cell(vm, f->generator);
        fjs_gc_mark_cell(vm, f->result_promise);
        fjs_gc_mark_value(vm, f->new_target);
    }
    for (ex = vm->executables; ex; ex = ex->next) {
        fjs_gc_mark_cell(vm, ex);
    }
    for (m = vm->modules; m; m = m->next) {
        fjs_gc_mark_cell(vm, m);
    }
    for (j = vm->job_head; j; j = j->next) {
        fjs_gc_mark_cell(vm, j);
    }
    fjs_gc_mark_cell(vm, vm->current_job);
    fjs_gc_mark_value(vm, vm->current_native_callee);
}

/* ---- frames ---- */

FjsCallFrame *fjs_push_frame(FjsVM *vm, JSValue callee, JSValue this_arg, const JSValue *args, u32 argc,
                             JSValue new_target, u32 reg_base) {
    FjsFunction *fn = (FjsFunction *)JS_PTR(callee);
    FjsCodeBlock *code = fn->code;
    FjsCallFrame *frame = frame_alloc(vm);
    JSValue *regs;
    u32 n_regs = code->n_regs;
    u32 n_params = code->n_params;
    u32 start = code->param_start;
    u32 i;
    if (frame == 0 || fjs_stack_reserve(vm, n_regs) != FJS_OK) {
        return 0;
    }
    if (!(code->flags & (CODE_STRICT | CODE_ARROW))) {
        /* sloppy this: null/undefined become the global this, primitives
         * are wrapped */
        if (this_arg == JS_UNDEF || this_arg == JS_NULL) {
            this_arg = vm->global_object ? JS_BOX_PTR(vm->global_object) : JS_UNDEF;
        } else if (!JS_IS_OBJECT(this_arg)) {
            this_arg = fjs_to_object(vm, this_arg);
        }
    }
    regs = vm->stack + reg_base;
    frame->caller = vm->top_frame;
    frame->callee = fn;
    frame->code = code;
    frame->regs = regs;
    frame->pc = code->bytes;
    frame->env = fn->env;
    frame->new_target = new_target;
    frame->args = args;
    frame->storage = 0;
    frame->generator = 0;
    frame->result_promise = 0;
    frame->argc = argc;
    frame->reg_base = reg_base;
    frame->resume_kind = FRAME_RESUME_NONE;
    frame->is_construct_call = (u8)(new_target != JS_UNDEF);
    frame->in_handler = 0;
    vm->stack_top = reg_base + n_regs;
    vm->top_frame = frame;
    vm->frame_count++;
    regs[0] = this_arg;
    if (start + n_params > n_regs) {
        n_params = n_regs > start ? n_regs - start : 0;
    }
    for (i = 0; i < n_params; i++) {
        regs[start + i] = (args && i < argc) ? args[i] : JS_UNDEF;
    }
    for (i = start + n_params; i < n_regs; i++) {
        regs[i] = JS_UNDEF;
    }
    return frame;
}

void fjs_pop_frame(FjsVM *vm) {
    FjsCallFrame *frame = vm->top_frame;
    FjsCallFrame *caller;
    if (frame == 0) {
        return;
    }
    caller = frame->caller;
    vm->frame_count--;
    vm->top_frame = caller;
    if (caller) {
        vm->stack_top = caller->reg_base + caller->code->n_regs;
    } else {
        vm->stack_top = frame->reg_base;
    }
}

/* ---- calls ---- */

static int throw_not_callable(FjsVM *vm, JSValue func, int construct) {
    if (JS_IS_OBJECT(func) && FJS_OBJ(func)->cell.type == FJS_T_FUNCTION
        && (((FjsFunction *)FJS_OBJ(func))->fn_flags & FJS_FN_CLASS_CTOR) && !construct) {
        JSValue name = fjs_function_name_value(vm, FJS_OBJ(func));
        u32 len;
        char *text = JS_IS_STRING(name) ? fjs_string_to_ascii_alloc(vm, name, &len) : 0;
        int r;
        if (text) {
            r = fjs_throw_errorf(vm, FJS_ERR_TYPE, "Class constructor %s cannot be invoked without 'new'", text);
            fjs_pal_free(text);
        } else {
            r = fjs_throw_type_error(vm, "Class constructor cannot be invoked without 'new'");
        }
        return r;
    }
    return fjs_throw_errorf(vm, FJS_ERR_TYPE, "%s is not a %s", fjs_type_desc(func),
                            construct ? "constructor" : "function");
}

/* Copies this and the arguments to the top of the stack so that they stay
 * roots while the callee runs. Returns the argument array. */
static JSValue *push_args(FjsVM *vm, JSValue this_arg, const JSValue *argv, u32 argc) {
    JSValue *buf;
    u32 i;
    if (fjs_stack_reserve(vm, argc + 1) != FJS_OK) {
        return 0;
    }
    buf = vm->stack + vm->stack_top;
    if (argv >= vm->stack && argv < vm->stack + vm->stack_size && argv + argc > buf) {
        for (i = argc; i-- > 0;) {
            buf[1 + i] = argv[i];
        }
    } else {
        for (i = 0; i < argc; i++) {
            buf[1 + i] = argv[i];
        }
    }
    buf[0] = this_arg;
    vm->stack_top += argc + 1;
    return buf + 1;
}

/* [[Call]] (new_target undefined) or [[Construct]] of a callable value.
 * The caller restores vm->stack_top afterwards. */
static JSValue invoke(FjsVM *vm, JSValue func, JSValue this_arg, const JSValue *argv, u32 argc, JSValue new_target) {
    FjsFunction *fn;
    for (;;) {
        FjsObject *obj;
        if (!JS_IS_OBJECT(func)) {
            return JS_EXC;
        }
        obj = FJS_OBJ(func);
        if (!(obj->flags & (new_target == JS_UNDEF ? OBJ_CALLABLE : OBJ_CONSTRUCTOR))) {
            return JS_EXC;
        }
        if (obj->cell.type == FJS_T_PROXY) {
            if (new_target == JS_UNDEF) {
                return fjs_proxy_call(vm, obj, this_arg, (int)argc, argv);
            }
            return fjs_proxy_construct(vm, obj, (int)argc, argv, new_target);
        }
        if (obj->cell.type == FJS_T_HOST) {
            JSValue *args = push_args(vm, this_arg, argv, argc);
            if (args == 0) {
                return JS_EXC;
            }
            return fjs_host_object_call(vm, obj, this_arg, (int)argc, args, new_target);
        }
        fn = (FjsFunction *)obj;
        if (fn->fn_flags & FJS_FN_BOUND) {
            /* bound arguments precede the call arguments */
            u32 n = fn->bound_argc + argc;
            JSValue *buf;
            u32 i;
            if (fjs_stack_reserve(vm, n + 1) != FJS_OK) {
                return JS_EXC;
            }
            buf = vm->stack + vm->stack_top;
            for (i = 0; i < fn->bound_argc; i++) {
                buf[1 + i] = fn->bound_args[i];
            }
            if (argv >= vm->stack && argv < vm->stack + vm->stack_size && argv + argc > buf) {
                for (i = argc; i-- > 0;) {
                    buf[1 + fn->bound_argc + i] = argv[i];
                }
            } else {
                for (i = 0; i < argc; i++) {
                    buf[1 + fn->bound_argc + i] = argv[i];
                }
            }
            buf[0] = fn->bound_this;
            vm->stack_top += n + 1;
            this_arg = fn->bound_this;
            argv = buf + 1;
            argc = n;
            if (new_target == func) {
                new_target = fn->bound_target;
            }
            func = fn->bound_target;
            continue;
        }
        break;
    }
    if (!JS_IS_OBJECT(func) || !(FJS_OBJ(func)->flags & (new_target == JS_UNDEF ? OBJ_CALLABLE : OBJ_CONSTRUCTOR))) {
        return JS_EXC;
    }
    fn = (FjsFunction *)FJS_OBJ(func);
    if (fn->native) {
        JSValue *args = push_args(vm, this_arg, argv, argc);
        JSValue r;
        if (args == 0) {
            return JS_EXC;
        }
        JSValue saved_callee = vm->current_native_callee;
        vm->current_native_callee = func;
        r = fn->native(vm, this_arg, (int)argc, args, new_target);
        vm->current_native_callee = saved_callee;
        if (new_target != JS_UNDEF && r != JS_EXC && !JS_IS_OBJECT(r)) {
            fjs_throw_error(vm, "InternalError", "constructor did not return an object");
            return JS_EXC;
        }
        return r;
    }
    if (new_target == JS_UNDEF && (fn->fn_flags & FJS_FN_CLASS_CTOR)) {
        /* reachable through a bound function */
        throw_not_callable(vm, func, 0);
        return JS_EXC;
    }
    if (fn->fn_flags & FJS_FN_GENERATOR) {
        return fjs_generator_create(vm, func, this_arg, argv, argc, new_target);
    }
    {
        FjsCodeBlock *code = fn->code;
        FjsCallFrame *frame;
        JSValue result;
        int is_async = (code->flags & CODE_ASYNC) != 0;
        if (new_target != JS_UNDEF) {
            if (code->flags & CODE_DERIVED_CTOR) {
                this_arg = JS_EMPTY;   /* this is uninitialized until super() */
            } else {
                this_arg = fjs_create_this(vm, new_target);
                if (this_arg == JS_EXC) {
                    return JS_EXC;
                }
            }
        }
        frame = fjs_push_frame(vm, func, this_arg, argv, argc, new_target, vm->stack_top);
        if (frame == 0) {
            return JS_EXC;
        }
        if (is_async && fjs_async_frame_begin(vm, frame) != FJS_OK) {
            result = JS_EXC;
        } else {
            result = fjs_interp_enter(vm, frame);
            if (is_async) {
                result = fjs_async_frame_result(vm, frame, result);
            } else if (new_target != JS_UNDEF && result != JS_EXC && !JS_IS_OBJECT(result)) {
                if (code->flags & CODE_DERIVED_CTOR) {
                    if (result != JS_UNDEF) {
                        fjs_throw_type_error(vm, "Class constructors may only return object or undefined");
                        result = JS_EXC;
                    } else {
                        result = frame->regs[0];
                        if (!JS_IS_OBJECT(result)) {
                            fjs_throw_reference_error(vm, "must call super constructor before returning from derived constructor");
                            result = JS_EXC;
                        }
                    }
                } else {
                    result = frame->regs[0];
                }
            }
        }
        fjs_pop_frame(vm);
        return result;
    }
}

/* invoke with the TypeError for a value that cannot be called. */
static JSValue invoke_checked(FjsVM *vm, JSValue func, JSValue this_arg, const JSValue *argv, u32 argc, JSValue new_target) {
    int construct = new_target != JS_UNDEF;
    if (!JS_IS_OBJECT(func) || !(FJS_OBJ(func)->flags & (construct ? OBJ_CONSTRUCTOR : OBJ_CALLABLE))) {
        throw_not_callable(vm, func, construct);
        return JS_EXC;
    }
    if (!construct && FJS_CELL_TYPE(func) == FJS_T_FUNCTION
        && (((FjsFunction *)FJS_OBJ(func))->fn_flags & FJS_FN_CLASS_CTOR)) {
        throw_not_callable(vm, func, 0);
        return JS_EXC;
    }
    return invoke(vm, func, this_arg, argv, argc, new_target);
}

JSValue fjs_callv(FjsVM *vm, JSValue func, JSValue this_arg, int argc, const JSValue *argv) {
    u32 saved_top = vm->stack_top;
    JSValue r = invoke_checked(vm, func, this_arg, argv, argc > 0 ? (u32)argc : 0, JS_UNDEF);
    vm->stack_top = saved_top;
    return r;
}

JSValue fjs_constructv(FjsVM *vm, JSValue func, JSValue new_target, int argc, const JSValue *argv) {
    u32 saved_top = vm->stack_top;
    JSValue r;
    if (new_target == JS_UNDEF || !JS_IS_OBJECT(new_target)) {
        new_target = func;
    }
    r = invoke_checked(vm, func, JS_UNDEF, argv, argc > 0 ? (u32)argc : 0, new_target);
    vm->stack_top = saved_top;
    return r;
}

JSValue fjs_call_method(FjsVM *vm, JSValue this_arg, u32 key, int argc, const JSValue *argv) {
    JSValue func = fjs_get_value(vm, this_arg, key);
    if (func == JS_EXC || func == JS_UNDEF) {
        return func;
    }
    if (!fjs_is_callable(func)) {
        fjs_throw_not_a_function(vm, key);
        return JS_EXC;
    }
    return fjs_callv(vm, func, this_arg, argc, argv);
}

/* ---- uncaught exceptions and jobs ---- */

void fjs_report_uncaught(FjsVM *vm) {
    JSValue exc = vm->pending_exception;
    vm->uncaught_exception = exc;
    vm->pending_exception = JS_UNDEF;
    vm->pending_exception_set = 0;
    if (vm->uncaught_handler) {
        vm->uncaught_handler(vm, exc, vm->uncaught_handler_data);
    }
}

int fjs_enqueue_job(FjsVM *vm, FjsJobFunc func, JSValue a, JSValue b, JSValue c, JSValue d) {
    FjsJob *job = (FjsJob *)fjs_gc_alloc(vm, FJS_T_JOB, (u32)sizeof(FjsJob));
    if (job == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    job->func = func;
    fjs_gc_store(vm, &job->cell, &job->a, a);
    fjs_gc_store(vm, &job->cell, &job->b, b);
    fjs_gc_store(vm, &job->cell, &job->c, c);
    fjs_gc_store(vm, &job->cell, &job->d, d);
    job->next = 0;
    if (vm->job_tail) {
        fjs_gc_store_cell(vm, &vm->job_tail->cell, (void **)&vm->job_tail->next, &job->cell);
    } else {
        vm->job_head = job;
    }
    vm->job_tail = job;
    vm->job_count++;
    return FJS_OK;
}

int fjs_run_jobs(FjsVM *vm) {
    int status = FJS_OK;
    for (;;) {
        while (vm->job_head) {
            FjsJob *job = vm->job_head;
            vm->job_head = job->next;
            if (vm->job_tail == job) {
                vm->job_tail = 0;
            }
            job->next = 0;
            vm->job_count--;
            vm->current_job = job;
            job->func(vm, job);
            vm->current_job = 0;
            if (vm->pending_exception_set) {
                status = FJS_EXCEPTION;
                fjs_report_uncaught(vm);
            }
        }
        if (vm->pending_cleanup_count == 0) {
            break;
        }
        /* FinalizationRegistry cleanups due after a collection */
        fjs_finalization_run_pending(vm);
    }
    return status;
}

/* ---- persistent roots ---- */

JSValue fjs_persistent_add(FjsVM *vm, JSValue v) {
    FjsPersistent *p = vm->persistents;
    FjsPersistent *n;
    for (; p; p = p->next) {
        if (p->value == v) {
            p->count++;
            return v;
        }
    }
    n = (FjsPersistent *)fjs_pal_alloc((unsigned long)sizeof(FjsPersistent));
    if (n == 0) {
        return JS_EMPTY;
    }
    n->next = vm->persistents;
    n->value = v;
    n->count = 1;
    vm->persistents = n;
    return v;
}

int fjs_persistent_remove(FjsVM *vm, JSValue v) {
    FjsPersistent *p = vm->persistents;
    FjsPersistent *prev = 0;
    for (; p; prev = p, p = p->next) {
        if (p->value == v) {
            if (--p->count == 0) {
                if (prev) {
                    prev->next = p->next;
                } else {
                    vm->persistents = p->next;
                }
                fjs_pal_free(p);
            }
            return FJS_OK;
        }
    }
    return FJS_INVALID_ARGUMENT;
}
