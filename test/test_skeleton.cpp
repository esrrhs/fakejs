package fakejs;

int printf(char *fmt, ...);

char *fjs_version(void);
char *fjs_backend_name(int backend);
int fjs_parse_backend(char *name, int *out);
int fjs_backend_count(void);
int fjs_backend_enabled(int backend);
int fjs_streq(char *a, char *b);
typedef struct FjsEngine FjsEngine;
FjsEngine *fjs_engine_create(int backend, unsigned long heap_limit_bytes);
void fjs_engine_destroy(FjsEngine *engine);
int fjs_engine_backend(FjsEngine *engine);
int fjs_eval(FjsEngine *engine, char *source, unsigned long length, char *filename);
int fjs_collect_garbage(FjsEngine *engine);
int fjs_run_microtasks(FjsEngine *engine);
int fjs_step_event_loop(FjsEngine *engine);
int fjs_interrupt(FjsEngine *engine);

int failures = 0;

void check(int condition, char *message) {
    if (!condition) {
        printf("FAIL: %s\n", message);
        failures = failures + 1;
    }
}

int main(void) {
    int i;
    int parsed = -1;
    FjsEngine *engine;

    check(fjs_streq(fjs_version(), "0.2.0"), "version");
    check(fjs_backend_count() == 5, "five backends");
    for (i = 0; i < fjs_backend_count(); i = i + 1) {
        check(fjs_parse_backend(fjs_backend_name(i), &parsed) == 0 && parsed == i, "parse backend");
        engine = fjs_engine_create(i, 1024);
        if (!fjs_backend_enabled(i)) {
            check(engine == 0, "disabled backend rejected");
        } else {
            check(engine != 0, "enabled backend created");
            if (engine != 0) {
                check(fjs_engine_backend(engine) == i, "selected backend");
                check(fjs_eval(engine, "1", 1, "<test>") == 1, "eval stub");
                fjs_engine_destroy(engine);
            }
        }
    }
    check(fjs_parse_backend("invalid", &parsed) != 0, "invalid backend");
    engine = fjs_engine_create(0, 0);
    check(engine == 0, "zero heap limit");
    engine = fjs_engine_create(0, 1024);
    check(engine != 0, "default interp");
    if (engine != 0) {
        check(fjs_collect_garbage(engine) == 1, "gc stub");
        check(fjs_run_microtasks(engine) == 1, "jobs stub");
        check(fjs_step_event_loop(engine) == 1, "event loop stub");
        check(fjs_interrupt(engine) == 0, "interrupt");
        check(fjs_eval(engine, "1", 1, "<test>") == 5, "interrupted eval");
        fjs_engine_destroy(engine);
    }
    return failures == 0 ? 0 : 1;
}
