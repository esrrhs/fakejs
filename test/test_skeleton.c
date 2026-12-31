#include "fakejs_internal.h"

#include <stdio.h>

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        printf("FAIL: %s\n", message);
        failures = failures + 1;
    }
}

int main(void) {
    int i;
    int parsed = -1;
    FjsEngine *engine;

    check(fjs_streq(fjs_version(), "0.3.0"), "version");
    check(fjs_backend_count() == 5, "five backends");
    for (i = 0; i < fjs_backend_count(); i = i + 1) {
        check(fjs_parse_backend(fjs_backend_name(i), &parsed) == FJS_OK && parsed == i,
              "parse backend");
        engine = fjs_engine_create(i, 1024);
        if (!fjs_backend_enabled(i)) {
            check(engine == 0, "disabled backend rejected");
        } else {
            check(engine != 0, "enabled backend created");
            if (engine != 0) {
                check(fjs_engine_backend(engine) == i, "selected backend");
                check(fjs_eval(engine, "1", 1, "<test>") == FJS_NOT_IMPLEMENTED, "eval stub");
                fjs_engine_destroy(engine);
            }
        }
    }
    check(fjs_parse_backend("invalid", &parsed) != FJS_OK, "invalid backend");
    engine = fjs_engine_create(0, 0);
    check(engine == 0, "zero heap limit");
    engine = fjs_engine_create(FJS_BACKEND_INTERP, 1024);
    check(engine != 0, "default interp");
    if (engine != 0) {
        check(fjs_collect_garbage(engine) == FJS_NOT_IMPLEMENTED, "gc stub");
        check(fjs_run_microtasks(engine) == FJS_NOT_IMPLEMENTED, "jobs stub");
        check(fjs_step_event_loop(engine) == FJS_NOT_IMPLEMENTED, "event loop stub");
        check(fjs_interrupt(engine) == FJS_OK, "interrupt");
        check(fjs_eval(engine, "1", 1, "<test>") == FJS_INTERRUPTED, "interrupted eval");
        fjs_engine_destroy(engine);
    }
    return failures == 0 ? 0 : 1;
}
