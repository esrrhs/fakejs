/* Garbage collector.
 *
 * Non-moving mark-sweep over block-allocated cells.
 *  - Cells come from per-size-class 16 KiB blocks with an intrusive free
 *    list; cells above the largest class live in a block of their own.
 *  - Roots are explicit: interpreter frames (register windows), the handle
 *    stack for C locals, persistent pins and the VM root set. The native
 *    stack is never scanned, so the GCC build and the fakecc build share the
 *    same rooting rules.
 *  - Generational: new cells are young. A write barrier remembers old->young
 *    slots; a minor collection traces roots plus the remembered set and
 *    sweeps only blocks that still hold young cells. Cells surviving two
 *    minor collections are tenured in place.
 *  - Incremental: major collections use tri-color marking with a Dijkstra
 *    insertion barrier. Marking advances in bounded steps at safepoints and
 *    finishes with an atomic pause; sweeping is incremental.
 *  - Weak collections are ephemerons: a WeakMap value is reachable only
 *    through a live key. WeakRef targets and FinalizationRegistry cells are
 *    cleared after marking; cleanup callbacks run as jobs, never in GC.
 *
 * Colour invariant: outside a major cycle every allocated cell is WHITE.
 * Cells allocated while marking are BLACK (so they are never swept) and the
 * sweep resets survivors to WHITE; blocks created during a cycle are swept
 * at creation, so their cells are reset explicitly when the cycle ends.
 */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>
#include <stdio.h>

static const u16 SIZE_CLASSES[FJS_NUM_SIZE_CLASSES] = {
    16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256,
    320, 384, 512, 768, 1024, 1536
};
#define FJS_MAX_CLASS_SIZE 1536
#define FJS_TENURE_AGE 2

#define BLOCK_CELL(b, i) ((FjsCell *)((char *)(b) + FJS_BLOCK_HEADER + (size_t)(b)->cell_size * (i)))

/* Hooks implemented by the modules that own each cell's resources. */
void fjs_vm_mark_roots(FjsVM *vm);
void fjs_shape_release(FjsVM *vm, FjsShape *shape);
void fjs_object_free_resources(FjsVM *vm, FjsObject *obj);
void fjs_storage_free_cell(FjsVM *vm, FjsCell *cell);
void fjs_code_free(FjsVM *vm, FjsCodeBlock *code);
void fjs_executable_free(FjsVM *vm, FjsExecutable *exec);
void fjs_map_data_free(FjsVM *vm, FjsMapData *md);
void fjs_weak_data_free(FjsVM *vm, FjsWeakData *wd);
void fjs_env_free(FjsVM *vm, FjsEnv *env);
void fjs_buffer_release(FjsVM *vm, FjsBuffer *buf);

/* ---- blocks ---- */

static FjsBlock *block_new(u32 cls, u32 sweep_seq) {
    FjsBlock *b = (FjsBlock *)fjs_pal_alloc(FJS_BLOCK_SIZE);
    u32 cell_size = SIZE_CLASSES[cls];
    u32 count = (FJS_BLOCK_SIZE - FJS_BLOCK_HEADER) / cell_size;
    u32 i;
    if (b == 0) {
        return 0;
    }
    memset(b, 0, FJS_BLOCK_HEADER);
    b->cell_size = cell_size;
    b->cell_count = count;
    b->free_head = 0;
    b->raw_size = FJS_BLOCK_SIZE;
    b->sweep_seq = sweep_seq;
    for (i = 0; i < count; i++) {
        FjsCell *c = BLOCK_CELL(b, i);
        c->type = FJS_T_FREE;
        c->gc = 0;
        /* the free link occupies the first word: written last */
        *(u32 *)c = (i + 1 < count) ? i + 1 : FJS_NO_FREE;
    }
    return b;
}

static FjsBlock *large_block_new(u32 size, u32 sweep_seq) {
    FjsBlock *b = (FjsBlock *)fjs_pal_alloc(FJS_BLOCK_HEADER + size);
    if (b == 0) {
        return 0;
    }
    memset(b, 0, FJS_BLOCK_HEADER + size);
    b->cell_size = size;
    b->cell_count = 1;
    b->free_head = FJS_NO_FREE;
    b->raw_size = FJS_BLOCK_HEADER + size;
    b->is_large = 1;
    b->sweep_seq = sweep_seq;
    return b;
}

static void list_insert(FjsBlock **head, FjsBlock *b) {
    b->prev = 0;
    b->next = *head;
    if (*head) {
        (*head)->prev = b;
    }
    *head = b;
}

static void list_remove(FjsBlock **head, FjsBlock *b) {
    if (b->prev) {
        b->prev->next = b->next;
    } else {
        *head = b->next;
    }
    if (b->next) {
        b->next->prev = b->prev;
    }
    b->next = 0;
    b->prev = 0;
}

static int is_white(FjsCell *c) {
    return (c->gc & FJS_GC_COLOR) == FJS_GC_WHITE;
}

static int is_old(FjsCell *c) {
    return (c->gc & FJS_GC_OLD) != 0;
}

static void remember_cell(FjsVM *vm, FjsCell *holder);


/* ---- mark stack ---- */

static int grey_push(FjsVM *vm, FjsCell *c) {
    if (vm->grey_count >= vm->grey_capacity) {
        u32 ncap = vm->grey_capacity ? vm->grey_capacity * 2 : 2048;
        FjsCell **ng = (FjsCell **)fjs_pal_realloc(vm->grey_stack, (unsigned long)ncap * sizeof(FjsCell *));
        if (ng == 0) {
            fjs_pal_abort("fakejs: out of memory growing the GC mark stack");
            return 0;
        }
        vm->grey_stack = ng;
        vm->grey_capacity = ncap;
    }
    vm->grey_stack[vm->grey_count++] = c;
    return 1;
}

void fjs_gc_mark_cell(FjsVM *vm, void *cell) {
    FjsCell *c = (FjsCell *)cell;
    if (c == 0 || !(c->gc & FJS_GC_ALLOCATED)) {
        return;
    }
    if (vm->gc_state != GC_IDLE && vm->gc_kind == 1 && is_old(c)) {
        return;   /* minor cycle: tenured cells are not traced */
    }
    if ((c->gc & FJS_GC_COLOR) == FJS_GC_WHITE) {
        c->gc = (u8)((c->gc & ~FJS_GC_COLOR) | FJS_GC_GREY);
        grey_push(vm, c);
    }
}

void fjs_gc_mark_value(FjsVM *vm, JSValue v) {
    if (JS_IS_PTR(v)) {
        fjs_gc_mark_cell(vm, JS_PTR(v));
    }
}

static void mark_values(FjsVM *vm, JSValue *vals, u32 n) {
    u32 i;
    if (vals == 0) {
        return;
    }
    for (i = 0; i < n; i++) {
        if (JS_IS_PTR(vals[i])) {
            fjs_gc_mark_cell(vm, JS_PTR(vals[i]));
        }
    }
}

/* ---- tracing ---- */

/* Every edge is visited with the address of its slot so the same walk
 * serves both marking and the promotion barrier (a tenured cell must
 * remember the young cells it still references). */
