/* Objects: allocation, named properties and the ordinary internal methods.
 *
 * Every object has a shape describing its named properties and a slot array
 * holding the values (inline for small objects). Objects that delete
 * properties or grow beyond FJS_DICT_THRESHOLD entries switch to dictionary
 * mode: a unique shape plus an open-addressing FjsDict.
 *
 * The ordinary algorithms ( OrdinaryGet, OrdinarySet, OrdinaryDefineOwnProperty,
 * OrdinaryHasProperty, OrdinaryDelete, OrdinaryOwnPropertyKeys ) run against
 * an FjsExoticOps table, so exotic objects only override the pieces they
 * change and still get the correct prototype-chain behaviour.
 */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

#define FJS_DICT_THRESHOLD 64
#define FJS_INLINE_DEFAULT 6

/* ---- allocation ---- */

FjsObject *fjs_object_alloc(FjsVM *vm, int type, u32 header_size, u32 inline_slots, FjsObject *proto) {
    FjsObject *obj = (FjsObject *)fjs_gc_alloc(vm, type, header_size + inline_slots * (u32)sizeof(JSValue));
    if (obj == 0) {
        fjs_vm_raise_oom(vm);
        return 0;
    }
    obj->cell.hdr_size = (u16)header_size;
    obj->slots = FJS_INLINE_SLOTS(obj);
    obj->slot_capacity = inline_slots;
    obj->proto = proto;
    obj->flags = OBJ_EXTENSIBLE;
    {
        u32 i;
        for (i = 0; i < inline_slots; i++) {
            obj->slots[i] = JS_UNDEF;
        }
    }
    /* the empty shape is shared through the VM so transitions cache on it */
    obj->shape = vm->empty_shape;
    if (obj->shape == 0) {
        obj->shape = fjs_shape_new_empty(vm);
        if (obj->shape == 0) {
            return 0;
        }
    }
    fjs_shape_retain(obj->shape);
    if (vm->gc_state == GC_MARKING) {
        fjs_gc_mark_cell(vm, proto);
    }
    return obj;
}

JSValue fjs_object_new_inline(FjsVM *vm, FjsObject *proto, u32 inline_slots) {
    FjsObject *obj = fjs_object_alloc(vm, FJS_T_OBJECT, (u32)sizeof(FjsObject), inline_slots, proto);
    return obj ? JS_BOX_PTR(obj) : JS_EMPTY;
}

JSValue fjs_object_new(FjsVM *vm, FjsObject *proto) {
    return fjs_object_new_inline(vm, proto, FJS_INLINE_DEFAULT);
}

