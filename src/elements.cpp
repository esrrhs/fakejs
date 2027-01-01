/* Elements: indexed properties.
 *
 * Indexed properties live in a separate FjsElements cell so named properties
 * keep sharing shapes. Dense storage is a JSValue array that may contain
 * holes (JS_HOLE). Storage switches to an FjsElemDict when an array becomes
 * sparse or when an element needs attributes other than the default ones;
 * each dictionary entry carries its own attributes. Arrays track their
 * length in the FjsArray header (object.cpp implements "length").
 */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

#define FJS_ELEMENTS_DATA FJS_OFFSETOF(FjsElements, data)
#define EDICT_MIN 8

static u32 dict_entries_size(u32 capacity) {
    return capacity * (u32)sizeof(FjsElemDictEntry);
}

/* Power of two that holds at least `needed` entries at the load factor. */
static u32 dict_capacity_for(u32 needed) {
    u32 cap = EDICT_MIN;
    while ((cap * 5) / 7 < needed && cap < (1u << 29)) {
        cap *= 2;
    }
    return cap;
}

static FjsElemDict *edict_new(FjsVM *vm, u32 capacity) {
    FjsElemDict *d = (FjsElemDict *)fjs_gc_alloc(vm, FJS_T_ELEM_DICT, (u32)sizeof(FjsElemDict));
    if (d == 0) {
        return 0;
    }
    d->kind = ELEM_DICT;
    d->entries = (FjsElemDictEntry *)fjs_pal_alloc(dict_entries_size(capacity));
    if (d->entries == 0) {
        d->cell.type = FJS_T_FREE;
        d->cell.gc &= (u8)~FJS_GC_ALLOCATED;
        return 0;
    }
    memset(d->entries, 0, dict_entries_size(capacity));
    d->capacity = capacity;
    return d;
}

static void edict_free(FjsElemDict *d) {
    fjs_pal_free(d->entries);
    d->entries = 0;
}

/* Finds the entry for `index`. Returns 1 when present. `slot` receives the
 * entry to use for an insertion when the key is absent (a tombstone on the
 * probe path, else the first empty entry). */
static int edict_find(FjsElemDict *d, u32 index, u32 *slot) {
    u32 mask = d->capacity - 1;
    u32 h = (index * 2654435761u) & mask;
    u32 tomb = 0xffffffffu;
    for (;;) {
        FjsElemDictEntry *e = &d->entries[h];
        if (e->state == 0) {
            *slot = (tomb != 0xffffffffu) ? tomb : h;
            return 0;
        }
        if (e->state == 1 && e->index == index) {
            *slot = h;
            return 1;
        }
        if (e->state == 2 && tomb == 0xffffffffu) {
            tomb = h;
        }
        h = (h + 1) & mask;
    }
}