/* Extra duties of a visit, selected by VM state:
 *  - gc_promoting: the holder is being tenured; young children make it
 *    remembered instead of marked.
 *  - gc_probe: the holder is a remembered cell whose usefulness is checked;
 *    a young child keeps it in the set. */
static void visit_value(FjsVM *vm, FjsCell *holder, JSValue *slot) {
    JSValue v = *slot;
    FjsCell *c;
    if (!JS_IS_PTR(v)) {
        return;
    }
    c = (FjsCell *)JS_PTR(v);
    if (vm->gc_promoting == holder) {
        if (!is_old(c)) {
            remember_cell(vm, holder);
        }
        return;
    }
    fjs_gc_mark_cell(vm, c);
    if (vm->gc_probe == holder && !is_old(c)) {
        vm->gc_probe_hit = 1;
    }
}

static void visit_values(FjsVM *vm, FjsCell *holder, JSValue *vals, u32 n) {
    u32 i;
    if (vals == 0) {
        return;
    }
    for (i = 0; i < n; i++) {
        visit_value(vm, holder, &vals[i]);
    }
}

/* Pointers kept in plain C fields (not JSValue slots). */
static void visit_cell(FjsVM *vm, FjsCell *holder, void **slot) {
    FjsCell *c = (FjsCell *)*slot;
    if (c == 0) {
        return;
    }
    if (vm->gc_promoting == holder) {
        if (!is_old(c)) {
            remember_cell(vm, holder);
        }
        return;
    }
    fjs_gc_mark_cell(vm, c);
    if (vm->gc_probe == holder && !is_old(c)) {
        vm->gc_probe_hit = 1;
    }
}

static void trace_object(FjsVM *vm, FjsObject *obj) {
    visit_cell(vm, &obj->cell, (void **)&obj->proto);
    visit_cell(vm, &obj->cell, (void **)&obj->elements);
    visit_cell(vm, &obj->cell, (void **)&obj->dict);
    visit_values(vm, &obj->cell, obj->slots, obj->slot_capacity);
    switch (obj->cell.type) {
    case FJS_T_FUNCTION: {
        FjsFunction *fn = (FjsFunction *)obj;
        visit_cell(vm, &obj->cell, (void **)&fn->code);
        visit_cell(vm, &obj->cell, (void **)&fn->env);
        visit_value(vm, &obj->cell, &fn->home_object);
        visit_value(vm, &obj->cell, &fn->bound_target);
        visit_value(vm, &obj->cell, &fn->bound_this);
        visit_values(vm, &obj->cell, fn->bound_args, fn->bound_argc);
        break;
    }
    case FJS_T_PROXY: {
        FjsProxy *p = (FjsProxy *)obj;
        visit_value(vm, &obj->cell, &p->target);
        visit_value(vm, &obj->cell, &p->handler);
        break;
    }
    case FJS_T_WRAPPER:
        visit_value(vm, &obj->cell, &((FjsPrimitiveWrapper *)obj)->value);
        break;
    case FJS_T_ERROR:
        visit_cell(vm, &obj->cell, (void **)&((FjsErrorObject *)obj)->stack_trace);
        break;
    case FJS_T_OBJECT:
        if (obj->flags & OBJ_SPECIAL_PROTO) {
            visit_cell(vm, &obj->cell, (void **)&((FjsArgumentsObject *)obj)->env);
        }
        break;
    case FJS_T_REGEXP: {
        FjsRegExp *re = (FjsRegExp *)obj;
        visit_value(vm, &obj->cell, &re->source);
        visit_value(vm, &obj->cell, &re->flags);
        break;
    }
    case FJS_T_MAP:
        visit_cell(vm, &obj->cell, (void **)&((FjsMap *)obj)->data);
        break;
    case FJS_T_WEAKMAP:
    case FJS_T_WEAKSET:
        visit_cell(vm, &obj->cell, (void **)&((FjsWeakMap *)obj)->data);
        break;
    case FJS_T_WEAKREF:
        /* the target is weak */
        break;
    case FJS_T_FINREG:
        visit_value(vm, &obj->cell, &((FjsFinalizationRegistry *)obj)->cleanup_callback);
        visit_cell(vm, &obj->cell, (void **)&((FjsFinalizationRegistry *)obj)->cells);
        break;
    case FJS_T_PROMISE: {
        FjsPromise *pr = (FjsPromise *)obj;
        FjsPromiseReaction *r = pr->reactions;
        visit_value(vm, &obj->cell, &pr->result);
        while (r) {
            visit_value(vm, &obj->cell, &r->handler);
            visit_value(vm, &obj->cell, &r->capability);
            r = r->next;
        }
        break;
    }
    case FJS_T_GENERATOR:
        visit_cell(vm, &obj->cell, (void **)&((FjsGenerator *)obj)->storage);
        break;
    case FJS_T_ARRAYBUFFER:
        visit_cell(vm, &obj->cell, (void **)&((FjsArrayBuffer *)obj)->buffer);
        break;
    case FJS_T_TYPEDARRAY:
    case FJS_T_DATAVIEW:
        visit_cell(vm, &obj->cell, (void **)&((FjsTypedArray *)obj)->buffer);
        break;
    case FJS_T_HOST: {
        FjsHostData *host = ((FjsHostObject *)obj)->host;
        if (host) {
            visit_value(vm, &obj->cell, &host->prototype);
        }
        break;
    }
    case FJS_T_MODULE_NAMESPACE:
        visit_cell(vm, &obj->cell, (void **)&((FjsModuleNamespace *)obj)->record);
        break;
    default:
        break;
    }
}