int fjs_object_grow_slots(FjsVM *vm, FjsObject *obj, u32 needed) {
    u32 ncap = obj->slot_capacity ? obj->slot_capacity * 2 : 4;
    JSValue *ns;
    u32 i;
    while (ncap < needed) {
        ncap *= 2;
    }
    ns = (JSValue *)fjs_pal_alloc((unsigned long)ncap * sizeof(JSValue));
    if (ns == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    if (obj->slot_capacity) {
        memcpy(ns, obj->slots, (size_t)obj->slot_capacity * sizeof(JSValue));
    }
    for (i = obj->slot_capacity; i < ncap; i++) {
        ns[i] = JS_UNDEF;
    }
    if (!FJS_HAS_INLINE(obj)) {
        fjs_pal_free(obj->slots);
    }
    obj->slots = ns;
    obj->slot_capacity = ncap;
    return FJS_OK;
}

void fjs_object_set_shape(FjsVM *vm, FjsObject *obj, FjsShape *shape) {
    FjsShape *old = obj->shape;
    obj->shape = shape;
    fjs_shape_release(vm, old);
}

void fjs_object_bump_epoch(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    if (obj->shape) {
        obj->shape->epoch++;
    }
}

/* ---- own named properties ---- */

static int dict_find(FjsDict *dict, u32 key, u32 *out_index) {
    u32 mask = dict->capacity - 1;
    u32 h = (key * 2654435761u) & mask;
    while (dict->keys[h] != 0) {
        if (dict->keys[h] == key) {
            *out_index = h;
            return 1;
        }
        h = (h + 1) & mask;
    }
    return 0;
}

static FjsDict *dict_new(FjsVM *vm, u32 capacity) {
    FjsDict *d = (FjsDict *)fjs_gc_alloc(vm, FJS_T_DICT, (u32)sizeof(FjsDict));
    if (d == 0) {
        return 0;
    }
    d->keys = (u32 *)fjs_pal_alloc(capacity * sizeof(u32));
    d->values = (JSValue *)fjs_pal_alloc(capacity * sizeof(JSValue));
    d->attrs = (u8 *)fjs_pal_alloc(capacity);
    if (d->keys == 0 || d->values == 0 || d->attrs == 0) {
        fjs_pal_free(d->keys);
        fjs_pal_free(d->values);
        fjs_pal_free(d->attrs);
        d->keys = 0;
        d->values = 0;
        d->attrs = 0;
        d->cell.type = FJS_T_FREE;
        d->cell.gc &= (u8)~FJS_GC_ALLOCATED;
        return 0;
    }
    memset(d->keys, 0, capacity * sizeof(u32));
    memset(d->attrs, 0, capacity);
    d->order = 0;
    d->capacity = capacity;
    {
        u32 i;
        for (i = 0; i < capacity; i++) {
            d->values[i] = JS_UNDEF;
        }
    }
    return d;
}

static int dict_grow(FjsVM *vm, FjsObject *obj) {
    FjsDict *old = obj->dict;
    FjsDict *nd = dict_new(vm, old->capacity * 2);
    u32 i;
    if (nd == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    for (i = 0; i < old->capacity; i++) {
        if (old->keys[i] != 0) {
            u32 h = (old->keys[i] * 2654435761u) & (nd->capacity - 1);
            while (nd->keys[h]) h = (h + 1) & (nd->capacity - 1);
            nd->keys[h] = old->keys[i];
            nd->values[h] = old->values[i];
            nd->attrs[h] = old->attrs[i];
            nd->count++;
        }
    }
    nd->order = old->order;
    nd->order_count = old->order_count;
    nd->order_capacity = old->order_capacity;
    old->order = 0;
    fjs_gc_store_cell(vm, &obj->cell, (void **)&obj->dict, (FjsCell *)nd);
    return FJS_OK;
}

/* Moves every named property into a dictionary with a unique shape. */
int fjs_object_to_dictionary(FjsVM *vm, FjsObject *obj) {
    FjsDict *d;
    u32 n = obj->shape->prop_count;
    u32 i;
    if (obj->flags & OBJ_DICTIONARY) {
        return FJS_OK;
    }
    d = dict_new(vm, n < 8 ? 8 : fjs_round_up_pow2(n * 2));
    if (d == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    for (i = 0; i < n; i++) {
        FjsShapeProp *p = &obj->shape->props[i];
        u32 h = (p->key * 2654435761u) & (d->capacity - 1);
        while (d->keys[h]) h = (h + 1) & (d->capacity - 1);
        d->keys[h] = p->key;
        d->values[h] = obj->slots[p->slot];
        d->attrs[h] = (u8)(p->attrs | (p->kind ? PROP_ACCESSOR : 0));
        d->count++;
    }
    d->order = (u32 *)fjs_pal_alloc(n * sizeof(u32) + 8);
    if (d->order == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    for (i = 0; i < n; i++) {
        d->order[i] = obj->shape->props[i].key;
    }
    d->order_count = n;
    d->order_capacity = n + 1;
    {
        FjsShape *unique = fjs_shape_new_unique(vm);
        if (unique == 0) {
            fjs_vm_raise_oom(vm);
            return FJS_EXCEPTION;
        }
        obj->flags |= OBJ_DICTIONARY;
        fjs_object_set_shape(vm, obj, unique);
    }
    fjs_gc_store_cell(vm, &obj->cell, (void **)&obj->dict, (FjsCell *)d);
    return FJS_OK;
}

int fjs_object_find_own(FjsObject *obj, u32 key, FjsPropSlot *out) {
    if (obj->flags & OBJ_DICTIONARY) {
        u32 index;
        if (obj->dict && dict_find(obj->dict, key, &index)) {
            out->kind = (u8)((obj->dict->attrs[index] & PROP_ACCESSOR) ? 1 : 0);
            out->attrs = (u8)(obj->dict->attrs[index] & ~PROP_ACCESSOR);
            out->index = index;
            return 1;
        }
        return 0;
    } else {
        int i = fjs_shape_find(obj->shape, key);
        if (i >= 0) {
            out->kind = obj->shape->props[i].kind;
            out->attrs = obj->shape->props[i].attrs;
            out->index = (u32)i;
            return 1;
        }
        return 0;
    }
}

/* The value stored for an own property: a JSValue for data, a boxed
 * FjsAccessor for accessors. */
static JSValue *own_slot_value(FjsObject *obj, FjsPropSlot *loc) {
    if (obj->flags & OBJ_DICTIONARY) {
        return &obj->dict->values[loc->index];
    }
    return &obj->slots[obj->shape->props[loc->index].slot];
}

int fjs_object_find_data_slot(FjsObject *obj, u32 key, u32 *slot) {
    FjsPropSlot loc;
    if (obj->flags & OBJ_DICTIONARY) {
        return 0;
    }
    if (!fjs_object_find_own(obj, key, &loc) || loc.kind != 0) {
        return 0;
    }
    *slot = obj->shape->props[loc.index].slot;
    return 1;
}

int fjs_object_get_own_data(FjsObject *obj, u32 key, JSValue *out) {
    FjsPropSlot loc;
    if (!fjs_object_find_own(obj, key, &loc) || loc.kind != 0) {
        return 0;
    }
    *out = *own_slot_value(obj, &loc);
    return 1;
}

JSValue fjs_object_get_slot(FjsObject *obj, u32 slot) {
    return obj->slots[slot];
}

void fjs_object_set_slot(FjsVM *vm, FjsObject *obj, u32 slot, JSValue value) {
    fjs_gc_store(vm, &obj->cell, &obj->slots[slot], value);
}

int fjs_object_store_data(FjsVM *vm, FjsObject *obj, u32 key, JSValue value) {
    FjsPropSlot loc;
    if (!fjs_object_find_own(obj, key, &loc) || loc.kind != 0) {
        return 0;
    }
    fjs_gc_store(vm, &obj->cell, own_slot_value(obj, &loc), value);
    return 1;
}

int fjs_object_dict_add(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, u8 attrs, u8 kind) {
    FjsDict *d = obj->dict;
    u32 h;
    if (d == 0) {
        d = dict_new(vm, 8);
        if (d == 0) {
            fjs_vm_raise_oom(vm);
            return FJS_EXCEPTION;
        }
        fjs_gc_store_cell(vm, &obj->cell, (void **)&obj->dict, (FjsCell *)d);
    }
    if ((d->count + 1) * 4 > d->capacity * 3) {
        if (dict_grow(vm, obj) != FJS_OK) {
            return FJS_EXCEPTION;
        }
        d = obj->dict;
    }
    h = (key * 2654435761u) & (d->capacity - 1);
    while (d->keys[h]) {
        if (d->keys[h] == key) {
            break;
        }
        h = (h + 1) & (d->capacity - 1);
    }
    if (d->keys[h] == 0) {
        d->count++;
        d->keys[h] = key;
        if (d->order_count >= d->order_capacity) {
            u32 ncap = d->order_capacity ? d->order_capacity * 2 : 8;
            u32 *no = (u32 *)fjs_pal_realloc(d->order, ncap * sizeof(u32));
            if (no == 0) {
                fjs_vm_raise_oom(vm);
                return FJS_EXCEPTION;
            }
            d->order = no;
            d->order_capacity = ncap;
        }
        d->order[d->order_count++] = key;
    }
    d->attrs[h] = (u8)(attrs | (kind ? PROP_ACCESSOR : 0));
    fjs_gc_store(vm, &d->cell, &d->values[h], value);
    return FJS_OK;
}

/* Removes a named property from a dictionary object. Uses backward-shift
 * deletion so probe chains stay unbroken, and keeps creation order by
 * tombstoning the key in the order list. */
static void dict_remove(FjsDict *d, u32 index) {
    u32 mask = d->capacity - 1;
    u32 key_removed = d->keys[index];
    u32 hole = index;
    u32 j = index;
    u32 n;
    d->keys[hole] = 0;
    d->values[hole] = JS_UNDEF;
    d->attrs[hole] = 0;
    d->count--;
    for (;;) {
        u32 home;
        int move;
        j = (j + 1) & mask;
        if (d->keys[j] == 0) {
            break;
        }
        home = (d->keys[j] * 2654435761u) & mask;
        /* the entry at j may move into the hole when its home bucket lies
         * outside the cyclic interval (hole, j] */
        if (hole <= j) {
            move = (home <= hole) || (home > j);
        } else {
            move = (home <= hole) && (home > j);
        }
        if (!move) {
            continue;
        }
        d->keys[hole] = d->keys[j];
        d->values[hole] = d->values[j];
        d->attrs[hole] = d->attrs[j];
        d->keys[j] = 0;
        d->values[j] = JS_UNDEF;
        d->attrs[j] = 0;
        hole = j;
    }
    for (n = 0; n < d->order_count; n++) {
        if (d->order[n] == key_removed) {
            d->order[n] = 0;
        }
    }
}

/* ---- key lists ---- */

int fjs_key_list_push(FjsVM *vm, FjsKeyList *list, u32 key) {
    if (list->count >= list->capacity) {
        u32 ncap = list->capacity ? list->capacity * 2 : 16;
        u32 *nk = (u32 *)fjs_pal_realloc(list->keys, (unsigned long)ncap * sizeof(u32));
        if (nk == 0) {
            fjs_vm_raise_oom(vm);
            return FJS_EXCEPTION;
        }
        list->keys = nk;
        list->capacity = ncap;
    }
    list->keys[list->count++] = key;
    return FJS_OK;
}

void fjs_key_list_free(FjsKeyList *list) {
    fjs_pal_free(list->keys);
    list->keys = 0;
    list->count = 0;
    list->capacity = 0;
}

/* ---- descriptors ---- */

void fjs_prop_desc_clear(FjsPropDesc *d) {
    memset(d, 0, sizeof *d);
    d->value = JS_UNDEF;
    d->getter = JS_UNDEF;
    d->setter = JS_UNDEF;
}

/* Object.is */
static int same_value(JSValue a, JSValue b) {
    if (JS_IS_NUM(a) && JS_IS_NUM(b)) {
        if (JS_IS_DBL(a) || JS_IS_DBL(b)) {
            double x = fjs_unbox_double(a), y = fjs_unbox_double(b);
            if (x != y) {
                /* NaN vs NaN is equal, +0 vs -0 is not */
                return (x != x) && (y != y);
            }
            return 1.0 / x == 1.0 / y;
        }
        return a == b;
    }
    if (JS_IS_BIGINT(a) || JS_IS_BIGINT(b)) {
        return fjs_bigint_equals(a, b) && JS_IS_BIGINT(b);
    }
    return a == b;
}

static int desc_has_fields(const FjsPropDesc *d) {
    return d->has_value || d->has_get || d->has_set || d->has_writable || d->has_enumerable || d->has_configurable;
}

static int fill_flag(FjsVM *vm, FjsObject *obj, u32 key, JSValue *out, int *has) {
    JSValue v = fjs_get_value(vm, JS_BOX_PTR(obj), key);
    if (v == JS_EXC) {
        return FJS_EXCEPTION;
    }
    *out = v;
    *has = fjs_to_boolean(v);
    return FJS_OK;
}

int fjs_desc_from_object(FjsVM *vm, JSValue desc_obj, FjsPropDesc *desc) {
    FjsObject *obj;
    fjs_prop_desc_clear(desc);
    if (!JS_IS_OBJECT(desc_obj)) {
        return fjs_throw_type_error(vm, "Property description must be an object");
    }
    obj = FJS_OBJ(desc_obj);
    if (fjs_has_value(vm, desc_obj, vm->wk[FJS_WK_enumerable]) == 1) {
        int b = 0;
        JSValue tmp;
        if (fill_flag(vm, obj, vm->wk[FJS_WK_enumerable], &tmp, &b) != FJS_OK) return FJS_EXCEPTION;
        desc->enumerable = (u8)b;
        desc->has_enumerable = 1;
    }
    if (fjs_has_value(vm, desc_obj, vm->wk[FJS_WK_configurable]) == 1) {
        int b = 0;
        JSValue tmp;
        if (fill_flag(vm, obj, vm->wk[FJS_WK_configurable], &tmp, &b) != FJS_OK) return FJS_EXCEPTION;
        desc->configurable = (u8)b;
        desc->has_configurable = 1;
    }
    if (fjs_has_value(vm, desc_obj, vm->wk[FJS_WK_value]) == 1) {
        JSValue v = fjs_get_value(vm, desc_obj, vm->wk[FJS_WK_value]);
        if (v == JS_EXC) return FJS_EXCEPTION;
        desc->value = v;
        desc->has_value = 1;
    }
    if (fjs_has_value(vm, desc_obj, vm->wk[FJS_WK_writable]) == 1) {
        int b = 0;
        JSValue tmp;
        if (fill_flag(vm, obj, vm->wk[FJS_WK_writable], &tmp, &b) != FJS_OK) return FJS_EXCEPTION;
        desc->writable = (u8)b;
        desc->has_writable = 1;
    }
    if (fjs_has_value(vm, desc_obj, vm->wk[FJS_WK_get]) == 1) {
        JSValue v = fjs_get_value(vm, desc_obj, vm->wk[FJS_WK_get]);
        if (v == JS_EXC) return FJS_EXCEPTION;
        desc->getter = v;
        desc->has_get = 1;
    }
    if (fjs_has_value(vm, desc_obj, vm->wk[FJS_WK_set]) == 1) {
        JSValue v = fjs_get_value(vm, desc_obj, vm->wk[FJS_WK_set]);
        if (v == JS_EXC) return FJS_EXCEPTION;
        desc->setter = v;
        desc->has_set = 1;
    }
    if (desc->has_get || desc->has_set) {
        desc->is_accessor = 1;
        if ((desc->has_get && desc->getter != JS_UNDEF && !fjs_is_callable(desc->getter))
            || (desc->has_set && desc->setter != JS_UNDEF && !fjs_is_callable(desc->setter))) {
            return fjs_throw_type_error(vm, "Getter must be a function");
        }
    }
    desc->is_generic = (u8)!desc_has_fields(desc);
    return FJS_OK;
}

JSValue fjs_desc_to_object(FjsVM *vm, const FjsPropDesc *d) {
    JSValue obj = fjs_object_new(vm, vm->intr.object_prototype);
    FjsObject *o;
    if (obj == JS_EMPTY) {
        return JS_EXC;
    }
    o = FJS_OBJ(obj);
    if (d->is_accessor) {
        if (d->has_get && fjs_object_put(vm, o, vm->wk[FJS_WK_get], d->getter) != FJS_OK) return JS_EXC;
        if (d->has_set && fjs_object_put(vm, o, vm->wk[FJS_WK_set], d->setter) != FJS_OK) return JS_EXC;
    } else {
        if (d->has_value && fjs_object_put(vm, o, vm->wk[FJS_WK_value], d->value) != FJS_OK) return JS_EXC;
        if (d->has_writable && fjs_object_put(vm, o, vm->wk[FJS_WK_writable], d->writable ? JS_TRUE : JS_FALSE) != FJS_OK) return JS_EXC;
    }
    if (d->has_enumerable && fjs_object_put(vm, o, vm->wk[FJS_WK_enumerable], d->enumerable ? JS_TRUE : JS_FALSE) != FJS_OK) return JS_EXC;
    if (d->has_configurable && fjs_object_put(vm, o, vm->wk[FJS_WK_configurable], d->configurable ? JS_TRUE : JS_FALSE) != FJS_OK) return JS_EXC;
    return obj;
}

/* Validation half of ValidateAndApplyPropertyDescriptor for an existing
 * property. Returns 0 when the update must be refused. */
static int desc_compatible(const FjsPropDesc *desc, const FjsPropDesc *current) {
    if (!desc_has_fields(desc)) {
        return 1;
    }
    if (!current->configurable) {
        if (desc->has_configurable && desc->configurable) return 0;
        if (desc->has_enumerable && desc->enumerable != current->enumerable) return 0;
    }
    if (desc->is_generic) {
        return 1;
    }
    if (desc->is_accessor != current->is_accessor) {
        if (!current->configurable) return 0;
        return 1;
    }
    if (desc->is_accessor) {
        if (!current->configurable) {
            if (desc->has_get && !same_value(desc->getter, current->getter)) return 0;
            if (desc->has_set && !same_value(desc->setter, current->setter)) return 0;
        }
        return 1;
    }
    if (!current->configurable && !current->writable) {
        if (desc->has_writable && desc->writable) return 0;
        if (desc->has_value && !same_value(desc->value, current->value)) return 0;
    }
    return 1;
}

void fjs_desc_fill(FjsPropDesc *desc, JSValue stored, u8 attrs, u8 kind) {
    fjs_prop_desc_clear(desc);
    desc->has_enumerable = 1;
    desc->has_configurable = 1;
    desc->enumerable = (u8)((attrs & PROP_ENUMERABLE) != 0);
    desc->configurable = (u8)((attrs & PROP_CONFIGURABLE) != 0);
    if (kind) {
        FjsAccessor *acc = (FjsAccessor *)JS_PTR(stored);
        desc->is_accessor = 1;
        desc->has_get = 1;
        desc->has_set = 1;
        desc->getter = acc->getter;
        desc->setter = acc->setter;
    } else {
        desc->has_value = 1;
        desc->has_writable = 1;
        desc->writable = (u8)((attrs & PROP_WRITABLE) != 0);
        desc->value = stored;
    }
}

int fjs_desc_is_compatible(const FjsPropDesc *desc, const FjsPropDesc *current) {
    return desc_compatible(desc, current);
}

/* Apply half for named properties of ordinary objects. */
static int apply_named(FjsVM *vm, FjsObject *obj, u32 key, const FjsPropDesc *desc, int exists) {
    u8 attrs = 0;
    if (exists) {
        FjsPropSlot loc;
        JSValue old;
        u8 kind;
        fjs_object_find_own(obj, key, &loc);
        old = *own_slot_value(obj, &loc);
        kind = loc.kind;
        attrs = loc.attrs;
        if (desc->has_enumerable) attrs = (u8)((attrs & ~PROP_ENUMERABLE) | (desc->enumerable ? PROP_ENUMERABLE : 0));
        if (desc->has_configurable) attrs = (u8)((attrs & ~PROP_CONFIGURABLE) | (desc->configurable ? PROP_CONFIGURABLE : 0));
        if (desc->is_generic) {
            if (attrs != loc.attrs) {
                FjsShape *ns;
                if (obj->flags & OBJ_DICTIONARY) {
                    obj->dict->attrs[loc.index] = (u8)(attrs | (kind ? PROP_ACCESSOR : 0));
                } else {
                    ns = fjs_shape_with_attrs(vm, obj->shape, loc.index, attrs, kind);
                    if (ns == 0) return FJS_EXCEPTION;
                    fjs_object_set_shape(vm, obj, ns);
                }
            }
            return FJS_OK;
        }
        if (desc->is_accessor) {
            JSValue getter = JS_UNDEF, setter = JS_UNDEF;
            if (kind == 1) {
                FjsAccessor *acc = (FjsAccessor *)JS_PTR(old);
                getter = acc->getter;
                setter = acc->setter;
            }
            if (desc->has_get) getter = desc->getter;
            if (desc->has_set) setter = desc->setter;
            attrs = (u8)(attrs & ~PROP_WRITABLE);
            return fjs_object_define_accessor(vm, obj, key, getter, setter, attrs);
        }
        /* data */
        attrs = (u8)(attrs & ~PROP_ACCESSOR);
        if (desc->has_writable) attrs = (u8)((attrs & ~PROP_WRITABLE) | (desc->writable ? PROP_WRITABLE : 0));
        else if (kind == 1) attrs |= PROP_WRITABLE;
        {
            JSValue value = desc->has_value ? desc->value : (kind == 1 ? JS_UNDEF : old);
            if (attrs != loc.attrs || kind != 0 || desc->has_value) {
                return fjs_object_define_slot(vm, obj, key, value, attrs, 0);
            }
            return FJS_OK;
        }
    }
    /* new property */
    if (desc->is_accessor) {
        attrs = (u8)((desc->has_enumerable && desc->enumerable ? PROP_ENUMERABLE : 0)
                   | (desc->has_configurable && desc->configurable ? PROP_CONFIGURABLE : 0));
        return fjs_object_define_accessor(vm, obj, key, desc->has_get ? desc->getter : JS_UNDEF,
                                          desc->has_set ? desc->setter : JS_UNDEF, attrs);
    }
    attrs = (u8)((desc->has_enumerable && desc->enumerable ? PROP_ENUMERABLE : 0)
               | (desc->has_configurable && desc->configurable ? PROP_CONFIGURABLE : 0)
               | (desc->has_writable && !desc->writable ? 0 : PROP_WRITABLE));
    return fjs_object_define_data(vm, obj, key, desc->has_value ? desc->value : JS_UNDEF, attrs);
}

static int validate_and_apply(FjsVM *vm, FjsObject *obj, u32 key, u32 index, FjsPropDesc *desc,
                              FjsPropDesc *current, int extensible) {
    if (current == 0) {
        if (!extensible) {
            return 0;
        }
    } else if (!desc_compatible(desc, current)) {
        return 0;
    }
    if (index != FJS_KEY_NOT_INDEX) {
        return fjs_elements_apply(vm, obj, index, desc, current != 0);
    }
    return apply_named(vm, obj, key, desc, current != 0) == FJS_OK;
}

int fjs_validate_and_apply(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc, FjsPropDesc *current, int extensible) {
    return validate_and_apply(vm, obj, key, fjs_key_index(vm, key), desc, current, extensible);
}

/* Ordinary [[DefineOwnProperty]] for an array index (or an ordinary object's
 * element) without a key; exotic objects fall back to the key-based path. */
int fjs_object_define_index(FjsVM *vm, FjsObject *obj, u32 index, FjsPropDesc *desc) {
    FjsPropDesc current;
    int has_current = 0;
    int extensible = (obj->flags & OBJ_EXTENSIBLE) != 0;
    int r;
    u32 len = 0;
    if (obj->cell.type == FJS_T_ARRAY) {
        len = ((FjsArray *)obj)->length;
    } else if (!fjs_object_is_ordinary(obj)) {
        return fjs_object_define_own(vm, obj, fjs_key_from_index(vm, index), desc);
    }
    if (index < len || obj->cell.type != FJS_T_ARRAY) {
        r = fjs_elements_get_own(vm, obj, index, &current);
        if (r == FJS_EXCEPTION) {
            return FJS_EXCEPTION;
        }
        has_current = r;
    }
    r = validate_and_apply(vm, obj, 0, index, desc, has_current ? &current : 0, extensible);
    if (r != 1) {
        return r;
    }
    if (obj->cell.type == FJS_T_ARRAY && index >= len) {
        ((FjsArray *)obj)->length = index + 1;
    }
    return 1;
}

int fjs_object_define_slot(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, u8 attrs, u8 kind) {
    FjsPropSlot loc;
    if (obj->flags & OBJ_DICTIONARY) {
        return fjs_object_dict_add(vm, obj, key, value, attrs, kind);
    }
    if (fjs_object_find_own(obj, key, &loc)) {
        JSValue *slot = own_slot_value(obj, &loc);
        if (loc.kind != kind || loc.attrs != attrs) {
            FjsShape *ns = fjs_shape_with_attrs(vm, obj->shape, loc.index, attrs, kind);
            if (ns == 0) {
                return FJS_EXCEPTION;
            }
            fjs_object_set_shape(vm, obj, ns);
        }
        fjs_gc_store(vm, &obj->cell, slot, value);
        return FJS_OK;
    }
    if (obj->shape->prop_count >= FJS_DICT_THRESHOLD) {
        if (fjs_object_to_dictionary(vm, obj) != FJS_OK) {
            return FJS_EXCEPTION;
        }
        return fjs_object_dict_add(vm, obj, key, value, attrs, kind);
    }
    {
        FjsShape *ns = fjs_shape_add(vm, obj->shape, key, attrs, kind);
        u32 index = obj->shape->prop_count;
        if (ns == 0) {
            return FJS_EXCEPTION;
        }
        if (index >= obj->slot_capacity) {
            if (fjs_object_grow_slots(vm, obj, index + 1) != FJS_OK) {
                fjs_shape_release(vm, ns);
                return FJS_EXCEPTION;
            }
        }
        fjs_object_set_shape(vm, obj, ns);
        fjs_gc_store(vm, &obj->cell, &obj->slots[index], value);
        return FJS_OK;
    }
}

int fjs_object_define_data(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, u8 attrs) {
    return fjs_object_define_slot(vm, obj, key, value, attrs, 0);
}

int fjs_object_define_accessor(FjsVM *vm, FjsObject *obj, u32 key, JSValue getter, JSValue setter, u8 attrs) {
    FjsAccessor *acc;
    FjsPropSlot loc;
    int r;
    if (!(obj->flags & OBJ_DICTIONARY) && fjs_object_find_own(obj, key, &loc) && loc.kind == 1 && loc.attrs == attrs) {
        acc = (FjsAccessor *)JS_PTR(*own_slot_value(obj, &loc));
        fjs_gc_store(vm, &acc->cell, &acc->getter, getter);
        fjs_gc_store(vm, &acc->cell, &acc->setter, setter);
        return FJS_OK;
    }
    FJS_HANDLE_SCOPE(vm);
    acc = (FjsAccessor *)fjs_gc_alloc(vm, FJS_T_ACCESSOR, (u32)sizeof(FjsAccessor));
    if (acc == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    FJS_HANDLE_CELL(vm, &acc);
    fjs_gc_store(vm, &acc->cell, &acc->getter, getter);
    fjs_gc_store(vm, &acc->cell, &acc->setter, setter);
    r = fjs_object_define_slot(vm, obj, key, JS_BOX_PTR(acc), attrs, 1);
    FJS_HANDLE_SCOPE_END(vm);
    return r;
}

int fjs_object_put_attrs(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, u8 attrs) {
    return fjs_object_define_data(vm, obj, key, value, attrs);
}

int fjs_object_put(FjsVM *vm, FjsObject *obj, u32 key, JSValue value) {
    return fjs_object_define_data(vm, obj, key, value, PROP_DEFAULT);
}

/* ---- ordinary internal methods ---- */

int fjs_ordinary_get_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    FjsPropSlot loc;
    u32 index = fjs_key_index(vm, key);
    if (index != FJS_KEY_NOT_INDEX) {
        return fjs_elements_get_own(vm, obj, index, desc);
    }
    if (!fjs_object_find_own(obj, key, &loc)) {
        return 0;
    }
    fjs_desc_fill(desc, *own_slot_value(obj, &loc), loc.attrs, loc.kind);
    return 1;
}

int fjs_ordinary_get_proto(FjsVM *vm, FjsObject *obj, JSValue *out) {
    (void)vm;
    *out = obj->proto ? JS_BOX_PTR(obj->proto) : JS_NULL;
    return FJS_OK;
}

int fjs_ordinary_is_extensible(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    return (obj->flags & OBJ_EXTENSIBLE) != 0;
}

int fjs_ordinary_prevent_extensions(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    obj->flags &= (u32)~OBJ_EXTENSIBLE;
    return 1;
}

/* OrdinaryGet: walks the prototype chain; every object on the chain answers
 * with its own [[GetPrototypeOf]]. */
int fjs_ordinary_get(FjsVM *vm, FjsObject *obj, u32 key, JSValue receiver, JSValue *out) {
    for (;;) {
        FjsPropDesc desc;
        int r = fjs_object_ops(obj)->get_own(vm, obj, key, &desc);
        if (r == FJS_EXCEPTION) {
            return FJS_EXCEPTION;
        }
        if (r) {
            if (!desc.is_accessor) {
                *out = desc.value;
                return FJS_OK;
            }
            if (desc.getter == JS_UNDEF) {
                *out = JS_UNDEF;
                return FJS_OK;
            }
            *out = fjs_callv(vm, desc.getter, receiver, 0, 0);
            return *out == JS_EXC ? FJS_EXCEPTION : FJS_OK;
        }
        if (obj->proto == 0) {
            *out = JS_UNDEF;
            return FJS_OK;
        }
        obj = obj->proto;
    }
}

/* OrdinarySetWithOwnDescriptor. */
int fjs_ordinary_set(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, JSValue receiver) {
    for (;;) {
        FjsPropDesc desc;
        int r = fjs_object_ops(obj)->get_own(vm, obj, key, &desc);
        if (r == FJS_EXCEPTION) {
            return FJS_EXCEPTION;
        }
        if (!r) {
            if (obj->proto != 0) {
                obj = obj->proto;
                continue;
            }
            /* new data property on the receiver */
            if (!JS_IS_OBJECT(receiver)) {
                return 0;
            }
            return fjs_create_data_property(vm, FJS_OBJ(receiver), key, value);
        }
        if (!desc.is_accessor) {
            FjsObject *target;
            FjsPropDesc existing;
            int er;
            if (!desc.writable || !JS_IS_OBJECT(receiver)) {
                return 0;
            }
            target = FJS_OBJ(receiver);
            er = fjs_object_ops(target)->get_own(vm, target, key, &existing);
            if (er == FJS_EXCEPTION) {
                return FJS_EXCEPTION;
            }
            if (er) {
                FjsPropDesc vd;
                if (existing.is_accessor || !existing.writable) {
                    return 0;
                }
                fjs_prop_desc_clear(&vd);
                vd.has_value = 1;
                vd.value = value;
                return fjs_object_ops(target)->define_own(vm, target, key, &vd);
            }
            return fjs_create_data_property(vm, target, key, value);
        }
        if (desc.setter == JS_UNDEF) {
            return 0;
        }
        {
            JSValue res = fjs_callv(vm, desc.setter, receiver, 1, &value);
            return res == JS_EXC ? FJS_EXCEPTION : 1;
        }
    }
}

int fjs_ordinary_has(FjsVM *vm, FjsObject *obj, u32 key) {
    for (;;) {
        FjsPropDesc desc;
        int r = fjs_object_ops(obj)->get_own(vm, obj, key, &desc);
        if (r != 0) {
            return r;
        }
        if (obj->proto == 0) {
            return 0;
        }
        obj = obj->proto;
    }
}

/* OrdinaryDelete: deletion switches a shape-mode object to dictionary mode,
 * since shapes cannot drop entries. */
int fjs_ordinary_delete(FjsVM *vm, FjsObject *obj, u32 key) {
    FjsPropDesc desc;
    FjsPropSlot loc;
    u32 index = fjs_key_index(vm, key);
    int r = fjs_object_ops(obj)->get_own(vm, obj, key, &desc);
    if (r == 0) {
        return 1;
    }
    if (r < 0) {
        return r;
    }
    if (!desc.configurable) {
        return 0;
    }
    if (index != FJS_KEY_NOT_INDEX) {
        return fjs_elements_delete(vm, obj, index);
    }
    if (!(obj->flags & OBJ_DICTIONARY)) {
        if (fjs_object_to_dictionary(vm, obj) != FJS_OK) {
            return FJS_EXCEPTION;
        }
    }
    if (fjs_object_find_own(obj, key, &loc)) {
        dict_remove(obj->dict, loc.index);
    }
    return 1;
}

/* OrdinaryOwnPropertyKeys: array indices ascending, then strings, then
 * symbols, both in creation order. */
int fjs_ordinary_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list) {
    u32 i, pass;
    if (fjs_elements_own_keys(vm, obj, list) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (obj->flags & OBJ_DICTIONARY) {
        FjsDict *d = obj->dict;
        if (d) {
            for (pass = 0; pass < 2; pass++) {
                for (i = 0; i < d->order_count; i++) {
                    u32 k = d->order[i];
                    if (k != 0 && fjs_key_is_symbol(vm, k) == (pass == 1) && !fjs_key_is_private(vm, k)) {
                        if (fjs_key_list_push(vm, list, k) != FJS_OK) {
                            return FJS_EXCEPTION;
                        }
                    }
                }
            }
        }
    } else {
        for (pass = 0; pass < 2; pass++) {
            for (i = 0; i < obj->shape->prop_count; i++) {
                u32 k = obj->shape->props[i].key;
                if (fjs_key_is_symbol(vm, k) == (pass == 1) && !fjs_key_is_private(vm, k)) {
                    if (fjs_key_list_push(vm, list, k) != FJS_OK) {
                        return FJS_EXCEPTION;
                    }
                }
            }
        }
    }
    return FJS_OK;
}

/* OrdinarySetPrototypeOf: refuses cycles and changes on non-extensible
 * objects. The cycle walk stops at exotic [[GetPrototypeOf]] methods. */
int fjs_ordinary_set_proto(FjsVM *vm, FjsObject *obj, JSValue proto) {
    FjsObject *current = obj->proto;
    FjsObject *p;
    FjsObject *target;
    JSValue cur = current ? JS_BOX_PTR(current) : JS_NULL;
    if (fjs_same_value(cur, proto)) {
        return 1;
    }
    if (!(obj->flags & OBJ_EXTENSIBLE)) {
        return 0;
    }
    target = JS_IS_NULL(proto) ? 0 : FJS_OBJ(proto);
    p = target;
    while (p) {
        if (p == obj) {
            return 0;
        }
        if (fjs_object_ops(p)->get_proto != fjs_ordinary_ops()->get_proto) {
            break;
        }
        p = p->proto;
    }
    fjs_gc_store_cell(vm, &obj->cell, (void **)&obj->proto, target ? &target->cell : 0);
    return 1;
}

static int ordinary_is_plain(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    (void)obj;
    return 1;
}

int fjs_ordinary_define_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    FjsPropDesc current;
    int extensible = (obj->flags & OBJ_EXTENSIBLE) != 0;
    int r = fjs_object_ops(obj)->get_own(vm, obj, key, &current);
    if (r == FJS_EXCEPTION) {
        return FJS_EXCEPTION;
    }
    return fjs_validate_and_apply(vm, obj, key, desc, r ? &current : 0, extensible);
}

/* ---- array exotic object: the "length" property ---- */

static int array_get_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    FjsArray *arr = (FjsArray *)obj;
    u32 index = fjs_key_index(vm, key);
    if (index != FJS_KEY_NOT_INDEX) {
        if (index >= arr->length) {
            return 0;
        }
        return fjs_ordinary_get_own(vm, obj, key, desc);
    }
    if (key == vm->wk[FJS_WK_length]) {
        fjs_desc_fill(desc, fjs_number_from_u32(arr->length), (u8)arr->length_attrs, 0);
        return 1;
    }
    return fjs_ordinary_get_own(vm, obj, key, desc);
}

/* ArraySetLength. */
static int array_set_length(FjsVM *vm, FjsObject *obj, FjsPropDesc *desc) {
    FjsArray *arr = (FjsArray *)obj;
    JSValue new_len_d;
    double number_len;
    u32 new_len, old_len;
    int new_writable;
    if (!desc->has_value) {
        FjsPropDesc current;
        fjs_desc_fill(&current, JS_UNDEF, (u8)arr->length_attrs, 0);
        current.value = fjs_number_from_u32(arr->length);
        if (!desc_compatible(desc, &current)) {
            return 0;
        }
        if (desc->has_writable) {
            arr->length_attrs = desc->writable ? PROP_WRITABLE : 0;
        }
        return 1;
    }
    new_len_d = fjs_to_num(vm, desc->value);
    if (new_len_d == JS_EXC) {
        return FJS_EXCEPTION;
    }
    number_len = fjs_unbox_double(new_len_d);
    new_len = fjs_uint32_from_double(number_len);
    if (!(number_len >= 0 && number_len == (double)new_len)) {
        return fjs_throw_range_error(vm, "Invalid array length");
    }
    old_len = arr->length;
    if (new_len >= old_len) {
        arr->length = new_len;
        if (desc->has_writable) {
            arr->length_attrs = desc->writable ? PROP_WRITABLE : 0;
        }
        return 1;
    }
    if (!(arr->length_attrs & PROP_WRITABLE)) {
        return 0;
    }
    new_writable = !desc->has_writable || desc->writable;
    arr->length = new_len;
    arr->length_attrs |= PROP_WRITABLE;
    {
        u32 failed_index = 0;
        int r = fjs_elements_trim(vm, obj, new_len, &failed_index);
        if (r != FJS_OK) {
            /* a non-configurable element survived: length stops above it */
            if (r == FJS_EXCEPTION) {
                return FJS_EXCEPTION;
            }
            arr->length = failed_index + 1;
            arr->length_attrs = (u32)(new_writable ? PROP_WRITABLE : 0);
            return 0;
        }
    }
    if (!new_writable) {
        arr->length_attrs &= (u32)~PROP_WRITABLE;
    }
    return 1;
}

/* ArrayDefineOwnProperty: indices grow the length. */
static int array_define_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    FjsArray *arr = (FjsArray *)obj;
    u32 index = fjs_key_index(vm, key);
    if (key == vm->wk[FJS_WK_length]) {
        return array_set_length(vm, obj, desc);
    }
    if (index == FJS_KEY_NOT_INDEX) {
        return fjs_ordinary_define_own(vm, obj, key, desc);
    }
    if (index >= arr->length && !(arr->length_attrs & PROP_WRITABLE)) {
        return 0;
    }
    return fjs_object_define_index(vm, obj, index, desc);
}

static int array_delete(FjsVM *vm, FjsObject *obj, u32 key) {
    if (key == vm->wk[FJS_WK_length]) {
        return 0;
    }
    return fjs_ordinary_delete(vm, obj, key);
}

static int array_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list) {
    if (fjs_key_list_push(vm, list, vm->wk[FJS_WK_length]) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    return fjs_ordinary_own_keys(vm, obj, list);
}

static int never_plain(FjsVM *vm, FjsObject *obj) {
    (void)vm;
    (void)obj;
    return 0;
}

/* ---- dispatch ---- */

const FjsExoticOps fjs_ops_ordinary = {
    fjs_ordinary_get_own, fjs_ordinary_define_own, fjs_ordinary_get, fjs_ordinary_set, fjs_ordinary_has,
    fjs_ordinary_delete, fjs_ordinary_own_keys, fjs_ordinary_get_proto, fjs_ordinary_set_proto,
    fjs_ordinary_is_extensible, fjs_ordinary_prevent_extensions, ordinary_is_plain,
};

static const FjsExoticOps array_ops = {
    array_get_own, array_define_own, fjs_ordinary_get, fjs_ordinary_set, fjs_ordinary_has,
    array_delete, array_own_keys, fjs_ordinary_get_proto, fjs_ordinary_set_proto,
    fjs_ordinary_is_extensible, fjs_ordinary_prevent_extensions, never_plain,
};

const FjsExoticOps *fjs_ordinary_ops(void) {
    return &fjs_ops_ordinary;
}

const FjsExoticOps *fjs_object_ops(FjsObject *obj) {
    switch (obj->cell.type) {
    case FJS_T_ARRAY:
        return &array_ops;
    case FJS_T_PROXY:
        return &fjs_ops_proxy;
    case FJS_T_TYPEDARRAY:
        return &fjs_ops_typedarray;
    case FJS_T_MODULE_NAMESPACE:
        return &fjs_ops_namespace;
    case FJS_T_HOST:
        return &fjs_ops_host;
    case FJS_T_WRAPPER:
        if (obj->flags & OBJ_STRING_WRAPPER) {
            return &fjs_ops_string;
        }
        break;
    default:
        break;
    }
    if (obj->flags & OBJ_SPECIAL_PROTO) {
        return &fjs_ops_arguments;
    }
    return &fjs_ops_ordinary;
}

int fjs_object_is_ordinary(FjsObject *obj) {
    return fjs_object_ops(obj) == &fjs_ops_ordinary;
}

int fjs_object_get_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    return fjs_object_ops(obj)->get_own(vm, obj, key, desc);
}

