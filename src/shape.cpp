/* Shapes: the layout of an object's named properties.
 *
 * A shape holds the ordered list of (key, attributes, slot) entries of one
 * object layout. Adding a property transitions to a child shape that is
 * cached on the parent per (key, attributes, kind), so objects that receive
 * the same properties in the same order share one shape, and inline caches
 * can key on the shape pointer.
 *
 * Shapes are reference counted, not garbage collected. A parent holds its
 * cached children weakly (raw pointers); a child holds its parent strongly.
 * When the last object using a child goes away the child detaches itself
 * from the parent's transition chain, so shapes for dynamic keys do not
 * accumulate. Keys are atoms kept alive by the VM key table.
 */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

static u32 bucket_of(u32 key) {
    return (key * 2654435761u) & (FJS_SHAPE_BUCKETS - 1);
}

static FjsShape *shape_alloc(u32 prop_count) {
    FjsShape *s = (FjsShape *)fjs_pal_alloc(sizeof(FjsShape) + prop_count * sizeof(FjsShapeProp));
    if (s == 0) {
        return 0;
    }
    memset(s, 0, sizeof(FjsShape) + prop_count * sizeof(FjsShapeProp));
    s->props = (FjsShapeProp *)(s + 1);
    s->prop_capacity = prop_count;
    s->refcount = 1;
    return s;
}

FjsShape *fjs_shape_new_empty(FjsVM *vm) {
    (void)vm;
    return shape_alloc(0);
}

FjsShape *fjs_shape_new_unique(FjsVM *vm) {
    FjsShape *s = shape_alloc(0);
    if (s) {
        s->is_unique = 1;
    }
    (void)vm;
    return s;
}

void fjs_shape_retain(FjsShape *s) {
    s->refcount++;
}

static void detach_from_parent(FjsShape *child) {
    FjsShape *parent = child->prev;
    FjsTransition **link;
    /* a root shape (prop_count 0) has prev == 0 and is never cached */
    if (parent == 0 || parent->tbuckets == 0 || child->prop_count == 0) {
        return;
    }
    link = &parent->tbuckets[bucket_of(child->props[parent->prop_count].key)];
    while (*link) {
        if ((*link)->child == child) {
            FjsTransition *dead = *link;
            *link = dead->next;
            fjs_pal_free(dead);
            parent->transition_count--;
            return;
        }
        link = &(*link)->next;
    }
}

void fjs_shape_release(FjsVM *vm, FjsShape *s) {
    FjsShape *parent;
    if (s == 0) {
        return;
    }
    if (--s->refcount != 0) {
        return;
    }
    parent = s->prev;
    detach_from_parent(s);
    if (s->tbuckets) {
        /* children keep the parent alive, so there cannot be any left */
        u32 i;
        for (i = 0; i < FJS_SHAPE_BUCKETS; i++) {
            FjsTransition *t = s->tbuckets[i];
            while (t) {
                FjsTransition *next = t->next;
                fjs_pal_free(t);
                t = next;
            }
        }
        fjs_pal_free(s->tbuckets);
    }
    fjs_pal_free(s);
    fjs_shape_release(vm, parent);
}

int fjs_shape_find(FjsShape *s, u32 key) {
    u32 i;
    for (i = 0; i < s->prop_count; i++) {
        if (s->props[i].key == key) {
            return (int)i;
        }
    }
    return -1;
}

FjsShape *fjs_shape_add(FjsVM *vm, FjsShape *parent, u32 key, u8 attrs, u8 kind) {
    FjsTransition *t;
    FjsShape *child;
    if (parent->tbuckets) {
        t = parent->tbuckets[bucket_of(key)];
        while (t) {
            if (t->key == key && t->attrs == attrs && t->kind == kind) {
                t->child->refcount++;
                return t->child;
            }
            t = t->next;
        }
    }
    child = shape_alloc(parent->prop_count + 1);
    if (child == 0) {
        fjs_vm_raise_oom(vm);
        return 0;
    }
    if (parent->prop_count) {
        memcpy(child->props, parent->props, (size_t)parent->prop_count * sizeof(FjsShapeProp));
    }
    child->prop_count = parent->prop_count + 1;
    child->props[parent->prop_count].key = key;
    child->props[parent->prop_count].attrs = attrs;
    child->props[parent->prop_count].kind = kind;
    child->props[parent->prop_count].slot = (u16)parent->prop_count;
    child->prev = parent;
    parent->refcount++;
    /* a unique shape (attribute change, dictionary) is never a transition
     * target: sharing it would hand out one object's layout to another */
    if (parent->is_unique) {
        return child;
    }
    if (parent->tbuckets == 0) {
        parent->tbuckets = (FjsTransition **)fjs_pal_alloc(FJS_SHAPE_BUCKETS * sizeof(FjsTransition *));
        if (parent->tbuckets == 0) {
            return child;   /* uncached transition, still correct */
        }
        memset(parent->tbuckets, 0, FJS_SHAPE_BUCKETS * sizeof(FjsTransition *));
    }
    t = (FjsTransition *)fjs_pal_alloc(sizeof(FjsTransition));
    if (t == 0) {
        return child;
    }
    t->key = key;
    t->attrs = attrs;
    t->kind = kind;
    t->child = child;
    t->next = parent->tbuckets[bucket_of(key)];
    parent->tbuckets[bucket_of(key)] = t;
    parent->transition_count++;
    /* The cache holds the child weakly: the caller's reference is the only
     * one, and the child unlinks itself when that goes away. */
    return child;
}

FjsShape *fjs_shape_with_attrs(FjsVM *vm, FjsShape *src, u32 index, u8 attrs, u8 kind) {
    FjsShape *s = shape_alloc(src->prop_count);
    if (s == 0) {
        fjs_vm_raise_oom(vm);
        return 0;
    }
    if (src->prop_count) {
        memcpy(s->props, src->props, (size_t)src->prop_count * sizeof(FjsShapeProp));
    }
    s->prop_count = src->prop_count;
    s->props[index].attrs = attrs;
    s->props[index].kind = kind;
    s->is_unique = 1;
    return s;
}
