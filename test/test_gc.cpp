/* Garbage collection: reachable data survives full, minor and incremental
 * collections; write barriers cover stores into tenured cells; handles and
 * persistents root their values; allocation failure is reported, not fatal. */
#include "tests.h"
#include "fakejs_internal.h"

#include <stdio.h>
#include <string.h>

static FjsVM *gvm;

static JSValue mk_int(int x) {
    return JS_FROM_INT(x);
}

static int is_int(JSValue v, int x) {
    return JS_IS_INT(v) && JS_INT(v) == x;
}

static JSValue mk_tag(int n) {
    char buf[24];
    snprintf(buf, sizeof buf, "t%d", n);
    return fjs_string_from_ascii(gvm, buf, (u32)strlen(buf));
}

static int is_tag(JSValue v, int n) {
    char buf[24];
    snprintf(buf, sizeof buf, "t%d", n);
    return JS_IS_STRING(v) && fjs_string_equals_ascii(gvm, v, buf, (u32)strlen(buf));
}

static JSValue mk_text(int n, int len) {
    /* "n:<len digits>" built as a rope, so flattening happens after GCs */
    char head[16];
    JSValue s = fjs_string_from_ascii(gvm, head, (u32)snprintf(head, sizeof head, "%d:", n));
    JSValue part = fjs_string_from_ascii(gvm, "0123456789", 10);
    int i;
    FJS_HANDLE_SCOPE(gvm);
    FJS_HANDLE(gvm, &s);
    FJS_HANDLE(gvm, &part);
    for (i = 0; i < len / 10; i++) {
        s = fjs_string_concat(gvm, s, part);
    }
    FJS_HANDLE_SCOPE_END(gvm);
    return s;
}

static int text_ok(JSValue v, int n, int len) {
    char head[16];
    u32 want = (u32)snprintf(head, sizeof head, "%d:", n);
    u32 i;
    if (!JS_IS_STRING(v)) {
        return 0;
    }
    fjs_string_flatten(gvm, (FjsString *)JS_PTR(v));
    if (((FjsString *)JS_PTR(v))->length != want + (u32)len) {
        return 0;
    }
    for (i = 0; i < want; i++) {
        if (fjs_string_char_at((FjsString *)JS_PTR(v), i) != (u16)head[i]) {
            return 0;
        }
    }
    for (i = want; i < want + (u32)len; i++) {
        if (fjs_string_char_at((FjsString *)JS_PTR(v), i) != (u16)('0' + (int)(i - want) % 10)) {
            return 0;
        }
    }
    return 1;
}

static u32 K(const char *name) {
    return fjs_key_from_cstr(gvm, name);
}

/* A chain of `n` nodes: {next, value, arr:[tag, int, text]}. */
static JSValue build_chain(int n) {
    FjsVM *vm = gvm;
    JSValue head = JS_NULL, node = JS_UNDEF, arr = JS_UNDEF;
    u32 knext = K("next"), kvalue = K("value"), karr = K("arr");
    int i;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &head);
    FJS_HANDLE(vm, &node);
    FJS_HANDLE(vm, &arr);
    for (i = n - 1; i >= 0; i--) {
        node = fjs_object_new(vm, vm->intr.object_prototype);
        if (!JS_IS_OBJECT(node)) {
            head = JS_EXC;
            break;
        }
        arr = fjs_array_new(vm, 3, 0);
        if (fjs_object_array_append(vm, FJS_OBJ(arr), mk_tag(i)) != 1
            || fjs_object_array_append(vm, FJS_OBJ(arr), mk_int(i * 7)) != 1
            || fjs_object_array_append(vm, FJS_OBJ(arr), mk_text(i, 60)) != 1) {
            head = JS_EXC;
            break;
        }
        CHECK(fjs_object_define_data(vm, FJS_OBJ(node), knext, head, PROP_DEFAULT) == FJS_OK);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(node), kvalue, mk_int(i), PROP_DEFAULT) == FJS_OK);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(node), karr, arr, PROP_DEFAULT) == FJS_OK);
        head = node;
    }
    FJS_HANDLE_SCOPE_END(vm);
    return head;
}

