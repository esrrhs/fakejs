/* Public C ABI for embedding FakeJS.
 * This header is ordinary C and is compiled directly by GCC.
 */
#ifndef FAKEJS_H
#define FAKEJS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FjsEngine FjsEngine;

/* A JavaScript value on the C ABI is the raw 64-bit NaN-boxed encoding. */
typedef unsigned long long fjs_value;

enum FjsBackend {
    FJS_BACKEND_INTERP = 0,
    FJS_BACKEND_FAKECC = 1,
    FJS_BACKEND_TCC = 2,
    FJS_BACKEND_GCC = 3,
    FJS_BACKEND_LLVM = 4,
    /* Direct machine-code baseline JIT (arm64 / x86-64). In-process, no
     * external compiler; uses writable-then-executable code pages. */
    FJS_BACKEND_NATIVE = 5
};

enum FjsStatus {
    FJS_OK = 0,
    FJS_NOT_IMPLEMENTED = 1,
    FJS_INVALID_ARGUMENT = 2,
    FJS_UNSUPPORTED_BACKEND = 3,
    FJS_OUT_OF_MEMORY = 4,
    FJS_INTERRUPTED = 5,
    FJS_COMPILE_ERROR = 6,
    FJS_EXCEPTION = 7,
    FJS_STACK_OVERFLOW = 8,
    FJS_TYPE_ERROR = 9
};

/* Execution kinds of fjs_eval_script. */
enum FjsEvalKind {
    FJS_EVAL_SCRIPT = 0,
    FJS_EVAL_MODULE = 1,
    FJS_EVAL_INDIRECT = 2,
    FJS_EVAL_DIRECT = 3
};

typedef struct FjsErrorInfo {
    const char *name;      /* "TypeError", "SyntaxError", ... (engine owned) */
    const char *message;   /* engine owned, UTF-8 */
    const char *stack;     /* engine owned, UTF-8, may be "" */
    const char *filename;  /* engine owned, UTF-8 */
    int line;
    int column;
} FjsErrorInfo;

typedef struct FjsGcStats {
    unsigned long heap_bytes;
    unsigned long heap_bytes_limit;
    unsigned long live_objects;
    unsigned long total_allocations;
    unsigned long minor_collections;
    unsigned long major_collections;
    unsigned long last_major_marked;
    unsigned long last_major_freed_bytes;
    unsigned long last_major_ns;
    unsigned long last_minor_ns;
} FjsGcStats;

/* ---- Version and backends ---- */
const char *fjs_version(void);
const char *fjs_backend_name(int backend);
int fjs_parse_backend(const char *name, int *out);
int fjs_backend_count(void);
int fjs_backend_enabled(int backend);
const char *fjs_backend_description(int backend);

/* ---- Engine ---- */
/* One engine is one tab-sized isolate. backend is fixed for its lifetime. */
FjsEngine *fjs_engine_create(int backend, unsigned long heap_limit_bytes);
void fjs_engine_destroy(FjsEngine *engine);
int fjs_engine_backend(const FjsEngine *engine);

/* Evaluate a whole script. On FJS_OK the completion value is available via
 * fjs_get_result(). On FJS_EXCEPTION the thrown value is available via
 * fjs_get_exception(). */
int fjs_eval(FjsEngine *engine, const char *source, unsigned long length,
             const char *filename);
int fjs_eval_kind(FjsEngine *engine, const char *source, unsigned long length,
                  const char *filename, int kind);
fjs_value fjs_get_result(FjsEngine *engine);
fjs_value fjs_get_exception(FjsEngine *engine);
const FjsErrorInfo *fjs_get_error_info(FjsEngine *engine);
void fjs_clear_exception(FjsEngine *engine);

/* ---- Values ---- */
int fjs_is_undefined(fjs_value v);
int fjs_is_null(fjs_value v);
int fjs_is_boolean(fjs_value v);
int fjs_is_number(fjs_value v);
int fjs_is_int32(fjs_value v);
int fjs_is_string(fjs_value v);
int fjs_is_symbol(fjs_value v);
int fjs_is_bigint(fjs_value v);
int fjs_is_object(fjs_value v);
int fjs_is_function(fjs_value v);
int fjs_is_array(fjs_value v);
int fjs_is_error(fjs_value v);
int fjs_is_promise(fjs_value v);
int fjs_strict_equals(fjs_value a, fjs_value b);

fjs_value fjs_undefined(void);
fjs_value fjs_null(void);
fjs_value fjs_true(void);
fjs_value fjs_false(void);
fjs_value fjs_new_number(double d);
fjs_value fjs_new_int32(int i);
fjs_value fjs_new_bool(int b);
double fjs_as_number(fjs_value v);
int fjs_as_int32(fjs_value v);
int fjs_as_bool(fjs_value v);
int fjs_get_int32(fjs_value v, int *out);

/* Conversions may run JavaScript (valueOf/toString) and may throw. They
 * return FJS_OK or FJS_EXCEPTION. */