static int edict_grow(FjsVM *vm, FjsObject *obj) {
    FjsElemDict *old = FJS_EL_DICT(obj->elements);
    u32 ncap = dict_capacity_for(old->count + old->tombstones + 1);
    FjsElemDict *nd;
    u32 i;
    if (ncap < old->capacity) {
        ncap = old->capacity;
    }
    nd = edict_new(vm, ncap);
    if (nd == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    for (i = 0; i < old->capacity; i++) {
        FjsElemDictEntry *e = &old->entries[i];
        if (e->state == 1) {
            u32 slot;
            edict_find(nd, e->index, &slot);
            nd->entries[slot] = *e;
            nd->count++;
        }
    }
    fjs_gc_store_cell(vm, &obj->cell, (void **)&obj->elements, &nd->cell);
    edict_free(old);
    return FJS_OK;
}

/* Entry for `index`, created when absent. `created` tells whether it is new
 * (value undefined, default attributes). Returns 0 after raising OOM. */
static FjsElemDictEntry *edict_entry(FjsVM *vm, FjsObject *obj, u32 index, int *created) {
    FjsElemDict *d;
    FjsElemDictEntry *e;
    u32 slot;
    if (!FJS_EL_IS_DICT(obj->elements)) {
        if (fjs_elements_to_dictionary(vm, obj) != FJS_OK) {
            return 0;
        }
    }
    d = FJS_EL_DICT(obj->elements);
    if (edict_find(d, index, &slot)) {
        *created = 0;
        return &d->entries[slot];
    }
    if ((d->count + d->tombstones + 1) * 7 > d->capacity * 5) {
        if (edict_grow(vm, obj) != FJS_OK) {
            return 0;
        }
        d = FJS_EL_DICT(obj->elements);
        edict_find(d, index, &slot);
    }
    e = &d->entries[slot];
    if (e->state == 2) {
        d->tombstones--;
    }
    e->state = 1;
    e->index = index;
    e->value = JS_UNDEF;
    e->attrs = PROP_DEFAULT;
    d->count++;
    *created = 1;
    return e;
}

static void edict_remove(FjsElemDict *d, FjsElemDictEntry *e) {
    e->state = 2;
    e->value = JS_UNDEF;
    d->count--;
    d->tombstones++;
}

/* ---- dense storage ---- */

static u32 dense_capacity_for(u32 needed) {
    u32 cap = 4;
    while (cap < needed && cap < (1u << 30)) {
        cap *= 2;
    }
    return cap;
}

FjsElements *fjs_elements_new(FjsVM *vm, int kind, u32 capacity, u32 length) {
    FjsElements *el;
    u32 i;
    if (capacity < length) {
        capacity = length;
    }
    el = (FjsElements *)fjs_gc_alloc(vm, FJS_T_ELEMENTS,
                                     FJS_ELEMENTS_DATA + capacity * (u32)sizeof(JSValue));
    if (el == 0) {
        fjs_vm_raise_oom(vm);
        return 0;
    }
    el->kind = (u8)kind;
    el->length = length;
    el->capacity = capacity;
    for (i = 0; i < length; i++) {
        el->data[i] = JS_HOLE;
    }
    return el;
}

FjsElements *fjs_elements_grow(FjsVM *vm, FjsElements *el, u32 needed) {
    FjsElements *ne = fjs_elements_new(vm, el ? el->kind : ELEM_HOLEY_ANY, dense_capacity_for(needed),
                                       el ? el->length : 0);
    u32 i;
    if (ne == 0) {
        return 0;
    }
    if (el) {
        for (i = 0; i < el->length; i++) {
            ne->data[i] = el->data[i];
        }
    }
    return ne;
}

void fjs_elements_attach(FjsVM *vm, FjsObject *obj, FjsElements *el) {
    fjs_gc_store_cell(vm, &obj->cell, (void **)&obj->elements, &el->cell);
}

/* Dense storage is kept while the array stays reasonably packed. */
static int use_dense(u32 needed, u32 length) {
    return needed <= 1024 || needed <= 8 * (length + 16);
}

/* Makes `index` addressable in dense storage. 1 on success, -1 when the
 * index is too far out for dense storage, 0 after raising OOM. */
static int ensure_dense(FjsVM *vm, FjsObject *obj, u32 index) {
    FjsElements *el = obj->elements;
    u32 needed = index + 1;
    if (el != 0 && el->length >= needed) {
        return 1;
    }
    if (!use_dense(needed, el ? el->length : 0)) {
        return -1;
    }
    if (el == 0 || el->capacity < needed) {
        FjsElements *ne = fjs_elements_grow(vm, el, needed);
        if (ne == 0) {
            fjs_vm_raise_oom(vm);
            return 0;
        }
        if (el == 0) {
            ne->kind = ELEM_PACKED_ANY;
        }
        fjs_elements_attach(vm, obj, ne);
        el = ne;
    }
    if (el->length < index) {
        u32 i;
        for (i = el->length; i < index; i++) {
            el->data[i] = JS_HOLE;
        }
        el->kind = ELEM_HOLEY_ANY;
    }
    el->length = needed;
    return 1;
}

/* Drops trailing holes and releases oversized storage after deletions. */
static void dense_compact(FjsVM *vm, FjsObject *obj) {
    FjsElements *el = obj->elements;
    u32 len;
    if (el == 0) {
        return;
    }
    len = el->length;
    while (len > 0 && el->data[len - 1] == JS_HOLE) {
        len--;
    }
    if (len == el->length) {
        return;
    }
    if (el->capacity > 16 && len < el->capacity / 4) {
        FjsElements *ne = fjs_elements_grow(vm, el, len);
        if (ne != 0) {
            ne->length = len;
            fjs_elements_attach(vm, obj, ne);
            return;
        }
        /* keep the old storage; failing to shrink is harmless */
    }
    el->length = len;
}

int fjs_elements_to_dictionary(FjsVM *vm, FjsObject *obj) {
    FjsElements *el = obj->elements;
    FjsElemDict *d;
    u32 i, n = 0;
    if (FJS_EL_IS_DICT(el)) {
        return FJS_OK;
    }
    if (el != 0) {
        for (i = 0; i < el->length; i++) {
            if (el->data[i] != JS_HOLE) {
                n++;
            }
        }
    }
    d = edict_new(vm, dict_capacity_for(n));
    if (d == 0) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    if (el != 0) {
        for (i = 0; i < el->length; i++) {
            if (el->data[i] != JS_HOLE) {
                u32 slot;
                FjsElemDictEntry *e;
                edict_find(d, i, &slot);
                e = &d->entries[slot];
                e->state = 1;
                e->index = i;
                e->attrs = PROP_DEFAULT;
                e->value = el->data[i];
                d->count++;
            }
        }
    }
    fjs_gc_store_cell(vm, &obj->cell, (void **)&obj->elements, &d->cell);
    return FJS_OK;
}

int fjs_elements_is_holey(FjsElements *el) {
    return el != 0 && el->kind != ELEM_DICT && (el->kind & 1) != 0;
}

/* ---- internal-method pieces ---- */

int fjs_elements_get_own(FjsVM *vm, FjsObject *obj, u32 index, FjsPropDesc *desc) {
    FjsElements *el = obj->elements;
    (void)vm;
    if (el == 0) {
        return 0;
    }
    if (FJS_EL_IS_DICT(el)) {
        FjsElemDict *d = FJS_EL_DICT(el);
        FjsElemDictEntry *e;
        u32 slot;
        if (!edict_find(d, index, &slot)) {
            return 0;
        }
        e = &d->entries[slot];
        fjs_desc_fill(desc, e->value, (u8)(e->attrs & ~PROP_ACCESSOR), (u8)((e->attrs & PROP_ACCESSOR) ? 1 : 0));
        return 1;
    }
    if (index >= el->length || el->data[index] == JS_HOLE) {
        return 0;
    }
    fjs_desc_fill(desc, el->data[index], PROP_DEFAULT, 0);
    return 1;
}

/* Stores an element with default attributes (or converts a dictionary in
 * place). Returns 1 / 0 / FJS_EXCEPTION. */
static int dict_store(FjsVM *vm, FjsObject *obj, u32 index, JSValue getter, JSValue setter, u8 attrs, u8 kind) {
    FjsElemDict *d;
    FjsElemDictEntry *e;
    int created;
    e = edict_entry(vm, obj, index, &created);
    if (e == 0) {
        return FJS_EXCEPTION;
    }
    d = FJS_EL_DICT(obj->elements);
    if (kind) {
        /* the entry exists now, so the new cell is stored without any
         * further allocation in between */
        FjsAccessor *acc = (FjsAccessor *)fjs_gc_alloc(vm, FJS_T_ACCESSOR, (u32)sizeof(FjsAccessor));
        if (acc == 0) {
            fjs_vm_raise_oom(vm);
            return FJS_EXCEPTION;
        }
        fjs_gc_store(vm, &acc->cell, &acc->getter, getter);
        fjs_gc_store(vm, &acc->cell, &acc->setter, setter);
        fjs_gc_store(vm, &d->cell, &e->value, JS_BOX_PTR(acc));
    } else {
        fjs_gc_store(vm, &d->cell, &e->value, getter);
    }
    e->attrs = (u8)(attrs | (kind ? PROP_ACCESSOR : 0));
    (void)created;
    return 1;
}

int fjs_elements_apply(FjsVM *vm, FjsObject *obj, u32 index, FjsPropDesc *desc, int exists) {
    FjsElements *el = obj->elements;
    int is_dict = FJS_EL_IS_DICT(el);
    FjsElemDictEntry *e = 0;
    u8 attrs, kind;
    JSValue value, getter = JS_UNDEF, setter = JS_UNDEF;
    int r;
    if (is_dict && exists) {
        FjsElemDict *d = FJS_EL_DICT(el);
        u32 slot;
        if (!edict_find(d, index, &slot)) {
            return 1;   /* vanished: nothing to apply */
        }
        e = &d->entries[slot];
    }
    attrs = (u8)((e ? e->attrs : PROP_DEFAULT) & PROP_DEFAULT);
    kind = (u8)((e ? e->attrs : 0) & PROP_ACCESSOR);
    value = e ? e->value : JS_UNDEF;
    if (desc->has_enumerable) {
        attrs = (u8)((attrs & ~PROP_ENUMERABLE) | (desc->enumerable ? PROP_ENUMERABLE : 0));
    }
    if (desc->has_configurable) {
        attrs = (u8)((attrs & ~PROP_CONFIGURABLE) | (desc->configurable ? PROP_CONFIGURABLE : 0));
    }
    if (desc->is_accessor) {
        if (kind) {
            FjsAccessor *acc = (FjsAccessor *)JS_PTR(value);
            getter = acc->getter;
            setter = acc->setter;
        }
        if (desc->has_get) {
            getter = desc->getter;
        }
        if (desc->has_set) {
            setter = desc->setter;
        }
        return dict_store(vm, obj, index, getter, setter, attrs, 1);
    }
    if (!desc->is_generic) {
        if (desc->has_writable) {
            attrs = (u8)((attrs & ~PROP_WRITABLE) | (desc->writable ? PROP_WRITABLE : 0));
        } else if (kind || !exists) {
            attrs |= PROP_WRITABLE;
        }
        value = desc->has_value ? desc->value : (kind ? JS_UNDEF : value);
        kind = 0;
    }
    if (attrs == PROP_DEFAULT && !kind && !is_dict) {
        r = ensure_dense(vm, obj, index);
        if (r == 0) {
            return FJS_EXCEPTION;
        }
        if (r == 1) {
            el = obj->elements;
            if (el->kind == ELEM_PACKED_ANY && el->data[index] == JS_HOLE) {
                el->kind = ELEM_HOLEY_ANY;
            }
            fjs_gc_store(vm, &el->cell, &el->data[index], value);
            return 1;
        }
    }
    return dict_store(vm, obj, index, value, JS_UNDEF, attrs, kind);
}

int fjs_elements_delete(FjsVM *vm, FjsObject *obj, u32 index) {
    FjsElements *el = obj->elements;
    if (el == 0) {
        return 1;
    }
    if (FJS_EL_IS_DICT(el)) {
        FjsElemDict *d = FJS_EL_DICT(el);
        u32 slot;
        if (edict_find(d, index, &slot)) {
            edict_remove(d, &d->entries[slot]);
        }
        return 1;
    }
    if (index < el->length && el->data[index] != JS_HOLE) {
        el->data[index] = JS_HOLE;
        el->kind = ELEM_HOLEY_ANY;
        if (index == el->length - 1) {
            dense_compact(vm, obj);
        }
    }
    return 1;
}

int fjs_elements_trim(FjsVM *vm, FjsObject *obj, u32 new_len, u32 *failed_index) {
    FjsElements *el = obj->elements;
    u32 i, n = 0;
    if (el == 0) {
        return FJS_OK;
    }
    if (!FJS_EL_IS_DICT(el)) {
        if (el->length > new_len) {
            for (i = new_len; i < el->length; i++) {
                el->data[i] = JS_HOLE;
            }
            el->length = new_len;
            dense_compact(vm, obj);
        }
        return FJS_OK;
    }
    {
        FjsElemDict *d = FJS_EL_DICT(el);
        FjsKeyList list;
        list.keys = 0;
        list.count = 0;
        list.capacity = 0;
        for (i = 0; i < d->capacity; i++) {
            if (d->entries[i].state == 1 && d->entries[i].index >= new_len) {
                n++;
                if (fjs_key_list_push(vm, &list, d->entries[i].index) != FJS_OK) {
                    fjs_key_list_free(&list);
                    return FJS_EXCEPTION;
                }
            }
        }
        if (n == 0) {
            return FJS_OK;
        }
        fjs_sort_u32(list.keys, n);
        for (i = n; i-- > 0;) {
            u32 index = list.keys[i];
            u32 slot;
            FjsElemDictEntry *e;
            edict_find(d, index, &slot);
            e = &d->entries[slot];
            if (!(e->attrs & PROP_CONFIGURABLE)) {
                *failed_index = index;
                fjs_key_list_free(&list);
                return 0;
            }
            edict_remove(d, e);
        }
        fjs_key_list_free(&list);
    }
    return FJS_OK;
}

int fjs_elements_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list) {
    FjsElements *el = obj->elements;
    u32 i;
    if (el == 0) {
        return FJS_OK;
    }
    if (!FJS_EL_IS_DICT(el)) {
        for (i = 0; i < el->length; i++) {
            if (el->data[i] != JS_HOLE) {
                if (fjs_key_list_push(vm, list, fjs_key_from_index(vm, i)) != FJS_OK) {
                    return FJS_EXCEPTION;
                }
            }
        }
        return FJS_OK;
    }
    {
        FjsElemDict *d = FJS_EL_DICT(el);
        FjsKeyList indices;
        int r = FJS_OK;
        indices.keys = 0;
        indices.count = 0;
        indices.capacity = 0;
        for (i = 0; i < d->capacity; i++) {
            if (d->entries[i].state == 1) {
                if (fjs_key_list_push(vm, &indices, d->entries[i].index) != FJS_OK) {
                    r = FJS_EXCEPTION;
                    break;
                }
            }
        }
        if (r == FJS_OK) {
            fjs_sort_u32(indices.keys, indices.count);
            for (i = 0; i < indices.count; i++) {
                if (fjs_key_list_push(vm, list, fjs_key_from_index(vm, indices.keys[i])) != FJS_OK) {
                    r = FJS_EXCEPTION;
                    break;
                }
            }
        }
        fjs_key_list_free(&indices);
        return r;
    }
}

