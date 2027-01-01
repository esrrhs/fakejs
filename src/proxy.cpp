/* Proxy exotic objects (10.5). */
#include "fakejs_internal.h"

/* not yet installed: no Proxy constructor exists until the traps are in place */
static int proxy_unavailable(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    (void)obj;
    (void)key;
    (void)desc;
    fjs_throw_error(vm, "InternalError", "proxy objects are not supported yet");
    return FJS_EXCEPTION;
}

static int proxy_unavailable_get(FjsVM *vm, FjsObject *obj, u32 key, JSValue receiver, JSValue *out) {
    (void)key;
    (void)receiver;
    (void)out;
    proxy_unavailable(vm, obj, 0, 0);
    return FJS_EXCEPTION;
}

static int proxy_unavailable_set(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, JSValue receiver) {
    (void)key;
    (void)value;
    (void)receiver;
    proxy_unavailable(vm, obj, 0, 0);
    return FJS_EXCEPTION;
}

static int proxy_unavailable_never(FjsVM *vm, FjsObject *obj, u32 key) {
    (void)key;
    proxy_unavailable(vm, obj, 0, 0);
    return FJS_EXCEPTION;
}

static int proxy_unavailable_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list) {
    (void)list;
    proxy_unavailable(vm, obj, 0, 0);
    return FJS_EXCEPTION;
}

static int proxy_unavailable_proto(FjsVM *vm, FjsObject *obj, JSValue *out) {
    (void)out;
    proxy_unavailable(vm, obj, 0, 0);
    return FJS_EXCEPTION;
}

static int proxy_unavailable_setproto(FjsVM *vm, FjsObject *obj, JSValue proto) {
    (void)proto;
    proxy_unavailable(vm, obj, 0, 0);
    return FJS_EXCEPTION;
}

static int proxy_never(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    (void)obj;
    return 0;
}

const FjsExoticOps fjs_ops_proxy = {
    proxy_unavailable, proxy_unavailable, proxy_unavailable_get, proxy_unavailable_set, proxy_unavailable_never,
    proxy_unavailable_never, proxy_unavailable_keys, proxy_unavailable_proto, proxy_unavailable_setproto,
    proxy_never, proxy_never, proxy_never
};

JSValue fjs_proxy_call(FjsVM *vm, FjsObject *proxy, JSValue this_arg, int argc, const JSValue *argv) {
    (void)proxy;
    (void)this_arg;
    (void)argc;
    (void)argv;
    fjs_throw_error(vm, "InternalError", "proxy objects are not supported yet");
    return JS_EXC;
}

JSValue fjs_proxy_construct(FjsVM *vm, FjsObject *proxy, int argc, const JSValue *argv, JSValue new_target) {
    (void)proxy;
    (void)argc;
    (void)argv;
    (void)new_target;
    fjs_throw_error(vm, "InternalError", "proxy objects are not supported yet");
    return JS_EXC;
}

JSValue fjs_proxy_new(FjsVM *vm, JSValue target, JSValue handler) {
    (void)target;
    (void)handler;
    fjs_throw_error(vm, "InternalError", "proxy objects are not supported yet");
    return JS_EXC;
}
