/* Promises, async functions and the job types they use. */
#include "fakejs_internal.h"

int fjs_async_frame_begin(FjsVM *vm, FjsCallFrame *frame) {
    (void)frame;
    fjs_throw_error(vm, "InternalError", "async functions are not supported yet");
    return FJS_EXCEPTION;
}

JSValue fjs_async_frame_result(FjsVM *vm, FjsCallFrame *frame, JSValue interp_result) {
    (void)vm;
    (void)frame;
    return interp_result;
}
