/* Object model: shapes, dictionary mode, descriptors, prototypes, arrays and
 * elements, string exotic objects, symbols, functions and errors. Runs with
 * the GC stress option so every allocation collects. */
#include "tests.h"
#include "fakejs_internal.h"

#include <stdio.h>
#include <string.h>

static FjsVM *tvm;

static JSValue mk_int(int x) {
    return JS_FROM_INT(x);
}

static int is_int(JSValue v, int x) {
    return JS_IS_INT(v) && JS_INT(v) == x;
}

static int is_str(JSValue v, const char *ascii) {
    return JS_IS_STRING(v) && fjs_string_equals_cstr(tvm, v, ascii);
}

/* Returns a fresh string of the form "s<n>". */
static JSValue mk_tag(int n) {
    char buf[24];
    snprintf(buf, sizeof buf, "s%d", n);
    return fjs_string_from_ascii(tvm, buf, (u32)strlen(buf));
}

static int is_tag(JSValue v, int n) {
    char buf[24];
    snprintf(buf, sizeof buf, "s%d", n);
    return JS_IS_STRING(v) && fjs_string_equals_ascii(tvm, v, buf, (u32)strlen(buf));
}

static JSValue bi_add(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    int a = JS_INT(fjs_to_i32(vm, fjs_arg(argc, argv, 0)));
    int b = JS_INT(fjs_to_i32(vm, fjs_arg(argc, argv, 1)));
    (void)this_val;
    (void)new_target;
    return JS_FROM_INT(a + b);
}

static int g_get_calls;
static int g_set_calls;
static JSValue g_last_this;

static JSValue bi_getter(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)vm;
    (void)argc;
    (void)argv;
    (void)new_target;
    g_get_calls++;
    g_last_this = this_val;
    return JS_FROM_INT(g_get_calls * 100);
}

static JSValue bi_setter(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)vm;
    (void)new_target;
    g_set_calls++;
    g_last_this = this_val;
    return argc > 0 ? argv[0] : JS_UNDEF;
}

/* ---- plain objects ---- */

