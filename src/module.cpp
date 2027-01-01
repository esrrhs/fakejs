/* ECMAScript modules: records, linking, evaluation and the namespace
 * exotic objects. */
#include "fakejs_internal.h"

static int ns_unavailable(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    (void)obj;
    (void)key;
    (void)desc;
    fjs_throw_error(vm, "InternalError", "modules are not supported yet");
    return FJS_EXCEPTION;
}

static int ns_never(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    (void)obj;
    return 0;
}

const FjsExoticOps fjs_ops_namespace = {
    ns_unavailable, ns_unavailable, fjs_ordinary_get, fjs_ordinary_set, fjs_ordinary_has, fjs_ordinary_delete,
    fjs_ordinary_own_keys, fjs_ordinary_get_proto, fjs_ordinary_set_proto, fjs_ordinary_is_extensible,
    fjs_ordinary_prevent_extensions, ns_never
};