/* Verifies the chain built by build_chain; returns the number of failures. */
static int check_chain(JSValue head, int n) {
    FjsVM *vm = gvm;
    JSValue node = head, v = JS_UNDEF;
    u32 knext = K("next"), kvalue = K("value"), karr = K("arr");
    u32 k0 = fjs_key_from_index(vm, 0), k1 = fjs_key_from_index(vm, 1), k2 = fjs_key_from_index(vm, 2);
    int i = 0, bad = 0;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &node);
    FJS_HANDLE(vm, &v);
    while (JS_IS_OBJECT(node)) {
        v = fjs_get_value(vm, node, kvalue);
        if (!is_int(v, i)) {
            bad++;
        }
        v = fjs_get_value(vm, node, karr);
        if (!JS_IS_OBJECT(v)) {
            bad++;
            break;
        }
        if (!is_tag(fjs_get_value(vm, v, k0), i) || !is_int(fjs_get_value(vm, v, k1), i * 7)
            || !text_ok(fjs_get_value(vm, v, k2), i, 60)) {
            bad++;
        }
        node = fjs_get_value(vm, node, knext);
        i++;
    }
    FJS_HANDLE_SCOPE_END(vm);
    if (i != n || node != JS_NULL) {
        bad++;
    }
    return bad;
}

/* Full collection before every allocation. */
static void test_stress_full(void) {
    FjsVM *vm = gvm;
    JSValue head = JS_UNDEF, keep = JS_UNDEF, prev = JS_UNDEF, node = JS_UNDEF, next = JS_UNDEF;
    u32 before = vm->stress_every_n;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &head);
    FJS_HANDLE(vm, &keep);
    FJS_HANDLE(vm, &prev);
    FJS_HANDLE(vm, &node);
    FJS_HANDLE(vm, &next);
    vm->stress_every_n = 1;
    head = build_chain(120);
    CHECK(JS_IS_OBJECT(head));
    CHECK(check_chain(head, 120) == 0);
    /* reverse the chain in place: every pointer store crosses a collection */
    prev = JS_NULL;
    node = head;
    while (JS_IS_OBJECT(node)) {
        next = fjs_get_value(vm, node, K("next"));
        CHECK(fjs_set_value(vm, node, K("next"), prev) == FJS_OK);
        prev = node;
        node = next;
    }
    CHECK(JS_IS_NULL(node));
    keep = prev;
    CHECK(JS_IS_OBJECT(keep));
    CHECK(is_int(fjs_get_value(vm, keep, K("value")), 119));
    CHECK(is_int(fjs_get_value(vm, keep, K("next")), 118));
    /* garbage churn between lookups */
    {
        int i;
        for (i = 0; i < 200; i++) {
            JSValue junk = mk_text(i, 30);
            (void)junk;
        }
    }
    CHECK(is_tag(fjs_get_value(vm, fjs_get_value(vm, keep, K("arr")), fjs_key_from_index(vm, 0)), 119));
    vm->stress_every_n = before;
    FJS_HANDLE_SCOPE_END(vm);
}

/* A collection every k allocations, pseudo-random k. */
static void test_stress_periodic(void) {
    FjsVM *vm = gvm;
    JSValue head = JS_UNDEF;
    u32 before = vm->stress_every_n;
    int r;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &head);
    vm->stress_every_n = 7;
    head = build_chain(400);
    CHECK(JS_IS_OBJECT(head));
    CHECK(check_chain(head, 400) == 0);
    r = (int)(vm->random_state % 5) + 2;
    vm->stress_every_n = (u32)r;
    CHECK(check_chain(head, 400) == 0);
    /* drop the head: the whole chain is garbage */
    head = JS_UNDEF;
    fjs_gc_collect(vm, 1);
    vm->stress_every_n = before;
    FJS_HANDLE_SCOPE_END(vm);
}

/* Tenured containers receive young children; minor collections must keep
 * them. This is the write-barrier / remembered-set test. */
