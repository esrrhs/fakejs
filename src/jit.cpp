/* Baseline JIT and the C code generation backends. */
#include "fakejs_internal.h"

/* Releases compiled code attached to a code block; nothing to do while the
 * JIT is not installed. */
void fjs_jit_code_free(FjsVM *vm, FjsCodeBlock *code) {
    (void)vm;
    code->jit_code = 0;
    code->jit_owner = 0;
}
