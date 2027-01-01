#ifndef FAKEINC_STDARG_H
#define FAKEINC_STDARG_H
#include <stddef.h>
/* va_list / va_start / va_arg / va_end are compiler built-ins in fakecc;
 * the real headers provide them for g++. Only the helpers the runtime
 * exposes are declared here. */
extern int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
extern void __fakecc_va_copy(void *dst, void *src);
#endif