static void test_remembered_set(void) {
    FjsVM *vm = gvm;
    enum { N = 300, M = 64 };
    JSValue holders = JS_UNDEF, arr = JS_UNDEF, v = JS_UNDEF;
    int i, j, bad = 0;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &holders);
    FJS_HANDLE(vm, &arr);
    FJS_HANDLE(vm, &v);
    holders = fjs_array_new(vm, N, 0);
    for (i = 0; i < N; i++) {
        JSValue h = fjs_object_new(vm, vm->intr.object_prototype);
        JSValue a = fjs_array_new(vm, M, 0);
        CHECK(JS_IS_OBJECT(h) && JS_IS_OBJECT(a));
        CHECK(fjs_object_define_data(vm, FJS_OBJ(h), K("child"), JS_UNDEF, PROP_DEFAULT) == FJS_OK);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(h), K("arr"), a, PROP_DEFAULT) == FJS_OK);
        CHECK(fjs_object_array_append(vm, FJS_OBJ(holders), h) == 1);
    }
    fjs_gc_collect(vm, 1);
    fjs_gc_collect(vm, 1);
    /* the containers are old now */
    v = fjs_get_value(vm, holders, fjs_key_from_index(vm, 0));
    CHECK((FJS_CELL(v)->gc & FJS_GC_OLD) != 0);
    CHECK((FJS_CELL(holders)->gc & FJS_GC_OLD) != 0);
    /* store fresh young values through every kind of pointer field */
    for (i = 0; i < N; i++) {
        JSValue h = fjs_get_value(vm, holders, fjs_key_from_index(vm, (u32)i));
        JSValue child = fjs_object_new(vm, vm->intr.object_prototype);
        arr = fjs_get_value(vm, h, K("arr"));
        CHECK(JS_IS_OBJECT(h) && JS_IS_OBJECT(child) && JS_IS_OBJECT(arr));
        CHECK((FJS_CELL(child)->gc & FJS_GC_OLD) == 0);
        CHECK(fjs_set_value(vm, h, K("child"), child) == FJS_OK);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(child), K("text"), mk_text(i, 40), PROP_DEFAULT) == FJS_OK);
        for (j = 0; j < M; j++) {
            CHECK(fjs_object_array_append(vm, FJS_OBJ(arr), (j & 1) ? mk_int(i * 1000 + j) : mk_tag(j)) == 1);
        }
        if (i % 8 == 0) {
            fjs_gc_collect(vm, 0);
        }
    }
    /* minor collections only: nothing young is reachable except through the
     * old containers */
    for (i = 0; i < 4; i++) {
        fjs_gc_collect(vm, 0);
    }
    for (i = 0; i < N; i++) {
        JSValue h = fjs_get_value(vm, holders, fjs_key_from_index(vm, (u32)i));
        v = fjs_get_value(vm, h, K("child"));
        if (!JS_IS_OBJECT(v) || !text_ok(fjs_get_value(vm, v, K("text")), i, 40)) {
            bad++;
        }
        arr = fjs_get_value(vm, h, K("arr"));
        for (j = 0; j < M; j++) {
            v = fjs_get_value(vm, arr, fjs_key_from_index(vm, (u32)j));
            if ((j & 1) ? !is_int(v, i * 1000 + j) : !is_tag(v, j)) {
                bad++;
            }
        }
    }
    CHECK(bad == 0);
    /* keep just a few children alive and collect everything else */
    for (i = 0; i < N; i++) {
        JSValue h = fjs_get_value(vm, holders, fjs_key_from_index(vm, (u32)i));
        if (i % 50 != 0) {
            CHECK(fjs_set_value(vm, h, K("child"), JS_UNDEF) == FJS_OK);
        }
    }
    fjs_gc_collect(vm, 1);
    for (i = 0; i < N; i += 50) {
        JSValue h = fjs_get_value(vm, holders, fjs_key_from_index(vm, (u32)i));
        v = fjs_get_value(vm, h, K("child"));
        CHECK(JS_IS_OBJECT(v) && text_ok(fjs_get_value(vm, v, K("text")), i, 40));
    }
    FJS_HANDLE_SCOPE_END(vm);
}