static void trace_children(FjsVM *vm, FjsCell *cell) {
    FjsCell *holder = cell;
    u32 i;
    switch (cell->type) {
    case FJS_T_FREE:
    case FJS_T_BIGINT:
    case FJS_T_BUFFER:
    case FJS_T_REGEXP_DATA:
    case FJS_T_KEY_TABLE:
        return;
    case FJS_T_STRING: {
        FjsString *s = (FjsString *)cell;
        if (s->cell.flags & STR_ROPE) {
            visit_cell(vm, holder, (void **)&s->u.rope.left);
            visit_cell(vm, holder, (void **)&s->u.rope.right);
        } else if (s->cell.flags & STR_SUBSTRING) {
            visit_cell(vm, holder, (void **)&s->u.sub.parent);
        }
        return;
    }
    case FJS_T_SYMBOL:
        visit_value(vm, holder, &((FjsSymbol *)cell)->description);
        return;
    case FJS_T_ENV: {
        FjsEnv *env = (FjsEnv *)cell;
        visit_cell(vm, holder, (void **)&env->parent);
        visit_cell(vm, holder, (void **)&env->with_obj);
        visit_values(vm, holder, env->slots, env->n_slots);
        return;
    }
    case FJS_T_ELEMENTS: {
        FjsElements *el = (FjsElements *)cell;
        if (el->kind == ELEM_PACKED_ANY || el->kind == ELEM_HOLEY_ANY) {
            visit_values(vm, holder, el->data, el->length);
        }
        return;
    }
    case FJS_T_ELEM_DICT: {
        FjsElemDict *ed = (FjsElemDict *)cell;
        for (i = 0; i < ed->capacity; i++) {
            if (ed->entries[i].state == 1) {
                visit_value(vm, holder, &ed->entries[i].value);
            }
        }
        return;
    }
    case FJS_T_DICT: {
        FjsDict *d = (FjsDict *)cell;
        visit_values(vm, holder, d->values, d->capacity);
        return;
    }
    case FJS_T_CODE: {
        FjsCodeBlock *code = (FjsCodeBlock *)cell;
        visit_values(vm, holder, code->consts, code->n_consts);
        for (i = 0; i < code->n_children; i++) {
            visit_cell(vm, holder, (void **)&code->children[i]);
        }
        visit_cell(vm, holder, (void **)&code->exec);
        return;
    }
    case FJS_T_EXECUTABLE: {
        FjsExecutable *ex = (FjsExecutable *)cell;
        for (i = 0; i < ex->n_blocks; i++) {
            visit_cell(vm, holder, (void **)&ex->blocks[i]);
        }
        visit_cell(vm, holder, (void **)&ex->module);
        return;
    }
    case FJS_T_ACCESSOR: {
        FjsAccessor *acc = (FjsAccessor *)cell;
        visit_value(vm, holder, &acc->getter);
        visit_value(vm, holder, &acc->setter);
        return;
    }
    case FJS_T_FRAME_STORAGE: {
        FjsFrameStorage *fs = (FjsFrameStorage *)cell;
        visit_values(vm, holder, fs->regs, fs->n_regs);
        visit_cell(vm, holder, (void **)&fs->env);
        visit_value(vm, holder, &fs->callee);
        visit_value(vm, holder, &fs->new_target);
        return;
    }
    case FJS_T_ITERATOR: {
        FjsIterator *it = (FjsIterator *)cell;
        visit_value(vm, holder, &it->iterator);
        visit_value(vm, holder, &it->next);
        return;
    }
    case FJS_T_DESC_LIST: {
        FjsDescList *dl = (FjsDescList *)cell;
        visit_values(vm, holder, dl->items, dl->count * 3);
        return;
    }
    case FJS_T_MAP_DATA: {
        FjsMapData *md = (FjsMapData *)cell;
        for (i = 0; i < md->capacity; i++) {
            if (md->entries[i].state == 1) {
                visit_value(vm, holder, &md->entries[i].key);
                visit_value(vm, holder, &md->entries[i].value);
            }
        }
        return;
    }
    case FJS_T_WEAK_DATA: {
        /* Object keys are weak and handled after marking. Symbol keys are
         * held strongly, and a registry's held-value records are strong
         * until the cleanup ran. */
        FjsWeakData *wd = (FjsWeakData *)cell;
        for (i = 0; i < wd->capacity; i++) {
            if (wd->states[i] != 1) {
                continue;
            }
            if (wd->is_registry) {
                visit_value(vm, holder, &wd->values[i]);
            } else if (JS_IS_PTR(wd->keys[i]) && !JS_IS_OBJECT(wd->keys[i])) {
                visit_value(vm, holder, &wd->keys[i]);
                visit_value(vm, holder, &wd->values[i]);
            }
        }
        return;
    }
    case FJS_T_JOB: {
        FjsJob *job = (FjsJob *)cell;
        visit_value(vm, holder, &job->a);
        visit_value(vm, holder, &job->b);
        visit_value(vm, holder, &job->c);
        visit_value(vm, holder, &job->d);
        return;
    }
    case FJS_T_MODULE: {
        FjsModuleRecord *m = (FjsModuleRecord *)cell;
        visit_cell(vm, holder, (void **)&m->exec);
        visit_cell(vm, holder, (void **)&m->code);
        visit_cell(vm, holder, (void **)&m->namespace_object);
        visit_cell(vm, holder, (void **)&m->env);
        visit_value(vm, holder, &m->evaluation_error);
        visit_cell(vm, holder, (void **)&m->top_level_capability);
        visit_cell(vm, holder, (void **)&m->async_generator_object);
        for (i = 0; i < m->n_dependencies; i++) {
            visit_cell(vm, holder, (void **)&m->dependencies[i]);
        }
        return;
    }
    case FJS_T_PROMISE_REACTION: {
        FjsPromiseReaction *r = (FjsPromiseReaction *)cell;
        visit_value(vm, holder, &r->handler);
        visit_value(vm, holder, &r->capability);
        visit_cell(vm, holder, (void **)&r->next);
        return;
    }
    case FJS_T_STACK_TRACE: {
        FjsStackTrace *t = (FjsStackTrace *)cell;
        visit_cell(vm, holder, (void **)&t->next);
        visit_value(vm, holder, &t->function_name);
        visit_value(vm, holder, &t->filename);
        return;
    }
    case FJS_T_FORIN_ITER: {
        FjsForInIter *fi = (FjsForInIter *)cell;
        visit_values(vm, holder, fi->keys, fi->count);
        return;
    }
    default:
        if (cell->type >= FJS_T_FIRST_OBJECT) {
            trace_object(vm, (FjsObject *)cell);
        }
        return;
    }
}

/* When a young cell is tenured, stores made into it earlier did not pass
 * the old->young barrier; record them now. */
static void promote_cell(FjsVM *vm, FjsCell *c) {
    c->gc = (u8)((c->gc & ~(FJS_GC_KEPT | FJS_GC_KEPT2)) | FJS_GC_OLD);
    vm->gc_promoting = c;
    trace_children(vm, c);
    vm->gc_promoting = 0;
}

static void drain_mark_stack(FjsVM *vm, u32 budget) {
    u32 traced = 0;
    while (vm->grey_count > 0 && traced < budget) {
        FjsCell *c = vm->grey_stack[--vm->grey_count];
        c->gc = (u8)((c->gc & ~FJS_GC_COLOR) | FJS_GC_BLACK);
        trace_children(vm, c);
        traced++;
    }
    vm->gc_marked_this_cycle += traced;
}

/* ---- remembered set ---- */

/* The generational barrier lists whole old cells that may reference young
 * ones (FJS_GC_REMEMBERED); a minor collection re-traces them. Entries for
 * cells that died since are dropped at the start of each collection, before
 * any block memory is released (see queue_dead_block). */
static void remember_cell(FjsVM *vm, FjsCell *holder) {
    if (holder->gc & FJS_GC_REMEMBERED) {
        return;
    }
    if (vm->remembered_count >= vm->remembered_capacity) {
        u32 ncap = vm->remembered_capacity ? vm->remembered_capacity * 2 : 4096;
        FjsCell **ng = (FjsCell **)fjs_pal_realloc(vm->remembered,
                                                   (unsigned long)ncap * sizeof(FjsCell *));
        if (ng == 0) {
            /* cannot track the edge: the next minor collection becomes a
             * full one, which does not need the remembered set */
            vm->remembered_overflow = 1;
            return;
        }
        vm->remembered = ng;
        vm->remembered_capacity = ncap;
    }
    holder->gc |= FJS_GC_REMEMBERED;
    vm->remembered[vm->remembered_count++] = holder;
}