static void test_plain_objects(void) {
    FjsVM *vm = tvm;
    JSValue obj = JS_UNDEF, v = JS_UNDEF, proto = JS_UNDEF;
    FjsPropDesc desc;
    FjsKeyList list = {0, 0, 0};
    u32 ka = fjs_key_from_cstr(vm, "a");
    u32 kb = fjs_key_from_cstr(vm, "b");
    u32 kc = fjs_key_from_cstr(vm, "c");
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &obj);
    FJS_HANDLE(vm, &v);
    FJS_HANDLE(vm, &proto);

    proto = fjs_object_new(vm, vm->intr.object_prototype);
    CHECK(JS_IS_OBJECT(proto));
    CHECK(fjs_object_define_data(vm, FJS_OBJ(proto), ka, mk_int(10), PROP_DEFAULT) == FJS_OK);

    obj = fjs_object_new(vm, FJS_OBJ(proto));
    CHECK(JS_IS_OBJECT(obj));
    /* inherited */
    v = fjs_get_value(vm, obj, ka);
    CHECK(is_int(v, 10));
    CHECK(fjs_object_get_own_data(FJS_OBJ(obj), ka, &v) == 0);
    CHECK(fjs_has_value(vm, obj, ka) == 1);

    /* define, get, set, overwrite, attributes */
    CHECK(fjs_object_define_data(vm, FJS_OBJ(obj), kb, mk_int(1), PROP_DEFAULT) == FJS_OK);
    v = fjs_get_value(vm, obj, kb);
    CHECK(is_int(v, 1));
    CHECK(fjs_set_value(vm, obj, kb, mk_int(2)) == FJS_OK);
    v = fjs_get_value(vm, obj, kb);
    CHECK(is_int(v, 2));
    CHECK(fjs_object_get_own(vm, FJS_OBJ(obj), kb, &desc) == 1);
    CHECK(desc.has_value && is_int(desc.value, 2));
    CHECK(desc.writable && desc.enumerable && desc.configurable && !desc.is_accessor);

    /* receiver semantics: a writable data property on the prototype is
     * created on the receiver */
    CHECK(fjs_set_value(vm, obj, ka, mk_int(11)) == FJS_OK);
    v = fjs_get_value(vm, proto, ka);
    CHECK(is_int(v, 10));
    v = fjs_get_value(vm, obj, ka);
    CHECK(is_int(v, 11));

    /* non-writable: sloppy set is ignored, strict set throws */
    CHECK(fjs_object_define_data(vm, FJS_OBJ(obj), kc, mk_int(5), PROP_ENUMERABLE) == FJS_OK);
    CHECK(fjs_set_value(vm, obj, kc, mk_int(6)) == FJS_OK);
    v = fjs_get_value(vm, obj, kc);
    CHECK(is_int(v, 5));
    CHECK(fjs_set_or_throw(vm, obj, kc, mk_int(6)) == FJS_EXCEPTION);
    CHECK(fjs_vm_has_exception(vm) == 1);
    CHECK(fjs_is_error_object(vm->pending_exception));
    v = fjs_get_value(vm, vm->pending_exception, fjs_key_from_cstr(vm, "name"));
    CHECK(is_str(v, "TypeError"));
    fjs_vm_clear_exception(vm);

    /* redefining a non-configurable, non-writable property is refused */
    fjs_prop_desc_clear(&desc);
    desc.has_value = 1;
    desc.value = mk_int(7);
    CHECK(fjs_object_define_own(vm, FJS_OBJ(obj), kc, &desc) == 0);
    /* same value is allowed */
    desc.value = mk_int(5);
    CHECK(fjs_object_define_own(vm, FJS_OBJ(obj), kc, &desc) == 1);
    /* deleting a configurable property, then a non-configurable one */
    CHECK(fjs_delete_value(vm, obj, kb, 1) == 1);
    CHECK(fjs_has_value(vm, obj, kb) == 0);
    /* strict deletion of a non-configurable property throws */
    CHECK(fjs_delete_value(vm, obj, kc, 1) == FJS_EXCEPTION);
    CHECK(fjs_vm_has_exception(vm) == 1);
    v = fjs_get_value(vm, vm->pending_exception, fjs_key_from_cstr(vm, "name"));
    CHECK(is_str(v, "TypeError"));
    fjs_vm_clear_exception(vm);
    CHECK(fjs_delete_value(vm, obj, kc, 0) == 0);   /* "delete x" is false */
    CHECK(fjs_has_value(vm, obj, kc) == 1);

    /* own keys: strings in creation order */
    CHECK(fjs_object_own_keys(vm, FJS_OBJ(obj), &list) == FJS_OK);
    CHECK(list.count == 2);
    CHECK(list.count == 2 && list.keys[0] == ka && list.keys[1] == kc);
    fjs_key_list_free(&list);

    /* [[GetPrototypeOf]] / [[SetPrototypeOf]] */
    v = JS_UNDEF;
    CHECK(fjs_object_get_prototype(vm, FJS_OBJ(obj), &v) == FJS_OK);
    CHECK(v == proto);
    CHECK(fjs_object_set_prototype(vm, FJS_OBJ(obj), JS_NULL) == 1);
    CHECK(fjs_object_get_prototype(vm, FJS_OBJ(obj), &v) == FJS_OK);
    CHECK(v == JS_NULL);
    v = fjs_get_value(vm, obj, ka);
    CHECK(is_int(v, 11));
    CHECK(fjs_object_set_prototype(vm, FJS_OBJ(obj), proto) == 1);
    /* cycle refused */
    CHECK(fjs_object_set_prototype(vm, FJS_OBJ(proto), obj) == 0);
    CHECK(fjs_object_get_prototype(vm, FJS_OBJ(proto), &v) == FJS_OK);
    CHECK(v == JS_BOX_PTR(vm->intr.object_prototype));

    /* extensibility */
    CHECK(fjs_object_is_extensible(vm, FJS_OBJ(obj)) == 1);
    CHECK(fjs_object_prevent_extensions(vm, FJS_OBJ(obj)) == 1);
    CHECK(fjs_object_is_extensible(vm, FJS_OBJ(obj)) == 0);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(obj), kb, mk_int(1), PROP_DEFAULT) == 0);
    CHECK(fjs_object_set_element(vm, FJS_OBJ(obj), 0, mk_int(1)) == 0);
    CHECK(fjs_has_value(vm, obj, kb) == 0);
    CHECK(fjs_set_value(vm, obj, ka, mk_int(12)) == FJS_OK);
    v = fjs_get_value(vm, obj, ka);
    CHECK(is_int(v, 12));
    FJS_HANDLE_SCOPE_END(vm);
}

/* ---- shapes and dictionary mode ---- */