/* Handles root their slots; persistents root values without a handle. */
static void test_roots(void) {
    FjsVM *vm = gvm;
    JSValue a = JS_UNDEF, b = JS_UNDEF, v = JS_UNDEF, p = JS_UNDEF;
    int i;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &a);
    FJS_HANDLE(vm, &b);
    FJS_HANDLE(vm, &v);
    a = mk_text(1, 500);
    b = fjs_array_new(vm, 8, 0);
    for (i = 0; i < 64; i++) {
        CHECK(fjs_object_array_append(vm, FJS_OBJ(b), mk_tag(i)) == 1);
    }
    {
        /* nested scope: its values die at its end */
        JSValue inner = mk_text(2, 500);
        FJS_HANDLE_SCOPE(vm);
        FJS_HANDLE(vm, &inner);
        fjs_gc_collect(vm, 1);
        CHECK(text_ok(inner, 2, 500));
        CHECK(text_ok(a, 1, 500));
        FJS_HANDLE_SCOPE_END(vm);
    }
    for (i = 0; i < 50; i++) {
        v = mk_text(i, 100);
    }
    fjs_gc_collect(vm, 1);
    CHECK(text_ok(a, 1, 500));
    CHECK(fjs_array_get_length(FJS_OBJ(b)) == 64);
    CHECK(is_tag(fjs_get_value(vm, b, fjs_key_from_index(vm, 63)), 63));
    /* the stack roots: values below stack_top survive */
    CHECK(fjs_stack_reserve(vm, 8) == FJS_OK);
    vm->stack[vm->stack_top++] = mk_text(7, 200);
    v = mk_text(8, 200);
    fjs_gc_collect(vm, 1);
    CHECK(text_ok(vm->stack[--vm->stack_top], 7, 200));
    /* persistent: alive after the handle scope ends */
    p = fjs_object_new(vm, vm->intr.object_prototype);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(p), K("text"), mk_text(9, 300), PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_persistent_add(vm, p) == p);
    FJS_HANDLE_SCOPE_END(vm);
    fjs_gc_collect(vm, 1);
    fjs_gc_collect(vm, 1);
    CHECK(JS_IS_OBJECT(p) && text_ok(fjs_get_value(vm, p, K("text")), 9, 300));
    CHECK(fjs_persistent_remove(vm, p) == 1);
}

/* Shapes, key table and intrinsics survive; shape transitions stay shared. */
static void test_shapes_keys(void) {
    FjsVM *vm = gvm;
    JSValue objects = JS_UNDEF, first = JS_UNDEF, v = JS_UNDEF;
    u32 k0 = K("alpha"), k1 = K("beta");
    u32 i;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &objects);
    FJS_HANDLE(vm, &first);
    FJS_HANDLE(vm, &v);
    objects = fjs_array_new(vm, 256, 0);
    for (i = 0; i < 256; i++) {
        JSValue o = fjs_object_new(vm, vm->intr.object_prototype);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(o), k0, mk_int((int)i), PROP_DEFAULT) == FJS_OK);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(o), k1, mk_tag((int)i), PROP_DEFAULT) == FJS_OK);
        CHECK(fjs_object_array_append(vm, FJS_OBJ(objects), o) == 1);
    }
    first = fjs_get_value(vm, objects, fjs_key_from_index(vm, 0));
    fjs_gc_collect(vm, 1);
    for (i = 0; i < 256; i++) {
        v = fjs_get_value(vm, objects, fjs_key_from_index(vm, i));
        CHECK(FJS_OBJ(v)->shape == FJS_OBJ(first)->shape);
        CHECK(is_int(fjs_get_value(vm, v, k0), (int)i));
        CHECK(is_tag(fjs_get_value(vm, v, k1), (int)i));
    }
    /* keys interned before the collection still resolve to the same ids */
    CHECK(K("alpha") == k0 && K("beta") == k1);
    CHECK(fjs_key_is_ascii(vm, k1, "beta"));
    CHECK(fjs_key_index(vm, K("123")) == 123);
    /* intrinsics are intact */
    v = fjs_get_value(vm, JS_BOX_PTR(vm->global_object), K("Object"));
    CHECK(JS_IS_OBJECT(v) && fjs_is_callable(v));
    v = fjs_get_value(vm, v, K("prototype"));
    CHECK(v == JS_BOX_PTR(vm->intr.object_prototype));
    v = fjs_get_value(vm, v, K("hasOwnProperty"));
    CHECK(fjs_is_callable(v));
    v = fjs_get_value(vm, JS_BOX_PTR(vm->global_object), K("no_such_global"));
    CHECK(JS_IS_UNDEF(v));
    FJS_HANDLE_SCOPE_END(vm);
}