/* ---- element helpers used by builtins and the interpreter ---- */

int fjs_object_get_element(FjsVM *vm, FjsObject *obj, u32 index, JSValue *out) {
    FjsElements *el = obj->elements;
    (void)vm;
    if (el == 0) {
        return 0;
    }
    if (FJS_EL_IS_DICT(el)) {
        FjsElemDict *d = FJS_EL_DICT(el);
        FjsElemDictEntry *e;
        u32 slot;
        if (!edict_find(d, index, &slot)) {
            return 0;
        }
        e = &d->entries[slot];
        if (e->attrs & PROP_ACCESSOR) {
            return 0;
        }
        *out = e->value;
        return 1;
    }
    if (index >= el->length || el->data[index] == JS_HOLE) {
        return 0;
    }
    *out = el->data[index];
    return 1;
}

int fjs_object_has_element(FjsObject *obj, u32 index) {
    FjsElements *el = obj->elements;
    if (el == 0) {
        return 0;
    }
    if (FJS_EL_IS_DICT(el)) {
        u32 slot;
        return edict_find(FJS_EL_DICT(el), index, &slot);
    }
    return index < el->length && el->data[index] != JS_HOLE;
}

int fjs_object_set_element(FjsVM *vm, FjsObject *obj, u32 index, JSValue value) {
    FjsPropDesc desc;
    /* fast path: arrays with dense storage, storing at or just past the end */
    if (obj->cell.type == FJS_T_ARRAY && (obj->flags & OBJ_EXTENSIBLE)
        && !FJS_EL_IS_DICT(obj->elements)) {
        FjsArray *arr = (FjsArray *)obj;
        if ((arr->length_attrs & PROP_WRITABLE) && index <= arr->length && index != 0xffffffffu) {
            int r = ensure_dense(vm, obj, index);
            if (r == 0) {
                return FJS_EXCEPTION;
            }
            if (r == 1) {
                FjsElements *el = obj->elements;
                fjs_gc_store(vm, &el->cell, &el->data[index], value);
                if (index >= arr->length) {
                    arr->length = index + 1;
                }
                return 1;
            }
        }
    }
    fjs_prop_desc_clear(&desc);
    desc.has_value = desc.has_writable = desc.has_enumerable = desc.has_configurable = 1;
    desc.writable = desc.enumerable = desc.configurable = 1;
    desc.value = value;
    return fjs_object_define_index(vm, obj, index, &desc);
}