static void test_shapes(void) {
    FjsVM *vm = tvm;
    JSValue a = JS_UNDEF, b = JS_UNDEF, c = JS_UNDEF, d = JS_UNDEF, v = JS_UNDEF;
    u32 kx = fjs_key_from_cstr(vm, "x");
    u32 ky = fjs_key_from_cstr(vm, "y");
    u32 kz = fjs_key_from_cstr(vm, "z");
    u32 kw = fjs_key_from_cstr(vm, "w");
    int i;
    FjsKeyList list = {0, 0, 0};
    FjsPropDesc desc;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &a);
    FJS_HANDLE(vm, &b);
    FJS_HANDLE(vm, &c);
    FJS_HANDLE(vm, &d);
    FJS_HANDLE(vm, &v);

    a = fjs_object_new(vm, vm->intr.object_prototype);
    b = fjs_object_new(vm, vm->intr.object_prototype);
    c = fjs_object_new(vm, vm->intr.object_prototype);
    CHECK(FJS_OBJ(a)->shape == FJS_OBJ(b)->shape);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(a), kx, mk_int(1), PROP_DEFAULT) == FJS_OK);
    CHECK(FJS_OBJ(a)->shape != FJS_OBJ(b)->shape);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(b), kx, mk_int(2), PROP_DEFAULT) == FJS_OK);
    /* same transition from the empty shape: shared */
    CHECK(FJS_OBJ(a)->shape == FJS_OBJ(b)->shape);
    CHECK(fjs_shape_find(FJS_OBJ(a)->shape, kx) == 0);
    /* a different attribute set is a different transition */
    CHECK(fjs_object_define_data(vm, FJS_OBJ(c), kx, mk_int(3), PROP_WRITABLE) == FJS_OK);
    CHECK(FJS_OBJ(c)->shape != FJS_OBJ(a)->shape);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(a), ky, mk_int(4), PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(b), ky, mk_int(5), PROP_DEFAULT) == FJS_OK);
    CHECK(FJS_OBJ(a)->shape == FJS_OBJ(b)->shape);
    CHECK(fjs_shape_find(FJS_OBJ(a)->shape, ky) == 1);
    /* storing through the fast path keeps the shape */
    CHECK(fjs_object_store_data(vm, FJS_OBJ(a), ky, mk_int(6)) == 1);
    CHECK(is_int(fjs_get_value(vm, a, ky), 6));
    CHECK(is_int(fjs_get_value(vm, b, ky), 5));

    /* many properties: slots grow, shapes chain */
    for (i = 0; i < 300; i++) {
        char name[16];
        u32 key;
        snprintf(name, sizeof name, "p%d", i);
        key = fjs_key_from_cstr(vm, name);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(a), key, mk_int(i), PROP_DEFAULT) == FJS_OK);
    }
    CHECK(is_int(fjs_get_value(vm, a, fjs_key_from_cstr(vm, "p299")), 299));
    CHECK(is_int(fjs_get_value(vm, a, fjs_key_from_cstr(vm, "p150")), 150));
    CHECK(is_int(fjs_get_value(vm, a, kx), 1));

    /* deleting goes to dictionary mode and keeps the other properties */
    CHECK(fjs_delete_value(vm, a, fjs_key_from_cstr(vm, "p100"), 1) == 1);
    CHECK(FJS_OBJ(a)->flags & OBJ_DICTIONARY);
    CHECK(fjs_has_value(vm, a, fjs_key_from_cstr(vm, "p100")) == 0);
    CHECK(is_int(fjs_get_value(vm, a, fjs_key_from_cstr(vm, "p101")), 101));
    CHECK(is_int(fjs_get_value(vm, a, fjs_key_from_cstr(vm, "p99")), 99));
    CHECK(is_int(fjs_get_value(vm, a, ky), 6));
    /* adds and deletes in dictionary mode */
    for (i = 0; i < 200; i++) {
        char name[16];
        snprintf(name, sizeof name, "q%d", i);
        CHECK(fjs_object_define_data(vm, FJS_OBJ(a), fjs_key_from_cstr(vm, name), mk_tag(i), PROP_DEFAULT) == FJS_OK);
    }
    for (i = 0; i < 200; i += 2) {
        char name[16];
        snprintf(name, sizeof name, "q%d", i);
        CHECK(fjs_delete_value(vm, a, fjs_key_from_cstr(vm, name), 1) == 1);
    }
    for (i = 0; i < 200; i++) {
        char name[16];
        v = fjs_get_value(vm, a, fjs_key_from_cstr(vm, name));
        CHECK((i & 1) ? is_tag(v, i) : JS_IS_UNDEF(v));
    }
    /* order: creation order of the surviving properties */
    CHECK(fjs_object_own_keys(vm, FJS_OBJ(a), &list) == FJS_OK);
    CHECK(list.count == 2 + 299 + 100);
    CHECK(list.count > 2 && list.keys[0] == kx && list.keys[1] == ky);
    fjs_key_list_free(&list);

    /* accessor then data on the same key; attribute change keeps the shape unique */
    d = fjs_object_new(vm, vm->intr.object_prototype);
    CHECK(fjs_object_define_accessor(vm, FJS_OBJ(d), kx, JS_UNDEF, JS_UNDEF, PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_object_get_own(vm, FJS_OBJ(d), kx, &desc) == 1 && desc.is_accessor);
    v = fjs_get_value(vm, d, kx);
    CHECK(v == JS_UNDEF);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(d), kx, mk_int(1), PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_object_get_own(vm, FJS_OBJ(d), kx, &desc) == 1 && !desc.is_accessor && is_int(desc.value, 1));
    {
        FjsShape *before = FJS_OBJ(d)->shape;
        CHECK(fjs_object_define_slot(vm, FJS_OBJ(d), kx, mk_int(2), PROP_DEFAULT & ~PROP_CONFIGURABLE, 0) == FJS_OK);
        CHECK(FJS_OBJ(d)->shape != before);
        CHECK(is_int(fjs_get_value(vm, d, kx), 2));
    }
    /* a shape shared with another object is never mutated in place */
    CHECK(fjs_object_define_data(vm, FJS_OBJ(c), ky, mk_int(7), PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(c), kz, mk_int(8), PROP_DEFAULT) == FJS_OK);
    {
        FjsShape *shared = FJS_OBJ(c)->shape;
        CHECK(fjs_object_define_slot(vm, FJS_OBJ(c), ky, mk_int(9), PROP_DEFAULT & ~PROP_WRITABLE, 0) == FJS_OK);
        CHECK(FJS_OBJ(c)->shape != shared);
        CHECK(fjs_shape_find(FJS_OBJ(c)->shape, kz) == 2);
    }
    CHECK(fjs_object_define_data(vm, FJS_OBJ(d), kw, mk_int(3), PROP_DEFAULT) == FJS_OK);
    CHECK(is_int(fjs_get_value(vm, d, kw), 3));
    FJS_HANDLE_SCOPE_END(vm);
}