int fjs_to_number(FjsEngine *engine, fjs_value v, double *out);
int fjs_to_int32(FjsEngine *engine, fjs_value v, int *out);
int fjs_to_int64(FjsEngine *engine, fjs_value v, long long *out);
int fjs_to_string(FjsEngine *engine, fjs_value v, fjs_value *out);
/* Convenience: ToStringLength-bounded UTF-8 copy of ToString(v). The buffer
 * is owned by the engine and valid until the next fjs_to_string_utf8 call. */
int fjs_to_string_utf8(FjsEngine *engine, fjs_value v, const char **out_utf8, unsigned long *out_length);

fjs_value fjs_new_string_utf8(FjsEngine *engine, const char *utf8, unsigned long length);
fjs_value fjs_new_string_utf16(FjsEngine *engine, const unsigned short *utf16, unsigned long length);
unsigned long fjs_string_length(FjsEngine *engine, fjs_value v);
int fjs_string_get_utf8(FjsEngine *engine, fjs_value v, const char **out_utf8, unsigned long *out_length);
int fjs_string_get_utf16(FjsEngine *engine, fjs_value v, const unsigned short **out_utf16, unsigned long *out_length);

/* Persistent roots: values held by the host across calls that may run JS or
 * collect garbage must be pinned. fjs_pin returns a new reference; the
 * pinned value stays valid until fjs_unpin is called the same number of
 * times. */
fjs_value fjs_pin(FjsEngine *engine, fjs_value v);
void fjs_unpin(FjsEngine *engine, fjs_value v);

/* ---- Objects ---- */
fjs_value fjs_new_object(FjsEngine *engine);
fjs_value fjs_new_array(FjsEngine *engine);
fjs_value fjs_new_symbol(FjsEngine *engine, const char *description_utf8);
fjs_value fjs_get_global_object(FjsEngine *engine);
fjs_value fjs_get_prototype_of(FjsEngine *engine, fjs_value obj);
int fjs_set_prototype_of(FjsEngine *engine, fjs_value obj, fjs_value proto);
int fjs_get_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, fjs_value *out);
int fjs_set_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, fjs_value value);
int fjs_has_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, int *out);
int fjs_delete_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, int *out);
int fjs_get_property_value(FjsEngine *engine, fjs_value obj, fjs_value key, fjs_value *out);
int fjs_set_property_value(FjsEngine *engine, fjs_value obj, fjs_value key, fjs_value value);
int fjs_define_property(FjsEngine *engine, fjs_value obj, const char *key_utf8, fjs_value value,
                        int writable, int enumerable, int configurable);
int fjs_get_array_length(FjsEngine *engine, fjs_value array, unsigned long *out);
int fjs_array_get(FjsEngine *engine, fjs_value array, unsigned long index, fjs_value *out);
int fjs_array_set(FjsEngine *engine, fjs_value array, unsigned long index, fjs_value value);
int fjs_array_push(FjsEngine *engine, fjs_value array, fjs_value value);

/* ---- Calls ---- */
int fjs_call(FjsEngine *engine, fjs_value callee, fjs_value this_val,
             const fjs_value *argv, int argc, fjs_value *out);
int fjs_construct(FjsEngine *engine, fjs_value callee, const fjs_value *argv,
                  int argc, fjs_value *out);
int fjs_instanceof(FjsEngine *engine, fjs_value value, fjs_value ctor, int *out);

/* ---- Exceptions ---- */
/* fjs_throw_value takes ownership of nothing; the value is copied into the
 * engine's pending exception slot. Both return FJS_EXCEPTION. */
int fjs_throw_value(FjsEngine *engine, fjs_value v);
int fjs_throw_error(FjsEngine *engine, const char *error_name, const char *message_utf8);
int fjs_throw_errorf(FjsEngine *engine, const char *error_name, const char *format, ...);

/* ---- Host functions ---- */
/* A host function returns a value, or calls fjs_throw_* and returns
 * fjs_exception_marker(). Extra arguments are always supplied as a dense
 * argv of argc entries; this_val is never NULL/undefined-normalised. */
fjs_value fjs_exception_marker(void);
typedef fjs_value (*FjsHostFunction)(FjsEngine *engine, fjs_value this_val,
                                     int argc, const fjs_value *argv, void *user_data);
fjs_value fjs_new_function(FjsEngine *engine, const char *name_utf8, int length,
                           FjsHostFunction fn, void *user_data);
int fjs_set_global_function(FjsEngine *engine, const char *name_utf8, int length,
                            FjsHostFunction fn, void *user_data);
int fjs_set_property_function(FjsEngine *engine, fjs_value obj, const char *name_utf8,
                              int length, FjsHostFunction fn, void *user_data);

/* Host objects: objects whose exotic behaviour is implemented by the host
 * (window, document, DOM nodes, ...). Every callback may be NULL, meaning
 * the ordinary ordinary-object behaviour is used. Callbacks that fail must
 * call fjs_throw_* and return FJS_EXCEPTION (or 0 for "not found" in get). */