int fjs_object_define_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc) {
    return fjs_object_ops(obj)->define_own(vm, obj, key, desc);
}

int fjs_object_get_key(FjsVM *vm, FjsObject *obj, u32 key, JSValue receiver, JSValue *out) {
    return fjs_object_ops(obj)->get(vm, obj, key, receiver, out);
}

int fjs_object_set_key(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, JSValue receiver) {
    return fjs_object_ops(obj)->set(vm, obj, key, value, receiver);
}

int fjs_object_has_key(FjsVM *vm, FjsObject *obj, u32 key) {
    return fjs_object_ops(obj)->has(vm, obj, key);
}

int fjs_object_delete_key(FjsVM *vm, FjsObject *obj, u32 key) {
    return fjs_object_ops(obj)->delete_prop(vm, obj, key);
}

int fjs_object_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list) {
    return fjs_object_ops(obj)->own_keys(vm, obj, list);
}

int fjs_object_get_prototype(FjsVM *vm, FjsObject *obj, JSValue *out) {
    return fjs_object_ops(obj)->get_proto(vm, obj, out);
}

int fjs_object_set_prototype(FjsVM *vm, FjsObject *obj, JSValue proto) {
    return fjs_object_ops(obj)->set_proto(vm, obj, proto);
}

int fjs_object_is_extensible(FjsVM *vm, FjsObject *obj) {
    return fjs_object_ops(obj)->is_extensible(vm, obj);
}