void fjs_gc_write_slow(FjsVM *vm, FjsCell *holder, JSValue *slot, JSValue value) {
    FjsCell *vc = (FjsCell *)JS_PTR(value);
    (void)slot;
    if ((holder->gc & FJS_GC_OLD) != 0 && (vc->gc & FJS_GC_OLD) == 0) {
        remember_cell(vm, holder);
    }
    if (vm->gc_state == GC_MARKING && (holder->gc & FJS_GC_BLACK) != 0
        && (vc->gc & FJS_GC_COLOR) != FJS_GC_BLACK) {
        fjs_gc_mark_cell(vm, vc);
    }
}

void fjs_gc_write_slow_cell(FjsVM *vm, FjsCell *holder, void **slot, FjsCell *value) {
    (void)slot;
    if ((holder->gc & FJS_GC_OLD) != 0 && (value->gc & FJS_GC_OLD) == 0) {
        remember_cell(vm, holder);
    }
    if (vm->gc_state == GC_MARKING && (holder->gc & FJS_GC_BLACK) != 0
        && (value->gc & FJS_GC_COLOR) != FJS_GC_BLACK) {
        fjs_gc_mark_cell(vm, value);
    }
}

/* Drops stale entries. With `trace`, also re-traces every remembered cell
 * and forgets those that no longer reference young cells. */
static void scan_remembered(FjsVM *vm, int trace) {
    u32 i, n = 0;
    for (i = 0; i < vm->remembered_count; i++) {
        FjsCell *c = vm->remembered[i];
        if ((c->gc & (FJS_GC_ALLOCATED | FJS_GC_REMEMBERED)) != (FJS_GC_ALLOCATED | FJS_GC_REMEMBERED)) {
            continue;
        }
        if (trace) {
            vm->gc_probe = c;
            vm->gc_probe_hit = 0;
            trace_children(vm, c);
            vm->gc_probe = 0;
            if (!vm->gc_probe_hit) {
                c->gc &= (u8)~FJS_GC_REMEMBERED;
                continue;
            }
        }
        vm->remembered[n++] = c;
    }
    vm->remembered_count = n;
}

/* ---- weak objects ---- */

void fjs_gc_register_weak(FjsVM *vm, FjsObject *obj) {
    if (vm->weak_count >= vm->weak_capacity) {
        u32 ncap = vm->weak_capacity ? vm->weak_capacity * 2 : 16;
        FjsObject **ng = (FjsObject **)fjs_pal_realloc(vm->weak_objects, (unsigned long)ncap * sizeof(FjsObject *));
        if (ng == 0) {
            fjs_pal_abort("fakejs: out of memory");
        }
        vm->weak_objects = ng;
        vm->weak_capacity = ncap;
    }
    vm->weak_objects[vm->weak_count++] = obj;
}

static void unregister_weak(FjsVM *vm, FjsObject *obj) {
    u32 i;
    for (i = 0; i < vm->weak_count; i++) {
        if (vm->weak_objects[i] == obj) {
            vm->weak_objects[i] = vm->weak_objects[--vm->weak_count];
            return;
        }
    }
}

/* Whether `c` is unreachable in this cycle. A minor cycle only decides
 * about young cells; old ones keep their colour from the last major cycle. */
static int is_dead(FjsVM *vm, FjsCell *c, int minor) {
    (void)vm;
    if (minor && is_old(c)) {
        return 0;
    }
    return is_white(c);
}

static void pending_cleanup_push(FjsVM *vm, FjsObject *registry, FjsCellRecord *record) {
    if (vm->pending_cleanup_count >= vm->pending_cleanup_capacity) {
        u32 ncap = vm->pending_cleanup_capacity ? vm->pending_cleanup_capacity * 2 : 16;
        FjsObject **nr = (FjsObject **)fjs_pal_realloc(vm->pending_cleanup_registries, (unsigned long)ncap * sizeof(FjsObject *));
        FjsCellRecord **nc = (FjsCellRecord **)fjs_pal_realloc(vm->pending_cleanup_records, (unsigned long)ncap * sizeof(FjsCellRecord *));
        if (nr == 0 || nc == 0) {
            return;
        }
        vm->pending_cleanup_registries = nr;
        vm->pending_cleanup_records = nc;
        vm->pending_cleanup_capacity = ncap;
    }
    vm->pending_cleanup_registries[vm->pending_cleanup_count] = registry;
    vm->pending_cleanup_records[vm->pending_cleanup_count] = record;
    vm->pending_cleanup_count++;
}

/* Ephemeron fixpoint, then WeakRef clearing and FinalizationRegistry
 * bookkeeping. Runs after strong marking reached its fixpoint. */
static void process_weaks(FjsVM *vm, int minor) {
    int changed = 1;
    u32 w, i;
    while (changed) {
        changed = 0;
        for (w = 0; w < vm->weak_count; w++) {
            FjsObject *obj = vm->weak_objects[w];
            FjsWeakData *wd;
            if (obj->cell.type != FJS_T_WEAKMAP && obj->cell.type != FJS_T_WEAKSET) {
                continue;
            }
            wd = ((FjsWeakMap *)obj)->data;
            if (wd == 0) {
                continue;
            }
            for (i = 0; i < wd->capacity; i++) {
                JSValue v;
                if (wd->states[i] != 1) {
                    continue;
                }
                if (JS_IS_OBJECT(wd->keys[i]) && is_dead(vm, FJS_CELL(wd->keys[i]), minor)) {
                    wd->states[i] = 2;
                    wd->keys[i] = JS_UNDEF;
                    wd->values[i] = JS_UNDEF;
                    wd->count--;
                    continue;
                }
                v = wd->values[i];
                if (JS_IS_PTR(v) && !(minor && is_old(FJS_CELL(v))) && is_white(FJS_CELL(v))) {
                    fjs_gc_mark_value(vm, v);
                    changed = 1;
                }
            }
        }
        if (changed) {
            drain_mark_stack(vm, 0xffffffffu);
        }
    }
    for (w = 0; w < vm->weak_count; w++) {
        FjsObject *obj = vm->weak_objects[w];
        if (obj->cell.type == FJS_T_WEAKREF) {
            FjsWeakRef *wr = (FjsWeakRef *)obj;
            if (JS_IS_OBJECT(wr->target) && is_dead(vm, FJS_CELL(wr->target), minor)) {
                wr->target = JS_UNDEF;
            }
        } else if (obj->cell.type == FJS_T_FINREG) {
            FjsWeakData *wd = ((FjsFinalizationRegistry *)obj)->cells;
            if (wd == 0) {
                continue;
            }
            for (i = 0; i < wd->capacity; i++) {
                if (wd->states[i] != 1) {
                    continue;
                }
                if (is_dead(vm, FJS_CELL(wd->keys[i]), minor)) {
                    pending_cleanup_push(vm, obj, (FjsCellRecord *)JS_PTR(wd->values[i]));
                    wd->states[i] = 2;
                    wd->keys[i] = JS_UNDEF;
                    wd->values[i] = JS_UNDEF;
                    wd->count--;
                }
            }
        }
    }
}

/* ---- roots ---- */