/* ---- accessors ---- */

static void test_accessors(void) {
    FjsVM *vm = tvm;
    JSValue obj = JS_UNDEF, proto = JS_UNDEF, getter = JS_UNDEF, setter = JS_UNDEF, v = JS_UNDEF;
    u32 k = fjs_key_from_cstr(vm, "acc");
    FjsPropDesc desc;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &obj);
    FJS_HANDLE(vm, &proto);
    FJS_HANDLE(vm, &getter);
    FJS_HANDLE(vm, &setter);
    FJS_HANDLE(vm, &v);
    getter = fjs_function_new_native(vm, bi_getter, "get acc", 0);
    setter = fjs_function_new_native(vm, bi_setter, "set acc", 1);
    CHECK(JS_IS_OBJECT(getter) && fjs_is_callable(getter));
    proto = fjs_object_new(vm, vm->intr.object_prototype);
    CHECK(fjs_object_define_accessor(vm, FJS_OBJ(proto), k, getter, setter, PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_object_get_own(vm, FJS_OBJ(proto), k, &desc) == 1);
    CHECK(desc.is_accessor && desc.getter == getter && desc.setter == setter);
    obj = fjs_object_new(vm, FJS_OBJ(proto));
    g_get_calls = 0;
    g_set_calls = 0;
    v = fjs_get_value(vm, obj, k);
    CHECK(is_int(v, 100));
    CHECK(g_get_calls == 1 && g_last_this == obj);
    CHECK(fjs_set_value(vm, obj, k, mk_int(42)) == FJS_OK);
    CHECK(g_set_calls == 1 && g_last_this == obj);
    /* the accessor runs on the receiver, so no own property is created */
    CHECK(fjs_object_get_own(vm, FJS_OBJ(obj), k, &desc) == 0);
    /* getter only: a set is a silent no-op in sloppy code */
    CHECK(fjs_object_define_accessor(vm, FJS_OBJ(proto), k, getter, JS_UNDEF, PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_set_value(vm, obj, k, mk_int(1)) == FJS_OK);
    CHECK(fjs_set_or_throw(vm, obj, k, mk_int(1)) == FJS_EXCEPTION);
    fjs_vm_clear_exception(vm);
    /* dictionary-mode accessor */
    CHECK(fjs_delete_value(vm, proto, k, 1) == 1);
    CHECK(fjs_object_define_accessor(vm, FJS_OBJ(proto), k, getter, setter, PROP_DEFAULT) == FJS_OK);
    g_get_calls = 0;
    v = fjs_get_value(vm, obj, k);
    CHECK(is_int(v, 100));
    v = fjs_object_call_getter(vm, getter, obj);
    CHECK(is_int(v, 200));
    FJS_HANDLE_SCOPE_END(vm);
}

/* ---- arrays and elements ---- */

static void test_arrays(void) {
    FjsVM *vm = tvm;
    JSValue arr = JS_UNDEF, o = JS_UNDEF, v = JS_UNDEF;
    FjsPropDesc desc;
    FjsKeyList list = {0, 0, 0};
    u32 klen = vm->wk[FJS_WK_length];
    u32 kn = fjs_key_from_cstr(vm, "n");
    u32 i;
    int is_arr = 0;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &arr);
    FJS_HANDLE(vm, &o);
    FJS_HANDLE(vm, &v);

    arr = fjs_array_new(vm, 4, 0);
    CHECK(JS_IS_OBJECT(arr) && fjs_is_array_value(vm, arr, &is_arr) == FJS_OK && is_arr == 1);
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 0);
    for (i = 0; i < 6; i++) {
        CHECK(fjs_object_array_append(vm, FJS_OBJ(arr), mk_int((int)i)) == 1);
    }
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 6);
    CHECK(!fjs_elements_is_holey(FJS_OBJ(arr)->elements));
    CHECK(is_int(fjs_get_value(vm, arr, fjs_key_from_index(vm, 5)), 5));
    CHECK(JS_IS_UNDEF(fjs_get_value(vm, arr, fjs_key_from_index(vm, 6))));
    CHECK(fjs_has_value(vm, arr, fjs_key_from_index(vm, 6)) == 0);
    /* length is a non-enumerable, non-configurable writable own property */
    CHECK(fjs_object_get_own(vm, FJS_OBJ(arr), klen, &desc) == 1);
    CHECK(desc.has_value && is_int(desc.value, 6) && desc.writable && !desc.enumerable && !desc.configurable);

    /* writing beyond the end makes holes and extends the length */
    CHECK(fjs_set_value(vm, arr, fjs_key_from_index(vm, 10), mk_tag(10)) == FJS_OK);
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 11);
    CHECK(fjs_elements_is_holey(FJS_OBJ(arr)->elements));
    CHECK(JS_IS_UNDEF(fjs_get_value(vm, arr, fjs_key_from_index(vm, 7))));
    CHECK(fjs_has_value(vm, arr, fjs_key_from_index(vm, 7)) == 0);
    CHECK(is_tag(fjs_get_value(vm, arr, fjs_key_from_index(vm, 10)), 10));
    /* a hole falls through to the prototype */
    o = fjs_object_new(vm, vm->intr.object_prototype);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(o), fjs_key_from_index(vm, 7), mk_int(700), PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_object_set_prototype(vm, FJS_OBJ(arr), o) == 1);
    CHECK(is_int(fjs_get_value(vm, arr, fjs_key_from_index(vm, 7)), 700));
    CHECK(fjs_object_get_own(vm, FJS_OBJ(arr), fjs_key_from_index(vm, 7), &desc) == 0);
    CHECK(fjs_object_set_prototype(vm, FJS_OBJ(arr), JS_NULL) == 1);

    /* shrinking the length deletes the tail */
    CHECK(fjs_set_value(vm, arr, klen, mk_int(8)) == FJS_OK);
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 8);
    CHECK(fjs_has_value(vm, arr, fjs_key_from_index(vm, 10)) == 0);
    CHECK(is_int(fjs_get_value(vm, arr, fjs_key_from_index(vm, 6)), 6));
    /* a large length allocates nothing */
    CHECK(fjs_set_value(vm, arr, klen, fjs_number_from_u32(1000000)) == FJS_OK);
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 1000000);
    CHECK(FJS_OBJ(arr)->elements == 0 || FJS_OBJ(arr)->elements->length <= 16);
    /* invalid lengths throw a RangeError */
    CHECK(fjs_set_value(vm, arr, klen, fjs_box_double(-1.0)) == FJS_EXCEPTION);
    CHECK(fjs_vm_has_exception(vm) == 1);
    v = fjs_get_value(vm, vm->pending_exception, fjs_key_from_cstr(vm, "name"));
    CHECK(is_str(v, "RangeError"));
    fjs_vm_clear_exception(vm);
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 1000000);
    CHECK(fjs_set_value(vm, arr, klen, mk_int(3)) == FJS_OK);

    /* a non-writable length freezes the element set */
    fjs_prop_desc_clear(&desc);
    desc.has_writable = 1;
    desc.writable = 0;
    CHECK(fjs_object_define_own(vm, FJS_OBJ(arr), klen, &desc) == 1);
    CHECK(fjs_object_array_append(vm, FJS_OBJ(arr), mk_int(9)) != 1);
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 3);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(arr), fjs_key_from_index(vm, 3), mk_int(9), PROP_DEFAULT) == 0);
    CHECK(is_int(fjs_get_value(vm, arr, fjs_key_from_index(vm, 2)), 2));

    /* a very sparse array uses dictionary elements */
    CHECK(fjs_set_value(vm, arr, fjs_key_from_index(vm, 1000000), mk_tag(1000000)) == FJS_OK);
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 1000001);
    CHECK(FJS_EL_IS_DICT(FJS_OBJ(arr)->elements));
    CHECK(is_tag(fjs_get_value(vm, arr, fjs_key_from_index(vm, 1000000)), 1000000));
    CHECK(is_int(fjs_get_value(vm, arr, fjs_key_from_index(vm, 1)), 1));
    CHECK(JS_IS_UNDEF(fjs_get_value(vm, arr, fjs_key_from_index(vm, 500000))));
    CHECK(fjs_has_value(vm, arr, fjs_key_from_index(vm, 500000)) == 0);
    CHECK(fjs_delete_value(vm, arr, fjs_key_from_index(vm, 1000000), 1) == 1);
    CHECK(fjs_array_get_length(FJS_OBJ(arr)) == 1000001);
    CHECK(fjs_has_value(vm, arr, fjs_key_from_index(vm, 1000000)) == 0);

    /* own keys: indices ascending, then strings in creation order */
    CHECK(fjs_object_define_data(vm, FJS_OBJ(arr), kn, mk_int(1), PROP_DEFAULT) == FJS_OK);
    CHECK(fjs_object_own_keys(vm, FJS_OBJ(arr), &list) == FJS_OK);
    CHECK(list.count == 4);
    CHECK(list.count == 4 && fjs_key_index(vm, list.keys[0]) == 0 && fjs_key_index(vm, list.keys[1]) == 1
          && fjs_key_index(vm, list.keys[2]) == 2 && list.keys[3] == kn);
    fjs_key_list_free(&list);

    /* a frozen array rejects element writes and deletions */
    arr = fjs_array_new(vm, 2, 0);
    CHECK(fjs_object_array_append(vm, FJS_OBJ(arr), mk_tag(1)) == 1);
    CHECK(fjs_object_array_append(vm, FJS_OBJ(arr), mk_tag(2)) == 1);
    fjs_prop_desc_clear(&desc);
    desc.has_writable = 1;
    desc.has_configurable = 1;
    CHECK(fjs_object_define_own(vm, FJS_OBJ(arr), klen, &desc) == 1);
    CHECK(fjs_object_prevent_extensions(vm, FJS_OBJ(arr)) == 1);
    CHECK(fjs_test_integrity_level(vm, FJS_OBJ(arr), 1) == 1);
    CHECK(fjs_set_value(vm, arr, fjs_key_from_index(vm, 0), mk_int(0)) == FJS_OK);
    CHECK(is_tag(fjs_get_value(vm, arr, fjs_key_from_index(vm, 0)), 1));
    CHECK(fjs_delete_value(vm, arr, fjs_key_from_index(vm, 0), 1) == 0);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(arr), fjs_key_from_index(vm, 2), mk_int(2), PROP_DEFAULT) == 0);

    /* indexed properties on ordinary objects */
    o = fjs_object_new(vm, vm->intr.object_prototype);
    CHECK(fjs_object_set_element(vm, FJS_OBJ(o), 3, mk_tag(3)) == FJS_OK);
    CHECK(fjs_object_has_element(FJS_OBJ(o), 3) == 1);
    CHECK(fjs_object_has_element(FJS_OBJ(o), 2) == 0);
    CHECK(fjs_object_get_own(vm, FJS_OBJ(o), fjs_key_from_index(vm, 3), &desc) == 1);
    CHECK(is_tag(desc.value, 3) && desc.writable && desc.enumerable && desc.configurable);
    CHECK(fjs_has_value(vm, o, fjs_key_from_cstr(vm, "length")) == 0);
    CHECK(fjs_object_delete_element(vm, FJS_OBJ(o), 3) == 1);
    CHECK(fjs_object_has_element(FJS_OBJ(o), 3) == 0);
    /* index keys equal their canonical strings: 4294967295 is not an index */
    CHECK(fjs_key_from_index(vm, 3) == fjs_key_from_cstr(vm, "3"));
    CHECK(fjs_key_index(vm, fjs_key_from_cstr(vm, "4294967295")) == FJS_KEY_NOT_INDEX);
    CHECK(fjs_key_index(vm, fjs_key_from_cstr(vm, "01")) == FJS_KEY_NOT_INDEX);
    CHECK(fjs_key_index(vm, fjs_key_from_cstr(vm, "4294967294")) == 4294967294u);
    FJS_HANDLE_SCOPE_END(vm);
}

