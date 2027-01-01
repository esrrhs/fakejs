/* Interpreter: bytecode execution.
 *
 * The opcode table and source positions live here permanently; the
 * evaluation loop is added with the code generator. Until then every
 * ECMAScript function call reports that no code generator is available. */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

static const u8 operand_counts[FJS_OP_COUNT] = {
#define FJS_OP_COUNTS(name, n) n,
    FJS_OP_LIST(FJS_OP_COUNTS)
#undef FJS_OP_COUNTS
};

u8 fjs_op_operands(u32 op) {
    return op < FJS_OP_COUNT ? operand_counts[op] : 0;
}

/* Line and column (1-based) of a bytecode position, from the code block's
 * sorted line table. */
void fjs_code_position(FjsCodeBlock *code, u32 pc, u32 *line, u32 *column) {
    u32 lo = 0, hi = code->n_lines;
    u32 i;
    while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (code->line_pcs[mid] <= pc) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo == 0) {
        *line = code->first_line;
        *column = code->first_column;
        return;
    }
    i = lo - 1;
    *line = code->line_numbers[i];
    *column = pc - code->line_pcs[i] + 1;
}

JSValue fjs_interp_enter(FjsVM *vm, FjsCallFrame *frame) {
    (void)frame;
    fjs_throw_error(vm, "InternalError", "no code generator available");
    return JS_EXC;
}

JSValue fjs_compile_function_constructor(FjsVM *vm, int argc, JSValue *argv, JSValue new_target) {
    (void)argc;
    (void)argv;
    (void)new_target;
    fjs_throw_error(vm, "InternalError", "no code generator available");
    return JS_EXC;
}

/* ---- code memory (owned by the code blocks, released when swept) ---- */

void fjs_code_free(FjsVM *vm, FjsCodeBlock *code) {
    if (code->jit_owner) {
        fjs_jit_code_free(vm, code);
    }
    fjs_pal_free(code->bytes);
    fjs_pal_free(code->consts);
    fjs_pal_free(code->children);
    fjs_pal_free(code->handlers);
    fjs_pal_free(code->resume_points);
    fjs_pal_free(code->ics);
    fjs_pal_free(code->line_pcs);
    fjs_pal_free(code->line_numbers);
    fjs_pal_free(code->var_names);
    code->bytes = 0;
    code->consts = 0;
    code->children = 0;
    code->handlers = 0;
    code->resume_points = 0;
    code->ics = 0;
    code->line_pcs = 0;
    code->line_numbers = 0;
    code->var_names = 0;
    fjs_scope_desc_release(code->scope);
    code->scope = 0;
}

void fjs_executable_free(FjsVM *vm, FjsExecutable *exec) {
    (void)vm;
    fjs_pal_free(exec->filename);
    fjs_pal_free(exec->source);
    fjs_pal_free(exec->blocks);
    exec->filename = 0;
    exec->source = 0;
    exec->blocks = 0;
}

/* Placeholder until the front end exists. */
int fjs_compile_and_run(FjsVM *vm, const u8 *source, u32 length, const char *filename, int kind, JSValue *out_result) {
    (void)vm;
    (void)source;
    (void)length;
    (void)filename;
    (void)kind;
    (void)out_result;
    return FJS_NOT_IMPLEMENTED;
}
