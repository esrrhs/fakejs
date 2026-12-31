/* Platform abstraction. The default host build uses the C library.
 * A future fakeos port can replace these bodies with guest calls.
 */
#include "fakejs_internal.h"

#include <stdio.h>
#include <stdlib.h>

void *fjs_pal_alloc(unsigned long size) {
    if (size == 0) {
        return 0;
    }
    return malloc(size);
}

void fjs_pal_free(void *ptr) {
    free(ptr);
}

void fjs_pal_log(const char *message) {
    if (message != 0) {
        printf("%s\n", message);
    }
}

/* Monotonic clock placeholder. Returns 0 until a real clock is wired. */
long fjs_pal_monotonic_ns(void) {
    return 0;
}

/* Executable memory is not allocated by this skeleton.
 * fakeos rejects simultaneous write and execute mappings, so a future
 * implementation must map writable, write code, then change protection.
 */
void *fjs_pal_alloc_exec(unsigned long size) {
    (void)size;
    return 0;
}

int fjs_pal_protect_exec(void *ptr, unsigned long size) {
    (void)ptr;
    (void)size;
    return 1;
}