/* ---- string exotic objects, symbols, functions ---- */

static void test_strings_symbols_functions(void) {
    FjsVM *vm = tvm;
    JSValue sobj = JS_UNDEF, str = JS_UNDEF, v = JS_UNDEF, sym = JS_UNDEF, fn = JS_UNDEF;
    JSValue args[2];
    FjsPropDesc desc;
    FjsKeyList list = {0, 0, 0};
    u32 ksym, k0 = fjs_key_from_index(vm, 0), kx = fjs_key_from_cstr(vm, "x");
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &sobj);
    FJS_HANDLE(vm, &str);
    FJS_HANDLE(vm, &v);
    FJS_HANDLE(vm, &sym);
    FJS_HANDLE(vm, &fn);

    str = fjs_string_from_ascii(vm, "abc", 3);
    sobj = fjs_string_object_new(vm, str);
    CHECK(JS_IS_OBJECT(sobj));
    v = fjs_get_value(vm, sobj, k0);
    CHECK(is_str(v, "a"));
    v = fjs_get_value(vm, sobj, fjs_key_from_index(vm, 2));
    CHECK(is_str(v, "c"));
    v = fjs_get_value(vm, sobj, fjs_key_from_index(vm, 3));
    CHECK(JS_IS_UNDEF(v));
    CHECK(fjs_has_value(vm, sobj, fjs_key_from_index(vm, 3)) == 0);
    CHECK(fjs_object_get_own(vm, FJS_OBJ(sobj), fjs_key_from_index(vm, 1), &desc) == 1);
    CHECK(is_str(desc.value, "b") && desc.enumerable && !desc.writable && !desc.configurable);
    v = fjs_get_value(vm, sobj, vm->wk[FJS_WK_length]);
    CHECK(is_int(v, 3));
    /* virtual characters cannot be redefined, but other properties can */
    fjs_prop_desc_clear(&desc);
    desc.has_value = 1;
    desc.value = mk_int(1);
    CHECK(fjs_object_define_own(vm, FJS_OBJ(sobj), k0, &desc) == 0);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(sobj), kx, mk_int(7), PROP_DEFAULT) == FJS_OK);
    CHECK(is_int(fjs_get_value(vm, sobj, kx), 7));
    CHECK(fjs_delete_value(vm, sobj, k0, 1) == 0);

    /* symbols: own keys list strings first, then symbols */
    sym = fjs_symbol_new(vm, "tag", 0);
    CHECK(JS_IS_SYMBOL(sym));
    ksym = fjs_key_from_symbol(vm, (FjsSymbol *)JS_PTR(sym));
    CHECK(fjs_key_is_symbol(vm, ksym));
    CHECK(fjs_key_from_value(vm, sym) == ksym);
    CHECK(fjs_object_define_data(vm, FJS_OBJ(sobj), ksym, mk_int(9), PROP_DEFAULT) == FJS_OK);
    CHECK(is_int(fjs_get_value(vm, sobj, ksym), 9));
    CHECK(fjs_has_value(vm, sobj, ksym) == 1);
    CHECK(fjs_object_own_keys(vm, FJS_OBJ(sobj), &list) == FJS_OK);
    CHECK(list.count == 3);
    CHECK(list.count == 3 && list.keys[0] == vm->wk[FJS_WK_length] && list.keys[1] == kx && list.keys[2] == ksym);
    fjs_key_list_free(&list);
    /* a second symbol with the same description is a different key */
    v = fjs_symbol_new(vm, "tag", 0);
    CHECK(fjs_key_from_value(vm, v) != ksym);
    CHECK(is_int(fjs_get_value(vm, sobj, ksym), 9));

    /* functions: name, length, calls through the generic entry point */
    fn = fjs_function_new_native(vm, bi_add, "add", 2);
    CHECK(fjs_is_callable(fn) && fjs_is_constructor(fn));
    v = fjs_get_value(vm, fn, vm->wk[FJS_WK_name]);
    CHECK(is_str(v, "add"));
    v = fjs_get_value(vm, fn, vm->wk[FJS_WK_length]);
    CHECK(is_int(v, 2));
    args[0] = mk_int(3);
    args[1] = fjs_box_double(4.5);
    v = fjs_callv(vm, fn, JS_UNDEF, 2, args);
    CHECK(is_int(v, 7));
    /* fewer arguments: undefined converts to NaN -> 0 */
    v = fjs_callv(vm, fn, JS_UNDEF, 0, 0);
    CHECK(is_int(v, 0));
    /* calling a non-function throws */
    v = fjs_callv(vm, JS_UNDEF, JS_UNDEF, 0, 0);
    CHECK(v == JS_EXC && fjs_vm_has_exception(vm) == 1);
    v = fjs_get_value(vm, vm->pending_exception, fjs_key_from_cstr(vm, "name"));
    CHECK(is_str(v, "TypeError"));
    CHECK(JS_IS_STRING(fjs_get_value(vm, vm->pending_exception, fjs_key_from_cstr(vm, "message"))));
    fjs_vm_clear_exception(vm);
    /* a bound function prepends its bound arguments */
    args[0] = mk_int(100);
    v = fjs_function_new_bound(vm, fn, JS_UNDEF, 1, args);
    CHECK(JS_IS_OBJECT(v) && fjs_is_callable(v));
    args[0] = mk_int(20);
    v = fjs_callv(vm, v, JS_UNDEF, 1, args);
    CHECK(is_int(v, 120));
    FJS_HANDLE_SCOPE_END(vm);
}