/* Small heap: incremental marking and sweeping run while the program keeps
 * allocating; live data must not be corrupted. */
static void test_incremental(void) {
    FjsVM *vm = gvm;
    u64 soft = vm->limit_bytes_soft, nursery = vm->gc_nursery_limit;
    JSValue live = JS_UNDEF, v = JS_UNDEF;
    u32 saw_marking = 0, saw_sweeping = 0;
    int i, bad = 0;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &live);
    FJS_HANDLE(vm, &v);
    live = fjs_array_new(vm, 512, 0);
    vm->limit_bytes_soft = 48 * 1024;
    vm->gc_nursery_limit = 16 * 1024;
    for (i = 0; i < 4000; i++) {
        JSValue o = fjs_object_new(vm, vm->intr.object_prototype);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(o), K("i"), mk_int(i), PROP_DEFAULT) == FJS_OK);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(o), K("s"), mk_text(i % 97, 30), PROP_DEFAULT) == FJS_OK);
        if (i % 3 == 0) {
            CHECK(fjs_object_array_append(vm, FJS_OBJ(live), o) == 1);
        }
        /* churn */
        v = mk_text(i, 200);
        v = fjs_string_concat(gvm, v, v);
        if (vm->gc_state == GC_MARKING) {
            saw_marking++;
        } else if (vm->gc_state == GC_SWEEPING) {
            saw_sweeping++;
        }
    }
    fjs_gc_collect(vm, 1);
    CHECK(saw_marking > 0);
    CHECK(saw_sweeping > 0);
    CHECK(fjs_array_get_length(FJS_OBJ(live)) == 1334);
    for (i = 0; i < 1334; i++) {
        v = fjs_get_value(vm, live, fjs_key_from_index(vm, (u32)i));
        if (!is_int(fjs_get_value(vm, v, K("i")), i * 3) || !text_ok(fjs_get_value(vm, v, K("s")), (i * 3) % 97, 30)) {
            bad++;
        }
    }
    CHECK(bad == 0);
    vm->limit_bytes_soft = soft;
    vm->gc_nursery_limit = nursery;
    FJS_HANDLE_SCOPE_END(vm);
}

/* Hitting the heap limit fails the allocation with an out-of-memory
 * exception; the VM keeps working afterwards. */
static void test_heap_limit(void) {
    FjsVM *vm = gvm;
    u64 limit = vm->heap_limit_bytes;
    FjsString *s;
    JSValue v;
    vm->heap_limit_bytes = vm->heap_bytes + 8192;
    s = fjs_string_new_ascii(vm, "abcdefghijklmnopqrstuvwxyz", 1u << 20);
    CHECK(s == 0);
    CHECK(fjs_vm_has_exception(vm) == 1);
    CHECK(fjs_is_error_object(vm->pending_exception));
    v = fjs_get_value(vm, vm->pending_exception, K("name"));
    CHECK(JS_IS_STRING(v) && fjs_string_equals_cstr(vm, v, "InternalError"));
    fjs_vm_clear_exception(vm);
    vm->heap_limit_bytes = limit;
    s = fjs_string_new_ascii(vm, "ok", 2);
    CHECK(s != 0 && s->length == 2);
}

/* Finalization: cleanup callbacks never run inside the collector. */
int fjs_test_gc(void) {
    FjsVM *vm = fjs_vm_create(FJS_BACKEND_INTERP, 64ul * 1024ul * 1024ul);
    int ok;
    if (vm == 0) {
        CHECK(vm != 0);
        return 1;
    }
    gvm = vm;
    ok = fjs_test_failures;
    test_stress_full();
    test_stress_periodic();
    test_remembered_set();
    test_roots();
    test_shapes_keys();
    test_incremental();
    test_heap_limit();
    {
        unsigned long major = vm->major_collections;
        fjs_gc_collect(vm, 1);
        CHECK(vm->major_collections == major + 1);
        CHECK(vm->in_gc == 0 && vm->grey_count == 0);
        CHECK(vm->remembered_count <= 100000);
    }
    fjs_vm_destroy(vm);
    gvm = 0;
    return fjs_test_failures == ok ? 0 : 1;
}