/* For ordinary storage only (callers check the object kind): removes an
 * element regardless of its attributes. */
int fjs_object_delete_element(FjsVM *vm, FjsObject *obj, u32 index) {
    return fjs_elements_delete(vm, obj, index);
}

u32 fjs_array_get_length(FjsObject *obj) {
    return ((FjsArray *)obj)->length;
}

int fjs_object_array_append(FjsVM *vm, FjsObject *obj, JSValue value) {
    FjsArray *arr;
    FjsElements *el;
    int r;
    if (obj->cell.type != FJS_T_ARRAY || !(obj->flags & OBJ_EXTENSIBLE)) {
        return 0;
    }
    arr = (FjsArray *)obj;
    if (!(arr->length_attrs & PROP_WRITABLE) || arr->length == 0xffffffffu) {
        return 0;
    }
    if (FJS_EL_IS_DICT(obj->elements)) {
        return 0;
    }
    r = ensure_dense(vm, obj, arr->length);
    if (r != 1) {
        return r == 0 ? FJS_EXCEPTION : 0;
    }
    el = obj->elements;
    fjs_gc_store(vm, &el->cell, &el->data[arr->length], value);
    arr->length++;
    return 1;
}

JSValue fjs_array_new(FjsVM *vm, u32 capacity, u32 length) {
    FjsArray *arr = (FjsArray *)fjs_object_alloc(vm, FJS_T_ARRAY, (u32)sizeof(FjsArray), 0,
                                                 vm->intr.array_prototype);
    if (arr == 0) {
        return JS_EMPTY;
    }
    arr->obj.flags |= OBJ_ARRAY;
    arr->length = length;
    arr->length_attrs = PROP_WRITABLE;
    if (capacity > 0) {
        FjsElements *el = fjs_elements_new(vm, ELEM_PACKED_ANY, capacity, 0);
        if (el == 0) {
            fjs_vm_raise_oom(vm);
            return JS_EMPTY;
        }
        fjs_gc_store_cell(vm, &arr->obj.cell, (void **)&arr->obj.elements, &el->cell);
    }
    return JS_BOX_PTR(arr);
}

/* ---- GC callbacks for storage cells ---- */

void fjs_storage_free_cell(FjsVM *vm, FjsCell *c) {
    (void)vm;
    if (c->type == FJS_T_DICT) {
        FjsDict *d = (FjsDict *)c;
        fjs_pal_free(d->keys);
        fjs_pal_free(d->values);
        fjs_pal_free(d->attrs);
        fjs_pal_free(d->order);
        d->keys = 0;
        d->values = 0;
        d->attrs = 0;
        d->order = 0;
    } else if (c->type == FJS_T_ELEM_DICT) {
        edict_free(FJS_EL_DICT(c));
    }
}
