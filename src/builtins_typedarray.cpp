/* ArrayBuffer, typed arrays and DataView. */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

FjsBuffer *fjs_buffer_new(FjsVM *vm, u32 size) {
    FjsBuffer *buf = (FjsBuffer *)fjs_gc_alloc(vm, FJS_T_BUFFER, (u32)sizeof(FjsBuffer));
    if (buf == 0) {
        fjs_vm_raise_oom(vm);
        return 0;
    }
    buf->data = 0;
    if (size) {
        buf->data = (u8 *)fjs_pal_alloc(size);
        if (buf->data == 0) {
            buf->cell.type = FJS_T_FREE;
            buf->cell.gc &= (u8)~FJS_GC_ALLOCATED;
            fjs_vm_raise_oom(vm);
            return 0;
        }
        memset(buf->data, 0, (size_t)size);
    }
    buf->size = size;
    buf->refcount = 1;
    return buf;
}

void fjs_buffer_release(FjsVM *vm, FjsBuffer *buf) {
    (void)vm;
    if (buf->data) {
        fjs_pal_free(buf->data);
        buf->data = 0;
    }
    buf->size = 0;
}

/* Typed array internal methods (10.4.5) are installed with the typed arrays
 * themselves; until then indexed access reports the objects as sealed. */
static int ta_unavailable(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    (void)obj;
    (void)key;
    (void)desc;
    fjs_throw_error(vm, "InternalError", "typed arrays are not supported yet");
    return FJS_EXCEPTION;
}

static int ta_never(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    (void)obj;
    return 0;
}

const FjsExoticOps fjs_ops_typedarray = {
    ta_unavailable, ta_unavailable, fjs_ordinary_get, fjs_ordinary_set, fjs_ordinary_has, fjs_ordinary_delete,
    fjs_ordinary_own_keys, fjs_ordinary_get_proto, fjs_ordinary_set_proto, fjs_ordinary_is_extensible,
    fjs_ordinary_prevent_extensions, ta_never
};