static void mark_handle_roots(FjsVM *vm) {
    u32 i;
    for (i = 0; i < vm->handle_count; i++) {
        FjsHandleEntry *h = &vm->handles[i];
        if (h->kind == 0) {
            fjs_gc_mark_value(vm, *(JSValue *)h->slot);
        } else {
            fjs_gc_mark_cell(vm, *(FjsCell **)h->slot);
        }
    }
    for (i = 0; i < vm->pending_cleanup_count; i++) {
        fjs_gc_mark_cell(vm, vm->pending_cleanup_registries[i]);
        fjs_gc_mark_cell(vm, vm->pending_cleanup_records[i]);
    }
    mark_values(vm, vm->keep_alive, vm->keep_alive_count);
    {
        FjsPersistent *p = vm->persistents;
        while (p) {
            fjs_gc_mark_value(vm, p->value);
            p = p->next;
        }
    }
}

static void mark_all_roots(FjsVM *vm) {
    mark_handle_roots(vm);
    fjs_vm_mark_roots(vm);
}

/* ---- sweeping ---- */

static void push_free(FjsBlock *b, FjsCell *c, u32 index) {
    *(u32 *)c = b->free_head;
    b->free_head = index;
}

static void poison(FjsVM *vm, FjsCell *c, u32 size) {
    if (vm->stress_every_n) {
        memset((char *)c + 8, 0xdd, size - 8);
    }
}

static void free_one_cell(FjsVM *vm, FjsBlock *b, FjsCell *c, u32 index) {
    c->gc &= (u8)~FJS_GC_ALLOCATED;
    b->live_count--;
    vm->heap_bytes -= b->cell_size;
    vm->last_major_freed_bytes += b->cell_size;
    switch (c->type) {
    case FJS_T_OBJECT:
    case FJS_T_FUNCTION:
    case FJS_T_ARRAY:
    case FJS_T_PROXY:
    case FJS_T_WRAPPER:
    case FJS_T_ERROR:
    case FJS_T_DATE:
    case FJS_T_REGEXP:
    case FJS_T_MAP:
    case FJS_T_SET:
    case FJS_T_WEAKMAP:
    case FJS_T_WEAKSET:
    case FJS_T_WEAKREF:
    case FJS_T_FINREG:
    case FJS_T_PROMISE:
    case FJS_T_GENERATOR:
    case FJS_T_ARRAYBUFFER:
    case FJS_T_TYPEDARRAY:
    case FJS_T_DATAVIEW:
    case FJS_T_HOST:
    case FJS_T_MODULE_NAMESPACE:
        if (c->type == FJS_T_WEAKMAP || c->type == FJS_T_WEAKSET || c->type == FJS_T_WEAKREF
            || c->type == FJS_T_FINREG) {
            unregister_weak(vm, (FjsObject *)c);
        }
        fjs_object_free_resources(vm, (FjsObject *)c);
        break;
    case FJS_T_STRING: {
        /* flat strings own an external buffer when they were ropes */
        FjsString *str = (FjsString *)c;
        if ((str->cell.flags & STR_EXTERNAL) && str->u.lat) {
            fjs_pal_free(str->u.lat);
        }
        break;
    }
    case FJS_T_ENV:
        fjs_env_free(vm, (FjsEnv *)c);
        break;
    case FJS_T_ELEMENTS:
    case FJS_T_ELEM_DICT:
    case FJS_T_DICT:
        fjs_storage_free_cell(vm, c);
        break;
    case FJS_T_CODE:
        fjs_code_free(vm, (FjsCodeBlock *)c);
        break;
    case FJS_T_EXECUTABLE:
        fjs_executable_free(vm, (FjsExecutable *)c);
        break;
    case FJS_T_MAP_DATA:
        fjs_map_data_free(vm, (FjsMapData *)c);
        break;
    case FJS_T_WEAK_DATA:
        fjs_weak_data_free(vm, (FjsWeakData *)c);
        break;
    case FJS_T_BUFFER:
        fjs_buffer_release(vm, (FjsBuffer *)c);
        break;
    case FJS_T_REGEXP_DATA:
        /* compiled regexp programs are owned by their FjsRegExp */
        break;
    default:
        break;
    }
    c->type = FJS_T_FREE;
    poison(vm, c, b->cell_size);
    push_free(b, c, index);
}

/* Sweeps one block. minor: only young cells are decided, old cells are left
 * alone and young survivors are counted for tenure. Returns 1 if the block
 * became empty. */
static int sweep_block(FjsVM *vm, FjsBlock *b, int minor) {
    u32 i;
    u32 old_free = b->free_head;
    b->free_head = FJS_NO_FREE;
    /* Free cells were linked through their first word; rebuild the list
     * from scratch so that ordering is not disturbed by stale links. */
    for (i = 0; i < b->cell_count; i++) {
        FjsCell *c = BLOCK_CELL(b, i);
        if (!(c->gc & FJS_GC_ALLOCATED)) {
            push_free(b, c, i);
            continue;
        }
        if (minor) {
            if (is_old(c)) {
                continue;
            }
            if (is_white(c)) {
                free_one_cell(vm, b, c, i);
                b->young_count--;
                continue;
            }
            {
                u32 kept = ((c->gc & FJS_GC_KEPT) ? 1u : 0u) + ((c->gc & FJS_GC_KEPT2) ? 2u : 0u);
                kept++;
                if (kept >= FJS_TENURE_AGE) {
                    promote_cell(vm, c);
                    b->young_count--;
                } else {
                    c->gc = (u8)((c->gc & ~(FJS_GC_KEPT | FJS_GC_KEPT2))
                                 | (kept & 1 ? FJS_GC_KEPT : 0) | (kept & 2 ? FJS_GC_KEPT2 : 0));
                }
            }
            c->gc = (u8)((c->gc & ~FJS_GC_COLOR) | FJS_GC_WHITE);
        } else {
            if (is_white(c)) {
                if (!is_old(c)) {
                    b->young_count--;
                }
                free_one_cell(vm, b, c, i);
                continue;
            }
            c->gc = (u8)((c->gc & ~FJS_GC_COLOR) | FJS_GC_WHITE);
        }
    }
    (void)old_free;
    b->sweep_seq = vm->gc_seq;
    return b->live_count == 0;
}

/* Maintains the list invariant: the nursery list holds blocks that are
 * allocatable or still contain young cells; the old list holds full,
 * fully tenured blocks. `from_nursery` tells which list the block is in. */
static void reclassify_block(FjsVM *vm, FjsBlock *b, u32 cls, int from_nursery) {
    int want_nursery = (b->free_head != FJS_NO_FREE) || b->young_count > 0;
    if (want_nursery && !from_nursery) {
        list_remove(&vm->blocks[cls], b);
        list_insert(&vm->nursery_blocks[cls], b);
    } else if (!want_nursery && from_nursery) {
        list_remove(&vm->nursery_blocks[cls], b);
        list_insert(&vm->blocks[cls], b);
    }
}

/* Empty blocks are not freed at once: remembered-set entries may still
 * point into them. They wait on a list until the entries are rescanned. */
static void queue_dead_block(FjsVM *vm, FjsBlock *b) {
    if (vm->dead_blocks) {
        vm->dead_blocks->prev = b;
    }
    b->next = vm->dead_blocks;
    b->prev = 0;
    vm->dead_blocks = b;
}

static void free_dead_blocks(FjsVM *vm) {
    FjsBlock *b = vm->dead_blocks;
    while (b) {
        FjsBlock *next = b->next;
        fjs_pal_free(b);
        b = next;
    }
    vm->dead_blocks = 0;
}