int fjs_object_prevent_extensions(FjsVM *vm, FjsObject *obj) {
    return fjs_object_ops(obj)->prevent_extensions(vm, obj);
}

/* ---- value-level helpers ---- */

/* Property access on a primitive goes through a temporary wrapper. */
static int to_base(FjsVM *vm, JSValue v, JSValue *base) {
    *base = v;
    if (!JS_IS_OBJECT(v)) {
        *base = fjs_to_object(vm, v);
        if (*base == JS_EXC) {
            return FJS_EXCEPTION;
        }
    }
    return FJS_OK;
}

JSValue fjs_get_value(FjsVM *vm, JSValue obj, u32 key) {
    JSValue base;
    JSValue out = JS_UNDEF;
    int r;
    if (JS_IS_OBJECT(obj)) {
        r = fjs_object_ops(FJS_OBJ(obj))->get(vm, FJS_OBJ(obj), key, obj, &out);
        return r == FJS_EXCEPTION ? JS_EXC : out;
    }
    FJS_HANDLE_SCOPE(vm);
    if (to_base(vm, obj, &base) != FJS_OK) {
        return JS_EXC;
    }
    FJS_HANDLE(vm, &base);
    r = fjs_object_ops(FJS_OBJ(base))->get(vm, FJS_OBJ(base), key, obj, &out);
    FJS_HANDLE_SCOPE_END(vm);
    return r == FJS_EXCEPTION ? JS_EXC : out;
}

