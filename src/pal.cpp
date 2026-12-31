package fakejs;

/* Platform abstraction. Host builds provide malloc through the prep step.
 * The fakeos port will replace these bodies with the guest libc / syscalls.
 */

void *malloc(unsigned long size);
void free(void *ptr);
int printf(char *fmt, ...);

void *fjs_pal_alloc(unsigned long size) {
    if (size == 0) {
        return 0;
    }
    return malloc(size);
}

void fjs_pal_free(void *ptr) {
    if (ptr != 0) {
        free(ptr);
    }
}

void fjs_pal_log(char *message) {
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