/* ---- collection cycles ---- */

/* Cells allocated while marking are BLACK. Blocks created during the cycle
 * are never swept in it, so reset their cells explicitly. */
static void reset_created_block(FjsBlock *b) {
    u32 i;
    if (!b->created_in_cycle) {
        return;
    }
    for (i = 0; i < b->cell_count; i++) {
        FjsCell *c = BLOCK_CELL(b, i);
        if ((c->gc & FJS_GC_ALLOCATED) && (c->gc & FJS_GC_COLOR) != FJS_GC_WHITE) {
            c->gc = (u8)((c->gc & ~FJS_GC_COLOR) | FJS_GC_WHITE);
        }
    }
    b->created_in_cycle = 0;
}

static void finish_cycle(FjsVM *vm) {
    FjsBlock *b;
    u32 cls;
    /* The cycle is over: release empty blocks, reset colours of blocks
     * created during the cycle, and recompute the thresholds. */
    for (cls = 0; cls < FJS_NUM_SIZE_CLASSES; cls++) {
        b = vm->nursery_blocks[cls];
        while (b) {
            FjsBlock *next = b->next;
            if (b->live_count == 0) {
                list_remove(&vm->nursery_blocks[cls], b);
                queue_dead_block(vm, b);
            } else {
                reset_created_block(b);
            }
            b = next;
        }
        b = vm->blocks[cls];
        while (b) {
            FjsBlock *next = b->next;
            if (b->live_count == 0) {
                list_remove(&vm->blocks[cls], b);
                queue_dead_block(vm, b);
            } else {
                reset_created_block(b);
            }
            b = next;
        }
    }
    b = vm->large_blocks;
    while (b) {
        FjsBlock *next = b->next;
        if (b->live_count == 0) {
            list_remove(&vm->large_blocks, b);
            queue_dead_block(vm, b);
        } else {
            reset_created_block(b);
        }
        b = next;
    }
    scan_remembered(vm, 0);
    free_dead_blocks(vm);
    vm->nursery_bytes = 0;
    {
        u32 i;
        for (i = 0; i < FJS_NUM_SIZE_CLASSES; i++) {
            FjsBlock *nb;
            for (nb = vm->nursery_blocks[i]; nb; nb = nb->next) {
                vm->nursery_bytes += nb->young_count * nb->cell_size;
            }
        }
    }
    vm->gc_state = GC_IDLE;
    vm->last_major_freed_bytes = 0;
    {
        u64 live = vm->heap_bytes;
        u64 soft = live * 2;
        if (soft < 4u * 1024 * 1024) soft = 4u * 1024 * 1024;
        if (soft > vm->heap_limit_bytes / 2) soft = vm->heap_limit_bytes / 2;
        vm->limit_bytes_soft = soft;
        vm->gc_nursery_limit = (u32)(soft / 4);
        if (vm->gc_nursery_limit < 1024 * 1024) vm->gc_nursery_limit = 1024 * 1024;
        if (vm->gc_nursery_limit > 64u * 1024 * 1024) vm->gc_nursery_limit = 64u * 1024 * 1024;
    }
}

static void begin_sweeping(FjsVM *vm) {
    vm->gc_state = GC_SWEEPING;
    vm->sweep_class = 0;
    vm->sweep_cursor = 0;
    vm->sweep_cursor_list = (FjsBlock *)1;
}

/* Sweeps up to max_blocks blocks. Returns 1 when the sweep is complete.
 * Cursor: 0..20 nursery lists, 21..41 old lists (index - 21), 42 large. */
static int sweep_step(FjsVM *vm, u32 max_blocks) {
    u32 done = 0;
    while (done < max_blocks) {
        FjsBlock **head;
        FjsBlock *b;
        u32 cls;
        int from_nursery;
        if (vm->sweep_class < FJS_NUM_SIZE_CLASSES) {
            cls = vm->sweep_class;
            head = &vm->nursery_blocks[cls];
            from_nursery = 1;
        } else if (vm->sweep_class < FJS_NUM_SIZE_CLASSES * 2) {
            cls = vm->sweep_class - FJS_NUM_SIZE_CLASSES;
            head = &vm->blocks[cls];
            from_nursery = 0;
        } else if (vm->sweep_class == FJS_NUM_SIZE_CLASSES * 2) {
            cls = 0;
            head = &vm->large_blocks;
            from_nursery = 1;
        } else {
            finish_cycle(vm);
            return 1;
        }
        /* sweep_cursor_list is the sentinel "the head of this list has been
         * taken": a block that stays at the head must not be fetched again */
        if (vm->sweep_cursor == 0 && vm->sweep_cursor_list == 0) {
            vm->sweep_class++;
            continue;
        }
        b = vm->sweep_cursor ? vm->sweep_cursor : *head;
        vm->sweep_cursor_list = 0;
        if (b == 0) {
            vm->sweep_class++;
            vm->sweep_cursor = 0;
            continue;
        }
        vm->sweep_cursor = b->next;
        if (b->sweep_seq == vm->gc_seq) {
            continue;   /* created or swept earlier in this cycle */
        }
        sweep_block(vm, b, 0);
        if (!b->is_large) {
            reclassify_block(vm, b, cls, from_nursery);
        }
        done++;
    }
    return 0;
}

/* Finishes the incremental sweep synchronously. */
static void sweep_all(FjsVM *vm) {
    while (vm->gc_state == GC_SWEEPING && !sweep_step(vm, 0xffffffffu)) {
    }
}

/* Roots are not write-barriered, so they are scanned again once the heap
 * graph is marked: a value may have moved from a white object into a root
 * slot after the first pass. */
static void mark_to_fixpoint(FjsVM *vm) {
    for (;;) {
        mark_all_roots(vm);
        if (vm->grey_count == 0) {
            return;
        }
        drain_mark_stack(vm, 0xffffffffu);
    }
}

static void mark_phase(FjsVM *vm) {
    mark_all_roots(vm);
    drain_mark_stack(vm, 0xffffffffu);
    mark_to_fixpoint(vm);
    process_weaks(vm, vm->gc_kind == 1);
    if (vm->grey_count) {
        drain_mark_stack(vm, 0xffffffffu);
    }
}

