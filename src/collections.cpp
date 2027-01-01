/* Map, Set, WeakMap, WeakSet and their storage. */
#include "fakejs_internal.h"

void fjs_map_data_free(FjsVM *vm, FjsMapData *md) {
    (void)vm;
    fjs_pal_free(md->entries);
    fjs_pal_free(md->order);
    md->entries = 0;
    md->order = 0;
}

void fjs_weak_data_free(FjsVM *vm, FjsWeakData *wd) {
    (void)vm;
    fjs_pal_free(wd->keys);
    fjs_pal_free(wd->values);
    fjs_pal_free(wd->states);
    wd->keys = 0;
    wd->values = 0;
    wd->states = 0;
}

/* Cleanup jobs for FinalizationRegistry cells whose targets died. The
 * registry bookkeeping is installed with the Weak builtins; until then no
 * cell can be pending. */
void fjs_finalization_run_pending(FjsVM *vm) {
    vm->pending_cleanup_count = 0;
}
