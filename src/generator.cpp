/* Generators and async generators. */
#include "fakejs_internal.h"

JSValue fjs_generator_create(FjsVM *vm, JSValue func, JSValue this_arg, const JSValue *argv, u32 argc, JSValue new_target) {
    (void)func;
    (void)this_arg;
    (void)argv;
    (void)argc;
    (void)new_target;
    fjs_throw_error(vm, "InternalError", "generator functions are not supported yet");
    return JS_EXC;
}