static void minor_cycle(FjsVM *vm) {
    u32 cls;
    FjsBlock *b;
    long t0 = fjs_pal_monotonic_ns();
    vm->gc_seq++;
    vm->gc_kind = 1;
    vm->gc_state = GC_MARKING;
    vm->grey_count = 0;
    vm->gc_marked_this_cycle = 0;
    mark_all_roots(vm);
    scan_remembered(vm, 1);
    drain_mark_stack(vm, 0xffffffffu);
    process_weaks(vm, 1);
    if (vm->grey_count) {
        drain_mark_stack(vm, 0xffffffffu);
    }
    for (cls = 0; cls < FJS_NUM_SIZE_CLASSES; cls++) {
        b = vm->nursery_blocks[cls];
        while (b) {
            FjsBlock *next = b->next;
            if (b->young_count > 0) {
                sweep_block(vm, b, 1);
                reclassify_block(vm, b, cls, 1);
            }
            b = next;
        }
    }
    for (cls = 0; cls < FJS_NUM_SIZE_CLASSES; cls++) {
        b = vm->nursery_blocks[cls];
        while (b) {
            FjsBlock *next = b->next;
            if (b->live_count == 0) {
                list_remove(&vm->nursery_blocks[cls], b);
                queue_dead_block(vm, b);
            }
            b = next;
        }
    }
    free_dead_blocks(vm);
    vm->nursery_bytes = 0;
    vm->gc_state = GC_IDLE;
    vm->minor_collections++;
    vm->last_minor_ns = (u64)(fjs_pal_monotonic_ns() - t0);
    if (vm->trace_gc) {
        printf("[gc] minor #%llu: %llu cells marked, heap %llu bytes, %llu ns\n",
               (unsigned long long)vm->minor_collections, (unsigned long long)vm->gc_marked_this_cycle,
               (unsigned long long)vm->heap_bytes, (unsigned long long)vm->last_minor_ns);
    }
}

static void major_cycle(FjsVM *vm) {
    long t0 = fjs_pal_monotonic_ns();
    u64 before = vm->heap_bytes;
    vm->gc_seq++;
    vm->gc_kind = 0;
    vm->gc_state = GC_MARKING;
    vm->grey_count = 0;
    vm->gc_marked_this_cycle = 0;
    vm->gc_bytes_at_mark_start = vm->heap_bytes;
    vm->last_major_freed_bytes = 0;
    mark_phase(vm);
    begin_sweeping(vm);
    sweep_all(vm);
    vm->major_collections++;
    vm->last_major_marked = vm->gc_marked_this_cycle;
    vm->last_major_ns = (u64)(fjs_pal_monotonic_ns() - t0);
    if (vm->trace_gc) {
        printf("[gc] major #%llu: %llu cells marked, %llu -> %llu bytes, %llu ns\n",
               (unsigned long long)vm->major_collections, (unsigned long long)vm->gc_marked_this_cycle,
               (unsigned long long)before, (unsigned long long)vm->heap_bytes,
               (unsigned long long)vm->last_major_ns);
    }
}

/* Completes an in-progress major cycle synchronously. */
static void finish_in_progress(FjsVM *vm) {
    if (vm->gc_state == GC_MARKING) {
        drain_mark_stack(vm, 0xffffffffu);
        mark_to_fixpoint(vm);
        process_weaks(vm, 0);
        if (vm->grey_count) {
            drain_mark_stack(vm, 0xffffffffu);
        }
        begin_sweeping(vm);
    }
    sweep_all(vm);
    vm->major_collections++;
    vm->last_major_marked = vm->gc_marked_this_cycle;
}

void fjs_gc_collect(FjsVM *vm, int full) {
    if (vm->in_gc) {
        return;
    }
    vm->in_gc = 1;
    if (vm->gc_state != GC_IDLE) {
        finish_in_progress(vm);
    } else if (full || vm->remembered_overflow) {
        vm->remembered_overflow = 0;
        major_cycle(vm);
    } else {
        minor_cycle(vm);
    }
    vm->in_gc = 0;
    /* FinalizationRegistry cleanups are jobs; the job queue runs them. */
}

/* Called before every allocation. Advances an in-progress major cycle in
 * proportion to allocation, and starts collections when thresholds are
 * reached. */
static void gc_maybe(FjsVM *vm) {
    if (vm->in_gc) {
        return;
    }
    if (vm->stress_every_n) {
        if (++vm->alloc_counter >= vm->stress_every_n) {
            vm->alloc_counter = 0;
            fjs_gc_collect(vm, 1);
            return;
        }
    }
    if (vm->gc_state == GC_MARKING) {
        drain_mark_stack(vm, 1024);
        mark_to_fixpoint(vm);
        if (vm->grey_count == 0) {
            process_weaks(vm, 0);
            if (vm->grey_count) {
                drain_mark_stack(vm, 0xffffffffu);
            }
            begin_sweeping(vm);
        } else if (vm->heap_bytes > vm->gc_bytes_at_mark_start * 2 + (8u << 20)) {
            /* allocation outpaces marking: finish now */
            vm->in_gc = 1;
            finish_in_progress(vm);
            vm->in_gc = 0;
        }
        return;
    }
    if (vm->gc_state == GC_SWEEPING) {
        sweep_step(vm, 4);
        return;
    }
    if (vm->heap_bytes >= vm->limit_bytes_soft) {
        if (vm->gc_incremental) {
            vm->gc_seq++;
            vm->gc_kind = 0;
            vm->gc_state = GC_MARKING;
            vm->grey_count = 0;
            vm->gc_marked_this_cycle = 0;
            vm->gc_bytes_at_mark_start = vm->heap_bytes;
            vm->last_major_freed_bytes = 0;
            mark_all_roots(vm);
        } else {
            fjs_gc_collect(vm, 1);
        }
    } else if (vm->nursery_bytes >= vm->gc_nursery_limit) {
        fjs_gc_collect(vm, 0);
    }
}

static u32 class_for(u32 size) {
    u32 i;
    for (i = 0; i < FJS_NUM_SIZE_CLASSES; i++) {
        if (SIZE_CLASSES[i] >= size) {
            return i;
        }
    }
    return FJS_NUM_SIZE_CLASSES;
}

/* Allocation colour: BLACK while marking so the new cell is never swept,
 * WHITE otherwise (see the colour invariant at the top). */
static u8 new_cell_color(FjsVM *vm) {
    return vm->gc_state == GC_MARKING ? FJS_GC_BLACK : FJS_GC_WHITE;
}

FjsCell *fjs_gc_alloc(FjsVM *vm, int type, u32 size) {
    FjsBlock *b;
    FjsCell *c;
    u32 cls;
    if (vm->in_gc) {
        fjs_pal_abort("fakejs: allocation during GC");
        return 0;
    }
    if (size < 16) {
        size = 16;
    }
    gc_maybe(vm);
    if (vm->heap_bytes + size > vm->heap_limit_bytes && vm->gc_state == GC_IDLE) {
        /* hard limit: a full collection was already tried by gc_maybe */
        fjs_gc_collect(vm, 1);
        if (vm->heap_bytes + size > vm->heap_limit_bytes) {
            return 0;
        }
    }
    if (size > FJS_MAX_CLASS_SIZE) {
        b = large_block_new(size, vm->gc_seq);
        if (b == 0) {
            return 0;
        }
        list_insert(&vm->large_blocks, b);
        if (vm->gc_state != GC_IDLE) {
            b->created_in_cycle = 1;
        }
        c = BLOCK_CELL(b, 0);
        c->type = (unsigned char)type;
        c->gc = (u8)(FJS_GC_ALLOCATED | FJS_GC_OLD | new_cell_color(vm));
        b->live_count = 1;
        vm->heap_bytes += size;
        vm->bytes_allocated_total += size;
        vm->alloc_count_since_gc++;
        return c;
    }
    cls = class_for(size);
    b = vm->nursery_blocks[cls];
    if (b == 0 || b->free_head == FJS_NO_FREE
        || (vm->gc_state == GC_SWEEPING && b->sweep_seq != vm->gc_seq)) {
        FjsBlock *p = vm->nursery_blocks[cls];
        FjsBlock *found = 0;
        while (p) {
            if (p->free_head != FJS_NO_FREE && (vm->gc_state != GC_SWEEPING || p->sweep_seq == vm->gc_seq)) {
                found = p;
                break;
            }
            p = p->next;
        }
        if (found == 0) {
            found = block_new(cls, vm->gc_seq);
            if (found == 0) {
                return 0;
            }
            list_insert(&vm->nursery_blocks[cls], found);
            if (vm->gc_state != GC_IDLE) {
                found->created_in_cycle = 1;
            }
        } else if (found != vm->nursery_blocks[cls]) {
            list_remove(&vm->nursery_blocks[cls], found);
            list_insert(&vm->nursery_blocks[cls], found);
        }
        b = found;
    }
    {
        u32 idx = b->free_head;
        c = BLOCK_CELL(b, idx);
        b->free_head = *(u32 *)c;
    }
    memset(c, 0, b->cell_size);
    c->type = (unsigned char)type;
    c->gc = (u8)(FJS_GC_ALLOCATED | new_cell_color(vm));
    b->live_count++;
    b->young_count++;
    vm->heap_bytes += b->cell_size;
    vm->nursery_bytes += b->cell_size;
    vm->bytes_allocated_total += b->cell_size;
    vm->alloc_count_since_gc++;
    return c;
}