/* ---- errors ---- */

static void test_errors(void) {
    FjsVM *vm = tvm;
    JSValue err = JS_UNDEF, v = JS_UNDEF, ctor = JS_UNDEF;
    char *text;
    u32 len;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &err);
    FJS_HANDLE(vm, &v);
    FJS_HANDLE(vm, &ctor);

    CHECK(fjs_throw_type_error(vm, "boom") == FJS_EXCEPTION);
    CHECK(fjs_vm_has_exception(vm) == 1);
    err = vm->pending_exception;
    CHECK(JS_IS_OBJECT(err) && fjs_is_error_object(err));
    CHECK(FJS_OBJ(err)->proto == vm->intr.error_prototypes[FJS_ERR_TYPE]);
    v = fjs_get_value(vm, err, vm->wk[FJS_WK_name]);
    CHECK(is_str(v, "TypeError"));
    v = fjs_get_value(vm, err, vm->wk[FJS_WK_message]);
    CHECK(is_str(v, "boom"));
    /* the prototype is TypeError.prototype, whose prototype is Error.prototype */
    CHECK(FJS_OBJ(err)->proto == vm->intr.error_prototypes[FJS_ERR_TYPE]);
    CHECK(vm->intr.error_prototypes[FJS_ERR_TYPE]->proto == vm->intr.error_prototypes[FJS_ERR_ERROR]);
    CHECK(vm->intr.error_prototypes[FJS_ERR_ERROR]->proto == vm->intr.object_prototype);
    /* instance-like check through the prototype chain */
    ctor = JS_BOX_PTR(vm->intr.error_functions[FJS_ERR_ERROR]);
    {
        int inst = 0;
        CHECK(fjs_instanceof_operator(vm, err, ctor, &inst) == FJS_OK && inst == 1);
    }
    /* stack text starts with "TypeError: boom" */
    v = fjs_get_value(vm, err, vm->wk[FJS_WK_stack]);
    CHECK(JS_IS_STRING(v));
    text = fjs_string_to_ascii_alloc(vm, v, &len);
    CHECK(text != 0 && strncmp(text, "TypeError: boom", 15) == 0);
    fjs_pal_free(text);
    /* now cached as an own property */
    CHECK(fjs_object_get_own_data(FJS_OBJ(err), vm->wk[FJS_WK_stack], &v) == 1);
    fjs_vm_clear_exception(vm);
    CHECK(fjs_vm_has_exception(vm) == 0);

    /* throw an arbitrary value */
    CHECK(fjs_throw_value(vm, mk_int(5)) == FJS_EXCEPTION);
    CHECK(vm->pending_exception == mk_int(5));
    fjs_vm_clear_exception(vm);

    /* constructing through the global constructors */
    ctor = fjs_get_value(vm, JS_BOX_PTR(vm->global_object), fjs_key_from_cstr(vm, "RangeError"));
    CHECK(JS_IS_OBJECT(ctor));
    err = fjs_callv(vm, ctor, JS_UNDEF, 0, 0);
    CHECK(JS_IS_OBJECT(err) && FJS_OBJ(err)->proto == vm->intr.error_prototypes[FJS_ERR_RANGE]);
    v = fjs_get_value(vm, err, vm->wk[FJS_WK_message]);
    CHECK(JS_IS_UNDEF(v));
    v = fjs_get_value(vm, err, vm->wk[FJS_WK_name]);
    CHECK(is_str(v, "RangeError"));
    v = fjs_call_method(vm, err, fjs_key_from_cstr(vm, "toString"), 0, 0);
    CHECK(is_str(v, "RangeError"));
    FJS_HANDLE_SCOPE_END(vm);
}

static void run_all(void) {
    test_plain_objects();
    test_shapes();
    test_accessors();
    test_arrays();
    test_strings_symbols_functions();
    test_errors();
}

int fjs_test_object(void) {
    FjsVM *vm = fjs_vm_create(FJS_BACKEND_INTERP, 0);
    int ok;
    if (vm == 0) {
        CHECK(vm != 0);
        return 1;
    }
    tvm = vm;
    CHECK(vm->global_object != 0 && vm->intr.object_prototype != 0);
    ok = fjs_test_failures;
    run_all();
    /* the same tests again with a collection after every allocation */
    printf("object: stress pass\n");
    vm->stress_every_n = 1;
    run_all();
    vm->stress_every_n = 0;
    fjs_vm_destroy(vm);
    tvm = 0;
    return fjs_test_failures == ok ? 0 : 1;
}
