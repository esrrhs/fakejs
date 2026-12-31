#ifndef FAKEJS_INTERNAL_H
#define FAKEJS_INTERNAL_H

#include "fakejs/fakejs.h"

struct FjsEngine {
    int backend;
    unsigned long heap_limit_bytes;
    int interrupted;
};

void *fjs_pal_alloc(unsigned long size);
void fjs_pal_free(void *ptr);
void fjs_pal_log(const char *message);
long fjs_pal_monotonic_ns(void);
void *fjs_pal_alloc_exec(unsigned long size);
int fjs_pal_protect_exec(void *ptr, unsigned long size);

int fjs_streq(const char *a, const char *b);

#endif