/* ---- safepoints ---- */

void fjs_gc_safepoint(FjsVM *vm) {
    if (vm->loop_budget > 0) {
        vm->loop_budget--;
        return;
    }
    vm->loop_budget = 2000;
    if (!vm->interrupted && vm->should_interrupt) {
        vm->interrupt_poll_counter++;
        if ((vm->interrupt_poll_counter & 0x3f) == 0 && vm->should_interrupt(vm->interrupt_data)) {
            vm->interrupted = 1;
        }
    }
    if (vm->gc_state != GC_IDLE) {
        gc_maybe(vm);
    }
}

/* ---- handles, pins, keep-alive ---- */

int fjs_gc_handles_mark(FjsVM *vm) {
    return (int)vm->handle_count;
}

void fjs_gc_handles_release(FjsVM *vm, int mark) {
    vm->handle_count = (u32)mark;
}

void fjs_gc_push_handle(FjsVM *vm, void *slot, int is_cell_ptr) {
    if (vm->handle_count >= vm->handle_capacity) {
        u32 ncap = vm->handle_capacity ? vm->handle_capacity * 2 : 256;
        FjsHandleEntry *ng = (FjsHandleEntry *)fjs_pal_realloc(vm->handles, (unsigned long)ncap * sizeof(FjsHandleEntry));
        if (ng == 0) {
            fjs_pal_abort("fakejs: out of memory growing the handle stack");
        }
        vm->handles = ng;
        vm->handle_capacity = ncap;
    }
    vm->handles[vm->handle_count].slot = slot;
    vm->handles[vm->handle_count].kind = (u8)is_cell_ptr;
    vm->handle_count++;
}

void fjs_gc_keep_alive(FjsVM *vm, JSValue v) {
    if (vm->keep_alive_count >= vm->keep_alive_capacity) {
        u32 ncap = vm->keep_alive_capacity ? vm->keep_alive_capacity * 2 : 64;
        JSValue *ng = (JSValue *)fjs_pal_realloc(vm->keep_alive, (unsigned long)ncap * sizeof(JSValue));
        if (ng == 0) {
            return;
        }
        vm->keep_alive = ng;
        vm->keep_alive_capacity = ncap;
    }
    vm->keep_alive[vm->keep_alive_count++] = v;
}

void fjs_gc_clear_keep_alive(FjsVM *vm) {
    vm->keep_alive_count = 0;
}

void fjs_gc_free_buffer(FjsVM *vm, FjsBuffer *buf) {
    fjs_buffer_release(vm, buf);
}

/* ---- heap iteration ---- */

static void iterate_list(FjsVM *vm, FjsBlock *b, void (*fn)(FjsVM *, FjsCell *, void *), void *data) {
    while (b) {
        u32 i;
        for (i = 0; i < b->cell_count; i++) {
            FjsCell *c = BLOCK_CELL(b, i);
            if (c->gc & FJS_GC_ALLOCATED) {
                fn(vm, c, data);
            }
        }
        b = b->next;
    }
}

void fjs_gc_heap_iterate(FjsVM *vm, void (*fn)(FjsVM *vm, FjsCell *cell, void *data), void *data) {
    u32 cls;
    for (cls = 0; cls < FJS_NUM_SIZE_CLASSES; cls++) {
        iterate_list(vm, vm->nursery_blocks[cls], fn, data);
        iterate_list(vm, vm->blocks[cls], fn, data);
    }
    iterate_list(vm, vm->large_blocks, fn, data);
}

/* ---- shutdown ---- */

void fjs_gc_shutdown(FjsVM *vm) {
    u32 cls;
    free_dead_blocks(vm);
    fjs_pal_free(vm->remembered);
    vm->remembered = 0;
    vm->remembered_count = 0;
    vm->remembered_capacity = 0;
    for (cls = 0; cls < FJS_NUM_SIZE_CLASSES; cls++) {
        FjsBlock *b = vm->nursery_blocks[cls];
        while (b) {
            FjsBlock *next = b->next;
            u32 i;
            for (i = 0; i < b->cell_count; i++) {
                FjsCell *c = BLOCK_CELL(b, i);
                if (c->gc & FJS_GC_ALLOCATED) {
                    free_one_cell(vm, b, c, i);
                }
            }
            fjs_pal_free(b);
            b = next;
        }
        b = vm->blocks[cls];
        while (b) {
            FjsBlock *next = b->next;
            u32 i;
            for (i = 0; i < b->cell_count; i++) {
                FjsCell *c = BLOCK_CELL(b, i);
                if (c->gc & FJS_GC_ALLOCATED) {
                    free_one_cell(vm, b, c, i);
                }
            }
            fjs_pal_free(b);
            b = next;
        }
    }
    {
        FjsBlock *b = vm->large_blocks;
        while (b) {
            FjsBlock *next = b->next;
            FjsCell *c = BLOCK_CELL(b, 0);
            if (c->gc & FJS_GC_ALLOCATED) {
                free_one_cell(vm, b, c, 0);
            }
            fjs_pal_free(b);
            b = next;
        }
    }
    fjs_pal_free(vm->grey_stack);
    fjs_pal_free(vm->remembered);
    fjs_pal_free(vm->handles);
    fjs_pal_free(vm->weak_objects);
    fjs_pal_free(vm->pending_cleanup_registries);
    fjs_pal_free(vm->pending_cleanup_records);
    fjs_pal_free(vm->keep_alive);
    memset(vm->nursery_blocks, 0, sizeof vm->nursery_blocks);
    memset(vm->blocks, 0, sizeof vm->blocks);
    vm->large_blocks = 0;
    vm->grey_stack = 0;
    vm->remembered = 0;
    vm->handles = 0;
    vm->weak_objects = 0;
    vm->pending_cleanup_registries = 0;
    vm->pending_cleanup_records = 0;
    vm->keep_alive = 0;
}
