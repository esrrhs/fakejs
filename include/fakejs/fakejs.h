/* Host-side C ABI for embedding FakeJS.
 * This header uses the C preprocessor and is not a fakecc input.
 * fakecc sources live under src/ and use package declarations instead.
 */
#ifndef FAKEJS_H
#define FAKEJS_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FjsEngine FjsEngine;

enum FjsBackend {
    FJS_BACKEND_INTERP = 0,
    FJS_BACKEND_FAKECC = 1,
    FJS_BACKEND_TCC = 2,
    FJS_BACKEND_GCC = 3,
    FJS_BACKEND_LLVM = 4
};

enum FjsStatus {
    FJS_OK = 0,
    FJS_NOT_IMPLEMENTED = 1,
    FJS_INVALID_ARGUMENT = 2,
    FJS_UNSUPPORTED_BACKEND = 3,
    FJS_OUT_OF_MEMORY = 4,
    FJS_INTERRUPTED = 5
};

typedef struct FjsBackendInfo {
    int type;
    const char *name;
    const char *description;
    int enabled;
    int implemented;
} FjsBackendInfo;

const char *fjs_version(void);
const char *fjs_backend_name(int backend);
int fjs_parse_backend(const char *name, int *out);
int fjs_backend_count(void);
int fjs_backend_info(int index, FjsBackendInfo *out);

/* One engine is one tab-sized isolate. backend is fixed for its lifetime. */
FjsEngine *fjs_engine_create(int backend, unsigned long heap_limit_bytes);
void fjs_engine_destroy(FjsEngine *engine);
int fjs_engine_backend(const FjsEngine *engine);

/* Evaluate a whole script. Currently returns FJS_NOT_IMPLEMENTED. */
int fjs_eval(FjsEngine *engine, const char *source, unsigned long length,
             const char *filename);

int fjs_collect_garbage(FjsEngine *engine);
int fjs_run_microtasks(FjsEngine *engine);
int fjs_step_event_loop(FjsEngine *engine);

/* Ask a running script to stop at the next safepoint. */
int fjs_interrupt(FjsEngine *engine);

#ifdef __cplusplus
}
#endif

#endif