/* PutValue in non-strict code: a refused store is ignored. */
int fjs_set_value(FjsVM *vm, JSValue obj, u32 key, JSValue value) {
    JSValue base;
    int r;
    if (JS_IS_OBJECT(obj)) {
        r = fjs_object_ops(FJS_OBJ(obj))->set(vm, FJS_OBJ(obj), key, value, obj);
        return r == FJS_EXCEPTION ? FJS_EXCEPTION : FJS_OK;
    }
    FJS_HANDLE_SCOPE(vm);
    if (to_base(vm, obj, &base) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    FJS_HANDLE(vm, &base);
    r = fjs_object_ops(FJS_OBJ(base))->set(vm, FJS_OBJ(base), key, value, obj);
    FJS_HANDLE_SCOPE_END(vm);
    return r == FJS_EXCEPTION ? FJS_EXCEPTION : FJS_OK;
}

int fjs_set_or_throw(FjsVM *vm, JSValue obj, u32 key, JSValue value) {
    JSValue base;
    int r;
    if (JS_IS_OBJECT(obj)) {
        r = fjs_object_ops(FJS_OBJ(obj))->set(vm, FJS_OBJ(obj), key, value, obj);
    } else {
        FJS_HANDLE_SCOPE(vm);
        if (to_base(vm, obj, &base) != FJS_OK) {
            return FJS_EXCEPTION;
        }
        FJS_HANDLE(vm, &base);
        r = fjs_object_ops(FJS_OBJ(base))->set(vm, FJS_OBJ(base), key, value, obj);
        FJS_HANDLE_SCOPE_END(vm);
    }
    if (r == 1) {
        return FJS_OK;
    }
    if (r == 0) {
        return fjs_throw_read_only(vm, key);
    }
    return FJS_EXCEPTION;
}

int fjs_has_value(FjsVM *vm, JSValue obj, u32 key) {
    JSValue base;
    int r;
    if (JS_IS_OBJECT(obj)) {
        return fjs_object_ops(FJS_OBJ(obj))->has(vm, FJS_OBJ(obj), key);
    }
    FJS_HANDLE_SCOPE(vm);
    if (to_base(vm, obj, &base) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    FJS_HANDLE(vm, &base);
    r = fjs_object_ops(FJS_OBJ(base))->has(vm, FJS_OBJ(base), key);
    FJS_HANDLE_SCOPE_END(vm);
    return r;
}

int fjs_delete_value(FjsVM *vm, JSValue obj, u32 key, int strict) {
    JSValue base;
    int r;
    if (JS_IS_OBJECT(obj)) {
        r = fjs_object_ops(FJS_OBJ(obj))->delete_prop(vm, FJS_OBJ(obj), key);
    } else {
        FJS_HANDLE_SCOPE(vm);
        if (to_base(vm, obj, &base) != FJS_OK) {
            return FJS_EXCEPTION;
        }
        FJS_HANDLE(vm, &base);
        r = fjs_object_ops(FJS_OBJ(base))->delete_prop(vm, FJS_OBJ(base), key);
        FJS_HANDLE_SCOPE_END(vm);
    }
    if (r == 0 && strict) {
        return fjs_throw_cannot_delete(vm, key);
    }
    return r;
}

JSValue fjs_get_property_key(FjsVM *vm, JSValue obj, JSValue key) {
    u32 k;
    if (fjs_to_property_key(vm, key, &k) != FJS_OK) {
        return JS_EXC;
    }
    return fjs_get_value(vm, obj, k);
}

int fjs_set_property_key(FjsVM *vm, JSValue obj, JSValue key, JSValue value) {
    u32 k;
    if (fjs_to_property_key(vm, key, &k) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    return fjs_set_or_throw(vm, obj, k, value);
}

int fjs_define_property_key(FjsVM *vm, JSValue obj, JSValue key, FjsPropDesc *desc) {
    u32 k;
    if (fjs_to_property_key(vm, key, &k) != FJS_OK) {
        return FJS_EXCEPTION;
    }
    if (!JS_IS_OBJECT(obj)) {
        return fjs_throw_type_error(vm, "Object.defineProperty called on non-object");
    }
    return fjs_object_define_own(vm, FJS_OBJ(obj), k, desc);
}

int fjs_create_data_property(FjsVM *vm, FjsObject *obj, u32 key, JSValue value) {
    FjsPropDesc desc;
    FjsPropSlot loc;
    if (fjs_key_index(vm, key) == FJS_KEY_NOT_INDEX && fjs_object_is_ordinary(obj)
        && (obj->flags & OBJ_EXTENSIBLE)) {
        if (!fjs_object_find_own(obj, key, &loc)) {
            return fjs_object_put(vm, obj, key, value);
        }
        if (loc.kind == 0 && loc.attrs == PROP_DEFAULT) {
            fjs_gc_store(vm, &obj->cell, own_slot_value(obj, &loc), value);
            return 1;
        }
    }
    fjs_prop_desc_clear(&desc);
    desc.has_value = 1;
    desc.has_writable = 1;
    desc.has_enumerable = 1;
    desc.has_configurable = 1;
    desc.writable = 1;
    desc.enumerable = 1;
    desc.configurable = 1;
    desc.value = value;
    return fjs_object_define_own(vm, obj, key, &desc);
}

int fjs_create_data_property_or_throw(FjsVM *vm, FjsObject *obj, u32 key, JSValue value) {
    int r = fjs_create_data_property(vm, obj, key, value);
    if (r == 1) {
        return FJS_OK;
    }
    if (r == 0) {
        return fjs_throw_cannot_define(vm, key);
    }
    return FJS_EXCEPTION;
}

JSValue fjs_get_method(FjsVM *vm, JSValue obj, u32 key) {
    JSValue func = fjs_get_value(vm, obj, key);
    if (func == JS_EXC || func == JS_UNDEF) {
        return func;
    }
    if (!fjs_is_callable(func)) {
        fjs_throw_not_a_function(vm, key);
        return JS_EXC;
    }
    return func;
}

int fjs_method_or_undefined(FjsVM *vm, JSValue obj, u32 key, JSValue *out) {
    JSValue func = fjs_get_value(vm, obj, key);
    if (func == JS_EXC) {
        return FJS_EXCEPTION;
    }
    if (func != JS_UNDEF && !fjs_is_callable(func)) {
        return fjs_throw_not_a_function(vm, key);
    }
    *out = func;
    return FJS_OK;
}

JSValue fjs_object_call_getter(FjsVM *vm, JSValue getter, JSValue receiver) {
    return fjs_callv(vm, getter, receiver, 0, 0);
}

int fjs_object_call_setter(FjsVM *vm, JSValue setter, JSValue receiver, JSValue value) {
    return fjs_callv(vm, setter, receiver, 1, &value) == JS_EXC ? FJS_EXCEPTION : FJS_OK;
}

u32 fjs_array_get_length(FjsObject *obj);

int fjs_array_set_length(FjsVM *vm, FjsObject *obj, JSValue new_length) {
    FjsPropDesc desc;
    fjs_prop_desc_clear(&desc);
    desc.has_value = 1;
    desc.value = new_length;
    return array_set_length(vm, obj, &desc);
}
