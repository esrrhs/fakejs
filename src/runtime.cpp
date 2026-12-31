package fakejs;

void *fjs_pal_alloc(unsigned long size);
void fjs_pal_free(void *ptr);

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

class FjsEngine {
public:
    int backend;
    unsigned long heap_limit_bytes;
    int interrupted;

    int backend_id() { return this->backend; }
};

char *fjs_version(void) {
    return "0.2.0";
}

int fjs_streq(char *a, char *b) {
    unsigned long i = 0;
    if (a == 0 || b == 0) {
        return 0;
    }
    while (a[i] != 0 && b[i] != 0) {
        if (a[i] != b[i]) {
            return 0;
        }
        i = i + 1;
    }
    return a[i] == b[i];
}

char *fjs_backend_name(int backend) {
    if (backend == FJS_BACKEND_INTERP) return "interp";
    if (backend == FJS_BACKEND_FAKECC) return "fakecc";
    if (backend == FJS_BACKEND_TCC) return "tcc";
    if (backend == FJS_BACKEND_GCC) return "gcc";
    if (backend == FJS_BACKEND_LLVM) return "llvm";
    return "unknown";
}

int fjs_parse_backend(char *name, int *out) {
    if (name == 0 || out == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    if (fjs_streq(name, "interp")) { *out = FJS_BACKEND_INTERP; return FJS_OK; }
    if (fjs_streq(name, "fakecc")) { *out = FJS_BACKEND_FAKECC; return FJS_OK; }
    if (fjs_streq(name, "tcc")) { *out = FJS_BACKEND_TCC; return FJS_OK; }
    if (fjs_streq(name, "gcc")) { *out = FJS_BACKEND_GCC; return FJS_OK; }
    if (fjs_streq(name, "llvm")) { *out = FJS_BACKEND_LLVM; return FJS_OK; }
    return FJS_INVALID_ARGUMENT;
}

int fjs_backend_enabled(int backend) {
    if (backend == FJS_BACKEND_INTERP) return 1;
    if (backend == FJS_BACKEND_FAKECC) return 1;
    if (backend == FJS_BACKEND_TCC) return 1;
    if (backend == FJS_BACKEND_GCC) return 1;
    if (backend == FJS_BACKEND_LLVM) return 0;
    return 0;
}

int fjs_backend_count(void) {
    return 5;
}

char *fjs_backend_description(int backend) {
    if (backend == FJS_BACKEND_INTERP) return "register bytecode interpreter";
    if (backend == FJS_BACKEND_FAKECC) return "fakecc C-codegen backend for host and fakeos";
    if (backend == FJS_BACKEND_TCC) return "optional host TCC C JIT";
    if (backend == FJS_BACKEND_GCC) return "optional host GCC shared-library C JIT";
    if (backend == FJS_BACKEND_LLVM) return "optional host LLVM/Clang JIT";
    return "unknown";
}

FjsEngine *fjs_engine_create(int backend, unsigned long heap_limit_bytes) {
    FjsEngine *engine;
    if (backend < FJS_BACKEND_INTERP || backend > FJS_BACKEND_LLVM) {
        return 0;
    }
    if (!fjs_backend_enabled(backend)) {
        return 0;
    }
    if (heap_limit_bytes == 0) {
        return 0;
    }
    engine = (FjsEngine *)fjs_pal_alloc(sizeof(FjsEngine));
    if (engine == 0) {
        return 0;
    }
    engine->backend = backend;
    engine->heap_limit_bytes = heap_limit_bytes;
    engine->interrupted = 0;
    return engine;
}

void fjs_engine_destroy(FjsEngine *engine) {
    fjs_pal_free(engine);
}

int fjs_engine_backend(FjsEngine *engine) {
    if (engine == 0) {
        return -1;
    }
    return engine->backend_id();
}

int fjs_eval(FjsEngine *engine, char *source, unsigned long length, char *filename) {
    (void)source;
    (void)length;
    (void)filename;
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    if (engine->interrupted) {
        return FJS_INTERRUPTED;
    }
    return FJS_NOT_IMPLEMENTED;
}

int fjs_collect_garbage(FjsEngine *engine) {
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    return FJS_NOT_IMPLEMENTED;
}

int fjs_run_microtasks(FjsEngine *engine) {
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    return FJS_NOT_IMPLEMENTED;
}

int fjs_step_event_loop(FjsEngine *engine) {
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    return FJS_NOT_IMPLEMENTED;
}

int fjs_interrupt(FjsEngine *engine) {
    if (engine == 0) {
        return FJS_INVALID_ARGUMENT;
    }
    engine->interrupted = 1;
    return FJS_OK;
}