typedef struct FjsHostObjectClass FjsHostObjectClass;
struct FjsHostObjectClass {
    const char *name;                 /* used by Object.prototype.toString */
    void (*finalize)(FjsEngine *engine, void *user_data);
    /* get: return 1 and set *out, 0 if the property does not exist, or
     * FJS_EXCEPTION after throwing. */
    int (*get)(FjsEngine *engine, void *user_data, fjs_value key, fjs_value *out);
    /* set: return 1 if handled, 0 to fall back to ordinary definition. */
    int (*set)(FjsEngine *engine, void *user_data, fjs_value key, fjs_value value);
    /* has: return 1/0, or FJS_EXCEPTION. NULL means "ask get". */
    int (*has)(FjsEngine *engine, void *user_data, fjs_value key);
    int (*delete_property)(FjsEngine *engine, void *user_data, fjs_value key, int *out);
    /* own_keys: append key values (strings) to the engine by calling
     * fjs_host_class_push_key(engine, key) repeatedly. */
    int (*own_keys)(FjsEngine *engine, void *user_data);
    /* get_own_property_descriptor: return 1 and set *out to a descriptor
     * object ({value, writable, enumerable, configurable} or {get, set}), 0
     * when the host has no such property, or FJS_EXCEPTION after throwing. */
    int (*get_own_property_descriptor)(FjsEngine *engine, void *user_data, fjs_value key, fjs_value *out);
    int (*call)(FjsEngine *engine, void *user_data, fjs_value this_val, int argc,
                const fjs_value *argv, fjs_value *out);
    int (*construct)(FjsEngine *engine, void *user_data, int argc, const fjs_value *argv,
                     fjs_value new_target, fjs_value *out);
    void *(*construct_data)(FjsEngine *engine, int argc, const fjs_value *argv); /* may be NULL */
};
fjs_value fjs_new_host_object(FjsEngine *engine, const FjsHostObjectClass *cls, void *user_data);
/* Like fjs_new_host_object, with an explicit prototype object. */
fjs_value fjs_new_host_object_with_proto(FjsEngine *engine, const FjsHostObjectClass *cls, void *user_data,
                                        fjs_value prototype);
void *fjs_get_host_data(FjsEngine *engine, fjs_value obj);
const FjsHostObjectClass *fjs_get_host_class(FjsEngine *engine, fjs_value obj);
/* Registers a constructor function `name` whose instances are host objects
 * of `cls` with `prototype`. Returns the constructor. */
fjs_value fjs_register_host_class(FjsEngine *engine, const char *name_utf8,
                                  const FjsHostObjectClass *cls, fjs_value prototype,
                                  void *user_data);
void fjs_host_class_push_key(FjsEngine *engine, fjs_value key);

/* ---- Garbage collection ---- */
int fjs_collect_garbage(FjsEngine *engine);
int fjs_gc_stats(FjsEngine *engine, FjsGcStats *out);
/* GC stress: collect on every Nth allocation (1 = always). */
void fjs_set_gc_stress(FjsEngine *engine, int every_n_allocations);

/* ---- Jobs and event loop ---- */
int fjs_run_microtasks(FjsEngine *engine);
int fjs_step_event_loop(FjsEngine *engine);
int fjs_has_pending_jobs(FjsEngine *engine);
int fjs_queue_microtask(FjsEngine *engine, fjs_value function);

/* Host macrotasks: the host enqueues callbacks; fjs_step_event_loop runs one
 * macrotask (if any) and then drains the microtask queue. */
typedef void (*FjsTaskCallback)(FjsEngine *engine, void *user_data);
int fjs_enqueue_macrotask(FjsEngine *engine, FjsTaskCallback callback, void *user_data);

/* ---- Interrupt ---- */
/* Ask a running script to stop at the next safepoint. */
int fjs_interrupt(FjsEngine *engine);
void fjs_clear_interrupt(FjsEngine *engine);
/* Poll should_interrupt at safepoints; a non-zero return stops the script. */
void fjs_set_interrupt_poll(FjsEngine *engine, int (*should_interrupt)(void *user_data), void *user_data);

/* ---- Modules ---- */
/* Loader returns FJS_OK and hands over the module source (UTF-8) or throws.
 * The returned buffer must stay valid until the call returns; the engine
 * copies it. referencer_filename may be NULL. resolved_name is owned by the
 * engine (copied). */
typedef int (*FjsModuleLoader)(FjsEngine *engine, const char *specifier,
                               const char *referencer_filename, const char **out_source,
                               unsigned long *out_source_length, const char **out_resolved_name,
                               void *user_data);
void fjs_set_module_loader(FjsEngine *engine, FjsModuleLoader loader, void *user_data);
int fjs_module_instantiate(FjsEngine *engine, const char *resolved_name);

/* ---- Hooks ---- */
/* Called for uncaught exceptions at the end of fjs_run_microtasks /
 * fjs_step_event_loop / script evaluation when report_uncaught is set. */
typedef void (*FjsUncaughtHandler)(FjsEngine *engine, fjs_value exception, void *user_data);
void fjs_set_uncaught_handler(FjsEngine *engine, FjsUncaughtHandler handler, void *user_data);

/* ---- Options ---- */
void fjs_set_option(FjsEngine *engine, const char *name, const char *value);

#ifdef __cplusplus
}
#endif

#endif
