/* FakeJS internal header.
 *
 * Sources are .cpp files written in the subset shared by g++ and fakecc's
 * simple class dialect: classes with public data and inline methods that
 * reach fields through this->, plain structs, enums, unions and free
 * functions. No inheritance, templates, constructors, destructors,
 * exceptions, RTTI, operator overloading or the standard library. g++
 * compiles the sources directly; tools/prep_fakecc.py preprocesses the same
 * sources and fakecc compiles the result. */
#ifndef FAKEJS_INTERNAL_H
#define FAKEJS_INTERNAL_H

#include "fakejs/fakejs.h"

#include <stdarg.h>

/* ====================================================================== */
/* Basic types                                                            */
/* ====================================================================== */

typedef unsigned long long u64;
typedef long long i64;
typedef unsigned int u32;
typedef int i32;
typedef unsigned short u16;
typedef short i16;
typedef unsigned char u8;
typedef signed char i8;

#define FJS_VERSION_STRING "0.4.0"

#ifndef FAKEJS_FAKECC
#define FAKEJS_FAKECC 0
#endif

/* ====================================================================== */
/* VM                                                                      */
/* ====================================================================== */

typedef struct FjsEngine FjsVM;

/* Forward declarations. Plain C typedefs: both g++ and the fakecc dialect
 * accept the bare name everywhere, including inside class members. */
typedef struct FjsCell FjsCell;
typedef struct FjsShapeProp FjsShapeProp;
typedef struct FjsTransition FjsTransition;
typedef struct FjsShape FjsShape;
typedef struct FjsKeyTable FjsKeyTable;
typedef struct FjsString FjsString;
typedef struct FjsSymbol FjsSymbol;
typedef struct FjsBigInt FjsBigInt;
typedef struct FjsScopeDesc FjsScopeDesc;
typedef struct FjsEnv FjsEnv;
typedef struct FjsAccessor FjsAccessor;
typedef struct FjsDict FjsDict;
typedef struct FjsElements FjsElements;
typedef struct FjsElemDictEntry FjsElemDictEntry;
typedef struct FjsElemDict FjsElemDict;
typedef struct FjsObject FjsObject;
typedef struct FjsFunction FjsFunction;
typedef struct FjsArray FjsArray;
typedef struct FjsProxy FjsProxy;
typedef struct FjsDate FjsDate;
typedef struct FjsRegExp FjsRegExp;
typedef struct FjsMapEntry FjsMapEntry;
typedef struct FjsMapData FjsMapData;
typedef struct FjsWeakData FjsWeakData;
typedef struct FjsWeakRef FjsWeakRef;
typedef struct FjsFinalizationRegistry FjsFinalizationRegistry;
typedef struct FjsCellRecord FjsCellRecord;
typedef struct FjsPromise FjsPromise;
typedef struct FjsPromiseReaction FjsPromiseReaction;
typedef struct FjsGenerator FjsGenerator;
typedef struct FjsMap FjsMap;
typedef struct FjsWeakMap FjsWeakMap;
typedef struct FjsPrimitiveWrapper FjsPrimitiveWrapper;
typedef struct FjsModuleNamespace FjsModuleNamespace;
typedef struct FjsBlock FjsBlock;
typedef struct FjsFrameStorage FjsFrameStorage;
typedef struct FjsArrayBuffer FjsArrayBuffer;
typedef struct FjsBuffer FjsBuffer;
typedef struct FjsTypedArray FjsTypedArray;
typedef struct FjsDataView FjsDataView;
typedef struct FjsIterator FjsIterator;
typedef struct FjsForInIter FjsForInIter;
typedef struct FjsDescList FjsDescList;
typedef struct FjsStackTrace FjsStackTrace;
typedef struct FjsHostData FjsHostData;
typedef struct FjsHostObject FjsHostObject;
typedef struct FjsHandler FjsHandler;
typedef struct FjsResumePoint FjsResumePoint;
typedef struct FjsIC FjsIC;
typedef struct FjsCodeBlock FjsCodeBlock;
typedef struct FjsExecutable FjsExecutable;
typedef struct FjsCallFrame FjsCallFrame;
typedef struct FjsModuleRequest FjsModuleRequest;
typedef struct FjsModuleBinding FjsModuleBinding;
typedef struct FjsModuleImportEntry FjsModuleImportEntry;
typedef struct FjsModuleExportEntry FjsModuleExportEntry;
typedef struct FjsModuleRecord FjsModuleRecord;
typedef struct FjsJob FjsJob;
typedef struct FjsMacrotask FjsMacrotask;
typedef struct FjsBlock FjsBlock;
typedef struct FjsHandleEntry FjsHandleEntry;
typedef struct FjsPersistent FjsPersistent;
typedef struct FjsIntrinsics FjsIntrinsics;
typedef struct FjsEngine FjsEngine;

/* Values: 64-bit NaN boxing                                              */
/* ====================================================================== */

typedef u64 JSValue;

/* Native implementation of a builtin or host function. argv holds argc
 * arguments; new_target is JS_UNDEF for [[Call]] and the new.target object
 * for [[Construct]]. Returns JS_EXC after a throw. */
typedef JSValue (*FjsBuiltin)(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target);

#define JS_TAG_IMM 0xfffd000000000000ULL
#define JS_TAG_PTR 0xfffe000000000000ULL
#define JS_TAG_INT 0xffff000000000000ULL
#define JS_MASK16 0xffff000000000000ULL
#define JS_PTR_MASK 0x0000ffffffffffffULL

#define JS_UNDEF (JS_TAG_IMM | 0)
#define JS_NULL (JS_TAG_IMM | 1)
#define JS_FALSE (JS_TAG_IMM | 2)
#define JS_TRUE (JS_TAG_IMM | 3)
#define JS_EMPTY (JS_TAG_IMM | 4)   /* TDZ, absent */
#define JS_HOLE (JS_TAG_IMM | 5)    /* array hole, never escapes */
#define JS_EXC (JS_TAG_IMM | 6)     /* native function signalled an exception */
#define JS_NAN 0x7ff8000000000000ULL
#define JS_POS_INF 0x7ff0000000000000ULL
#define JS_NEG_INF 0xfff0000000000000ULL

#define JS_IS_INT(v) (((v) & JS_MASK16) == JS_TAG_INT)
#define JS_IS_PTR(v) (((v) & JS_MASK16) == JS_TAG_PTR)
#define JS_IS_IMM(v) (((v) & JS_MASK16) == JS_TAG_IMM)
#define JS_IS_DBL(v) (((v) >> 48) < 0xfffdULL)
#define JS_IS_NUM(v) ((((v) >> 48) - 0xfffdULL) > 2ULL)
#define JS_IS_UNDEF(v) ((v) == JS_UNDEF)
#define JS_IS_NULL(v) ((v) == JS_NULL)
#define JS_IS_TRUE(v) ((v) == JS_TRUE)
#define JS_IS_FALSE(v) ((v) == JS_FALSE)
#define JS_IS_BOOL(v) (((v) == JS_TRUE) || ((v) == JS_FALSE))

#define JS_PTR(v) ((void *)(unsigned long)((v) & JS_PTR_MASK))
#define JS_BOX_PTR(p) (JS_TAG_PTR | (u64)(unsigned long)(p))
#define JS_INT(v) ((int)(u32)((v) & 0xffffffffULL))
#define JS_FROM_INT(i) (JS_TAG_INT | (u32)(i))

static inline JSValue fjs_box_double(double d) {
    union { double d; u64 u; } c;
    c.d = d;
    if ((c.u & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL) {
        return 0x7ff8000000000000ULL; /* canonical NaN */
    }
    return c.u;
}

static inline double fjs_unbox_double(JSValue v) {
    union { double d; u64 u; } c;
    if (JS_IS_INT(v)) {
        return (double)JS_INT(v);
    }
    c.u = v;
    return c.d;
}

/* ToInt32 / ToUint32 of a number already known to be a Number value. */
static inline int fjs_int32_from_double(double d) {
    if (!(d >= -2147483648.0 && d <= 2147483647.0)) {
        double two32 = 4294967296.0;
        double t = d - (double)(long long)(d / two32) * two32;
        d = t;
    }
    return (int)(u32)(unsigned long long)d;
}

static inline u32 fjs_uint32_from_double(double d) {
    if (!(d >= 0.0 && d <= 4294967295.0)) {
        double two32 = 4294967296.0;
        double t = d - (double)(long long)(d / two32) * two32;
        d = t;
    }
    return (u32)(unsigned long long)d;
}

/* ====================================================================== */
/* Cells                                                                  */
/* ====================================================================== */

enum FjsCellType {
    FJS_T_FREE = 0,
    FJS_T_STRING = 1,
    FJS_T_SYMBOL = 2,
    FJS_T_BIGINT = 3,
    FJS_T_ENV = 4,
    FJS_T_ELEMENTS = 5,
    FJS_T_ELEM_DICT = 6,
    FJS_T_DICT = 7,
    FJS_T_CODE = 8,
    FJS_T_EXECUTABLE = 9,
    FJS_T_ACCESSOR = 10,
    FJS_T_FRAME_STORAGE = 11,
    FJS_T_ITERATOR = 12,
    FJS_T_DESC_LIST = 13,
    FJS_T_MAP_DATA = 14,
    FJS_T_WEAK_DATA = 15,
    FJS_T_JOB = 16,
    FJS_T_MODULE = 17,
    FJS_T_PROMISE_REACTION = 18,
    FJS_T_BUFFER = 19,        /* ArrayBuffer backing store holder */
    FJS_T_STACK_TRACE = 20,
    FJS_T_GENERATOR_INPUT = 21,
    FJS_T_REGEXP_DATA = 22,
    FJS_T_BIGINT_LIMBS = 23,  /* scratch, not GC visible */
    FJS_T_KEY_TABLE = 24,
    FJS_T_KEEPALIVE = 25,
    FJS_T_FORIN_ITER = 26,
    FJS_T_FIRST_OBJECT = 64,
    /* object types (FJS_T_FIRST_OBJECT and above are FjsObject layouts) */
    FJS_T_OBJECT = 64,
    FJS_T_FUNCTION,
    FJS_T_ARRAY,
    FJS_T_PROXY,
    FJS_T_WRAPPER,        /* String / Number / Boolean / Symbol / BigInt objects */
    FJS_T_ERROR,
    FJS_T_DATE,
    FJS_T_REGEXP,
    FJS_T_MAP,
    FJS_T_SET,
    FJS_T_WEAKMAP,
    FJS_T_WEAKSET,
    FJS_T_WEAKREF,
    FJS_T_FINREG,
    FJS_T_PROMISE,
    FJS_T_GENERATOR,
    FJS_T_ARRAYBUFFER,
    FJS_T_TYPEDARRAY,
    FJS_T_DATAVIEW,
    FJS_T_HOST,
    FJS_T_MODULE_NAMESPACE
};

struct FjsCell {
    unsigned char type;
    unsigned char gc;       /* FJS_GC_* bits */
    unsigned char flags;    /* type specific */
    unsigned char flags2;
    unsigned short hdr_size;
};


static inline int fjs_is_cell(JSValue v, int type) {
    FjsCell *c;
    if (!JS_IS_PTR(v)) {
        return 0;
    }
    c = (FjsCell *)JS_PTR(v);
    return c->type == type;
}

/* gc bits */
#define FJS_GC_WHITE 0
#define FJS_GC_GREY 1
#define FJS_GC_BLACK 2
#define FJS_GC_COLOR 3
#define FJS_GC_OLD 4        /* promoted / tenured */
#define FJS_GC_ALLOCATED 8  /* not on the free list */
#define FJS_GC_KEPT 16      /* survivor counter, bit 0 */
#define FJS_GC_KEPT2 32     /* survivor counter, bit 1 */
#define FJS_GC_FINALIZER 64 /* registered in a FinalizationRegistry */
#define FJS_GC_REMEMBERED 128 /* old cell in the generational remembered set */

#define FJS_CELL(v) ((FjsCell *)JS_PTR(v))
#define FJS_CELL_TYPE(v) (FJS_CELL(v)->type)
/* Values below FJS_T_FIRST_OBJECT that are pointers: strings, symbols,
 * bigints and internal cells. */
#define JS_IS_OBJECT(v) (JS_IS_PTR(v) && FJS_CELL(v)->type >= FJS_T_FIRST_OBJECT)
#define JS_IS_STRING(v) (JS_IS_PTR(v) && FJS_CELL(v)->type == FJS_T_STRING)
#define JS_IS_SYMBOL(v) (JS_IS_PTR(v) && FJS_CELL(v)->type == FJS_T_SYMBOL)
#define JS_IS_BIGINT(v) (JS_IS_PTR(v) && FJS_CELL(v)->type == FJS_T_BIGINT)
#define JS_IS_CELL_TYPE(v, t) (JS_IS_PTR(v) && FJS_CELL(v)->type == (t))

/* ====================================================================== */
/* Shapes                                                                 */
/* ====================================================================== */

#define PROP_WRITABLE 1
#define PROP_ENUMERABLE 2
#define PROP_CONFIGURABLE 4
#define PROP_ACCESSOR 8
#define PROP_DEFAULT (PROP_WRITABLE | PROP_ENUMERABLE | PROP_CONFIGURABLE)

struct FjsShapeProp {
    u32 key;        /* key id */
    u8 attrs;
    u8 kind;        /* 0 = data, 1 = accessor */
    u16 slot;
};


struct FjsTransition {
    FjsTransition *next;
    u32 key;
    u8 attrs;
    u8 kind;
    FjsShape *child;
};

/* Property arrays are immutable once a shape exists: a child shape copies
 * its parent's entries and appends one. Transitions are cached on the
 * parent as a small hash chain keyed by (key, attributes, kind). */
struct FjsShape {
    u32 refcount;        /* objects using it plus children holding it as prev */
    u32 prop_count;
    u32 prop_capacity;
    u32 transition_count;
    FjsShape *prev;
    FjsTransition **tbuckets;   /* FJS_SHAPE_BUCKETS chains, NULL until needed */
    FjsShapeProp *props;        /* prop_count entries, allocated with the shape */
    u8 is_unique;       /* never shared: dictionary objects, attribute changes */
    u8 is_proto;        /* used as a prototype (tracked for cache invalidation) */
    u8 pad[2];
    u32 epoch;          /* bumped when a property is added/removed/changed */
};

#define FJS_SHAPE_BUCKETS 8

/* A Property Descriptor (ECMA-262 6.2.6). has_* tell which fields are
 * present; is_accessor selects the accessor interpretation. */
typedef struct FjsPropDesc {
    JSValue value;
    JSValue getter;
    JSValue setter;
    u8 has_value, has_get, has_set, has_writable, has_enumerable, has_configurable;
    u8 writable, enumerable, configurable;
    u8 is_accessor;
    u8 is_generic;      /* neither data nor accessor fields present */
} FjsPropDesc;

/* Where an own property lives. */
typedef struct FjsPropSlot {
    u8 kind;        /* 0 data, 1 accessor */
    u8 attrs;
    u16 pad;
    u32 index;      /* shape property index / dictionary entry */
} FjsPropSlot;

/* Growable list of key ids. */
typedef struct FjsKeyList {
    u32 *keys;
    u32 count;
    u32 capacity;
} FjsKeyList;

/* Key ids index the VM key table (strings and symbols). */
struct FjsKeyTable {
    u32 count;
    u32 capacity;
    JSValue *keys;      /* GC-rooted strings / symbols */
    u32 *index;         /* hash table: bucket -> key id + 1, 0 empty */
    u32 index_mask;
    u32 *elem_index;    /* array index for canonical index strings, else FJS_KEY_NOT_INDEX */
    u32 small_index[256];   /* keys of "0".."255", 0 when not interned yet */
};

#define FJS_KEY_NOT_INDEX 0xffffffffu
#define FJS_MAX_ARRAY_INDEX 0xfffffffeu   /* 2^32 - 2: the largest array index */


/* ====================================================================== */
/* Strings, symbols, bigints                                              */
/* ====================================================================== */

#define STR_LATIN1 1
#define STR_UTF16 2
#define STR_ROPE 4
#define STR_SUBSTRING 8
#define STR_EXTERNAL 16    /* flat data lives in a malloc'd buffer */
#define STR_HASH_VALID 32
#define STR_KIND_MASK 31
#define STR_IS_FLAT(f) (((f) & (STR_ROPE | STR_SUBSTRING)) == 0)
#define FJS_STRING_MAX_LENGTH 0x0fffff00u   /* 2^28 - 256 code units */
#define FJS_ROPE_MAX_DEPTH 32


struct FjsString {
    FjsCell cell;
    u32 length;     /* code units */
    u32 hash;
    u32 key_id;     /* 0 = not an atom */
    u8 depth;       /* rope depth */
    union {
        u8 *lat;
        u16 *u16;
        struct { FjsString *left; FjsString *right; } rope;
        struct { FjsString *parent; u32 offset; u32 pad; } sub;
    } u;
    /* inline data follows for flat strings */
};

struct FjsSymbol {
    FjsCell cell;
    u32 hash;
    u32 key_id;
    JSValue description;  /* string or undefined */
    u8 flags;             /* SYM_* */
};

#define SYM_WELLKNOWN 1
#define SYM_PRIVATE 2
#define SYM_REGISTERED 4
#define SYM_KEY_PERMANENT 8

struct FjsBigInt {
    FjsCell cell;
    u32 n_limbs;
    u32 sign;
    u64 limbs[1];    /* little endian; n_limbs entries, allocated with the cell */
};

#define FJS_BIGINT_MAX_BITS (1ULL << 26)

/* ====================================================================== */
/* Environments                                                           */
/* ====================================================================== */

#define ENV_DECLARATIVE 0
#define ENV_OBJECT 1      /* with */
#define ENV_GLOBAL_LEX 2  /* script / module level lexical environment */


/* Shared description of a declarative environment layout: names of slots. */
struct FjsScopeDesc {
    u32 refcount;
    u32 count;
    u32 capacity;
    u32 *names;    /* key ids; may grow for direct eval */
    u8 is_function_var_scope; /* direct eval may add var bindings here */
    u8 is_global_lex;
};

struct FjsEnv {
    FjsCell cell;
    FjsEnv *parent;
    FjsObject *with_obj;    /* ENV_OBJECT */
    FjsScopeDesc *desc;     /* ENV_DECLARATIVE / ENV_GLOBAL_LEX */
    JSValue *slots;
    u32 n_slots;
    u32 capacity;
    u8 kind;
    u8 slots_inline;
    u8 pad[2];
    JSValue inline_slots[1];
};

/* ====================================================================== */
/* Property storage                                                       */
/* ====================================================================== */

struct FjsAccessor {
    FjsCell cell;
    JSValue getter;  /* function or undefined */
    JSValue setter;
};

struct FjsDict {
    FjsCell cell;
    u32 capacity;
    u32 count;
    u32 *keys;       /* open addressing: key id or 0 for an empty bucket */
    JSValue *values; /* value or FjsAccessor* */
    u8 *attrs;       /* PROP_* ; kind in bit PROP_ACCESSOR */
    u32 *order;      /* key ids in creation order; 0 marks a deleted entry */
    u32 order_count;
    u32 order_capacity;
};

#define ELEM_PACKED_ANY 0
#define ELEM_HOLEY_ANY 1
#define ELEM_PACKED_I32 2
#define ELEM_HOLEY_I32 3
#define ELEM_PACKED_F64 4
#define ELEM_HOLEY_F64 5
#define ELEM_DICT 6
#define ELEM_EMPTY 7     /* no storage: length 0 */
#define ELEM_IS_HOLEY(k) (((k) & 1) != 0 && (k) <= ELEM_HOLEY_F64)
#define ELEM_IS_PACKED(k) ((k) == ELEM_PACKED_ANY || (k) == ELEM_PACKED_I32 || (k) == ELEM_PACKED_F64)

struct FjsElements {
    FjsCell cell;
    u8 kind;
    u8 pad[3];
    u32 length;
    u32 capacity;
    JSValue data[1];
};

struct FjsElemDictEntry {
    JSValue value;
    u32 index;
    u8 attrs;
    u8 state;   /* 0 empty, 1 used, 2 deleted */
    u8 pad[2];
};

/* Dictionary elements share the FjsElements header (kind == ELEM_DICT) so
 * that FjsObject.elements can point at either storage. */
struct FjsElemDict {
    FjsCell cell;
    u8 kind;
    u8 pad[3];
    u32 length;        /* unused */
    u32 capacity;      /* power of two */
    u32 count;
    u32 tombstones;
    FjsElemDictEntry *entries;
};
#define FJS_EL_DICT(el) ((FjsElemDict *)(el))
#define FJS_EL_IS_DICT(el) ((el) != 0 && (el)->kind == ELEM_DICT)

/* Offset of a field inside its struct (portable offsetof). */
#define FJS_OFFSETOF(type, field) ((u32)(unsigned long)&((type *)0)->field)

/* ====================================================================== */
/* Objects                                                                */
/* ====================================================================== */

#define OBJ_EXTENSIBLE 1
#define OBJ_DICTIONARY 2
#define OBJ_ARRAY 4
#define OBJ_CALLABLE 8
#define OBJ_CONSTRUCTOR 16
#define OBJ_SPECIAL_PROTO 32 /* mapped arguments object (OBJ_MAPPED_ARGUMENTS) */
#define OBJ_HOST 64
#define OBJ_FROZEN_SEALED_TRACK 128
#define OBJ_TYPED_ARRAY 256
#define OBJ_NAMESPACE 512   /* module namespace exotic */
#define OBJ_UNSCOPABLES 1024
#define OBJ_STRING_WRAPPER 2048
#define OBJ_PROXY_REVOKED 4096
#define OBJ_MAP_KEY_ITER 8192
#define OBJ_GENERATOR_DONT_TRACK 16384
#define OBJ_ARGUMENTS (1u << 18) /* arguments object (mapped or unmapped) */

struct FjsObject {
    FjsCell cell;
    FjsShape *shape;
    FjsObject *proto;
    FjsElements *elements;
    JSValue *slots;
    FjsDict *dict;
    u32 slot_capacity;
    u32 flags;
};

#define FJS_OBJ(v) ((FjsObject *)JS_PTR(v))
#define FJS_INLINE_SLOTS(o) ((JSValue *)((char *)(o) + (o)->cell.hdr_size))
#define FJS_HAS_INLINE(o) ((o)->slots == FJS_INLINE_SLOTS(o))

struct FjsFunction {
    FjsObject obj;
    struct FjsCodeBlock *code;
    FjsEnv *env;
    JSValue home_object;
    FjsBuiltin native;        /* NULL for ECMAScript functions */
    void *host_data;
    JSValue bound_target;       /* function or Proxy */
    JSValue bound_this;
    JSValue *bound_args;
    u32 bound_argc;
    u32 fn_flags;
    u32 exec_count;     /* per-closure execution counter for tiering */
};

#define FN_STRICT 1
#define FN_ARROW 2
#define FN_CLASS_CTOR 3
#define FN_ASYNC 4
#define FN_GENERATOR 5
#define FN_HAS_PROTOTYPE 6
#define FN_NAME_IS_KEY 7
#define FN_BOUND 8
#define FN_CLASS_FIELD_INIT 9
#define FN_IS_ASYNC_ARROW 10
#define FN_NO_PROTOTYPE 11
#define FN_GETTER 12
#define FN_SETTER 13
#define FN_METHOD 14
#define FN_IS_METHOD 15
#define FN_CLASS_STATIC 16
#define FN_REVOKED 17

/* fn_flags bits (1 << FN_*) */
#define FJS_FN_STRICT (1u << FN_STRICT)
#define FJS_FN_ARROW (1u << FN_ARROW)
#define FJS_FN_CLASS_CTOR (1u << FN_CLASS_CTOR)
#define FJS_FN_ASYNC (1u << FN_ASYNC)
#define FJS_FN_GENERATOR (1u << FN_GENERATOR)
#define FJS_FN_BOUND (1u << FN_BOUND)

#define FJS_FUNCTION(v) ((FjsFunction *)JS_PTR(v))

struct FjsArray {
    FjsObject obj;
    u32 length;        /* [[ArrayLength]] */
    u32 length_attrs;  /* PROP_WRITABLE while "length" is writable */
};

struct FjsProxy {
    FjsObject obj;
    JSValue target;
    JSValue handler;
    u32 revoked;
};

struct FjsDate {
    FjsObject obj;
    double time_value;
};

struct FjsRegExp {
    FjsObject obj;
    JSValue source;
    JSValue flags;
    struct FjsRegExpData *data;
    u32 lastIndex;       /* kept in sync with the lastIndex property slot */
    u32 pad;
};

struct FjsMapEntry {
    JSValue key;
    JSValue value;
    u32 hash;
    u8 state;   /* 0 empty, 1 used, 2 deleted */
    u8 pad[3];
};

struct FjsMapData {
    FjsCell cell;
    u32 capacity;
    u32 count;
    u32 tombstones;
    u32 size;            /* live entries (iteration order) */
    FjsMapEntry *entries; /* hash storage */
    u32 *order;          /* entry indexes in insertion order */
    u8 pad[4];
};

struct FjsWeakData {
    FjsCell cell;
    u32 capacity;
    u32 count;
    JSValue *keys;   /* weak object keys; symbol keys are held strongly */
    JSValue *values; /* mapped values, or FjsCellRecord* for a registry */
    u8 *states;      /* 0 empty, 1 used, 2 deleted */
    u8 is_set;       /* WeakSet: no values */
    u8 is_registry;  /* FinalizationRegistry cells */
    u8 pad[2];
};

struct FjsWeakRef {
    FjsObject obj;
    JSValue target;
};

struct FjsFinalizationRegistry {
    FjsObject obj;
    JSValue cleanup_callback;
    FjsWeakData *cells;   /* key = target, value = FjsCellRecord cell (held value + token) */
    u32 pad;
};

struct FjsCellRecord {
    FjsCell cell;
    JSValue held_value;
    JSValue unregister_token; /* undefined or object/symbol */
    JSValue target;           /* also stored in cells for clearing */
};

struct FjsPromise {
    FjsObject obj;
    u8 state;        /* 0 pending, 1 fulfilled, 2 rejected */
    u8 handled;
    u16 pad;
    JSValue result;
    struct FjsPromiseReaction *reactions;
    u32 is_handled_without_rejection;
};

struct FjsPromiseReaction {
    FjsCell cell;
    JSValue handler;      /* function or undefined (throw/identity) */
    JSValue capability;   /* promise resolving functions pair (FjsObject) */
    struct FjsPromiseReaction *next;
    u8 kind;              /* 0 fulfill, 1 reject */
};

struct FjsGenerator {
    FjsObject obj;
    struct FjsFrameStorage *storage; /* NULL once completed */
    u8 state;             /* GEN_* */
    u8 pad;
    u16 pad2;
};

typedef struct FjsMap {
    FjsObject obj;
    FjsMapData *data;
} FjsMap;

typedef struct FjsWeakMap {
    FjsObject obj;
    FjsWeakData *data;
} FjsWeakMap;

typedef struct FjsPrimitiveWrapper {
    FjsObject obj;
    JSValue value;
} FjsPrimitiveWrapper;

typedef struct FjsModuleNamespace {
    FjsObject obj;
    FjsModuleRecord *record;
} FjsModuleNamespace;

#define GEN_SUSPENDED_START 0
#define GEN_SUSPENDED_YIELD 1
#define GEN_RUNNING 2
#define GEN_COMPLETED 3
#define GEN_EXECUTING 4

struct FjsFrameStorage {
    FjsCell cell;
    u32 pc;
    u32 n_regs;
    JSValue *regs;     /* points to inline area */
    FjsEnv *env;
    JSValue callee;
    JSValue new_target;
    u32 argc;
    u32 pad;
    JSValue data[1];
};

struct FjsArrayBuffer {
    FjsObject obj;
    struct FjsBuffer *buffer;
    u32 byte_length;
    u8 detached;
    u8 shared;
    u8 pad[2];
};

struct FjsBuffer {
    FjsCell cell;
    u8 *data;
    u32 size;
    u32 pad;
    u32 refcount;
    u32 pad2;
};

struct FjsTypedArray {
    FjsObject obj;
    FjsArrayBuffer *buffer;
    u8 *data;         /* NULL when detached or out of bounds */
    u32 byte_offset;
    u32 byte_length;
    u32 length;
    u32 elem_size;
    u8 kind;          /* TA_* */
    u8 is_length_tracking;
    u8 is_backed_by_rab;
    u8 pad;
};

struct FjsDataView {
    FjsObject obj;
    FjsArrayBuffer *buffer;
    u8 *data;
    u32 byte_offset;
    u32 byte_length;
    u32 pad;
};

struct FjsIterator {
    FjsCell cell;
    JSValue iterator;   /* the iterator object */
    JSValue next;       /* next method */
    u8 is_async;
    u8 done;
    u16 pad;
};

struct FjsForInIter {
    FjsCell cell;
    JSValue *keys;    /* strings */
    u32 count;
    u32 index;
};

struct FjsDescList {
    FjsCell cell;
    u32 count;
    u32 pad;
    JSValue items[1];   /* triples: key, value-or-accessor, attrs-as-int */
};

struct FjsStackTrace {
    FjsCell cell;
    struct FjsStackTrace *next;
    JSValue function_name; /* string or undefined */
    JSValue filename;      /* string */
    u32 line;
    u32 column;
};

/* Mapped arguments object: own index properties alias parameter slots of the
 * function environment (the [[ParameterMap]] of the specification). */
typedef struct FjsArgumentsObject {
    FjsObject obj;
    FjsEnv *env;            /* only mapped objects */
    u32 *slots;             /* env slot per mapped index, ARGS_NOT_MAPPED once unMapped */
    u32 count;
} FjsArgumentsObject;

typedef struct FjsErrorObject {
    FjsObject obj;
    struct FjsStackTrace *stack_trace;   /* innermost frame first, may be NULL */
} FjsErrorObject;

struct FjsHostData {
    const FjsHostObjectClass *cls;
    void *user_data;
    JSValue prototype;
};

struct FjsHostObject {
    FjsObject obj;
    FjsHostData *host;
};

/* ====================================================================== */
/* Bytecode                                                               */
/* ====================================================================== */

#define FJS_OP_LIST(X) \
    X(MOVE, 2) X(LOAD_CONST, 2) X(LOAD_INT, 2) X(LOAD_UNDEF, 1) X(LOAD_NULL, 1) \
    X(LOAD_TRUE, 1) X(LOAD_FALSE, 1) X(LOAD_EMPTY, 1) X(LOAD_HOLE, 1) X(LOAD_KEY, 2) \
    X(LOAD_ENV, 3) X(STORE_ENV, 3) X(LOAD_ENV_TDZ, 3) X(INIT_ENV, 3) \
    X(LOAD_GLOBAL, 3) X(STORE_GLOBAL, 3) X(LOAD_NAME, 2) X(STORE_NAME, 2) \
    X(TYPEOF_NAME, 2) X(DELETE_NAME, 2) X(NEW_ENV, 1) X(PUSH_WITH, 1) X(POP_WITH, 0) \
    X(LOAD_PROP, 4) X(STORE_PROP, 4) X(LOAD_PROP_ID, 4) X(STORE_PROP_ID, 4) \
    X(LOAD_ELEM, 4) X(STORE_ELEM, 4) X(DEFINE_PROP, 4) X(DEFINE_PROP_ID, 4) \
    X(DEFINE_GETTER_ID, 4) X(DEFINE_SETTER_ID, 4) X(DEFINE_GETTER, 4) X(DEFINE_SETTER, 4) \
    X(DELETE_PROP, 3) X(DELETE_PROP_ID, 3) X(IN, 3) X(INSTANCEOF, 3) \
    X(LOAD_SUPER, 4) X(STORE_SUPER, 4) X(LOAD_SUPER_ELEM, 3) X(STORE_SUPER_ELEM, 3) \
    X(LOAD_THIS, 1) X(NEW_OBJECT, 1) X(NEW_OBJECT_PROTO, 2) X(SET_PROTO, 2) \
    X(NEW_ARRAY, 3) X(ARRAY_PUSH, 2) X(SPREAD_PUSH, 2) X(COPY_OWN_PROPERTIES, 2) \
    X(NEW_CLOSURE, 2) X(NEW_REGEXP, 2) X(NEW_PRIVATE, 2) X(SET_HOME, 2) \
    X(DEFINE_METHOD_ID, 4) X(DEFINE_METHOD, 4) X(GET_SUPER_PROTO, 2) X(CLASS_LINK, 2) \
    X(INIT_FIELDS, 1) X(TO_PROPERTY_KEY, 2) \
    X(CALL, 5) X(CALL_METHOD, 6) X(CALL_SPREAD, 4) X(CONSTRUCT, 5) X(CONSTRUCT_SPREAD, 4) \
    X(CALL_DIRECT_EVAL, 4) X(NEW_ARGUMENTS, 1) X(LOAD_IMPORT_META, 1) X(IMPORT_CALL, 4) \
    X(LOAD_MODULE_NAMESPACE, 2) X(RETURN, 1) X(THROW, 1) X(LOAD_EXCEPTION, 1) \
    X(ADD, 3) X(SUB, 3) X(MUL, 3) X(DIV, 3) X(MOD, 3) X(POW, 3) \
    X(NEG, 2) X(POS, 2) X(BITNOT, 2) X(NOT, 2) \
    X(BWAND, 3) X(BWOR, 3) X(BWXOR, 3) X(SHL, 3) X(SHR, 3) X(USHR, 3) \
    X(LT, 3) X(LE, 3) X(GT, 3) X(GE, 3) X(EQ, 3) X(NE, 3) X(SEQ, 3) X(SNE, 3) \
    X(INC, 2) X(DEC, 2) X(TYPEOF, 2) X(TO_NUMERIC, 2) X(TO_BOOLEAN, 2) \
    X(GET_ITERATOR, 2) X(ITER_NEXT, 4) X(ITER_CLOSE, 2) X(ITER_GET_DONE, 2) X(ITER_GET_VALUE, 2) \
    X(FOR_IN_BEGIN, 2) X(FOR_IN_NEXT, 3) X(FOR_IN_CHECK, 2) \
    X(AWAIT, 2) X(YIELD, 2) X(RESUME_DISPATCH, 3) X(ASYNC_ITER_HINT, 0) \
    X(JUMP, 1) X(JUMP_IF_TRUE, 2) X(JUMP_IF_FALSE, 2) X(JUMP_IF_INT_EQ, 3) X(JUMP_IF_NOT_EMPTY, 2) \
    X(LOOP, 1) X(THROW_ERROR, 3) X(THROW_REF, 2) X(DEBUGGER, 0) X(NOP, 1) X(END, 0)

enum FjsOpcode {
#define FJS_OP_ENUM(name, n) FJS_OP_##name,
    FJS_OP_LIST(FJS_OP_ENUM)
#undef FJS_OP_ENUM
    FJS_OP_COUNT
};

/* Instruction encoding: opcode byte, then N 32-bit little-endian operands.
 * Byte offsets are absolute within the code block. */
u8 fjs_op_operands(u32 op);

static inline u32 fjs_read_u32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

#define FJS_OP(pc) (*(pc))
#define FJS_ARG(pc, n) fjs_read_u32((pc) + 1 + 4 * (n))
#define FJS_OP_SIZE(op) ((u32)(1 + 4 * (int)fjs_op_operands(op)))

struct FjsHandler {
    u32 start;
    u32 end;
    u32 handler;
    u32 line;
};

struct FjsResumePoint {
    u32 yield_pc;     /* pc of the YIELD / AWAIT op */
    u32 resume_pc;    /* pc to continue at */
};


struct FjsIC {
    /* inline cache entry: shape -> slot, or shape + holder -> slot */
    FjsShape *shape;
    FjsShape *holder_shape;
    FjsObject *holder;
    JSValue cached_value;
    u32 offset;
    u32 epoch;
    u8 kind;    /* FJS_IC_* */
    u8 state;
    u16 pad;
    u64 counter;
};

#define FJS_IC_PROP_LOAD 1
#define FJS_IC_PROP_STORE 2
#define FJS_IC_ELEM_LOAD 3
#define FJS_IC_ELEM_STORE 4
#define FJS_IC_GLOBAL_LOAD 5
#define FJS_IC_GLOBAL_STORE 6
#define FJS_IC_SUPER_LOAD 7
#define FJS_IC_CALL_METHOD 8
#define FJS_IC_EMPTY 0
#define FJS_IC_MONO 1
#define FJS_IC_POLY 2
#define FJS_IC_MEGAMORPHIC 3
#define FJS_IC_MISS 4

/* code flags */
#define CODE_STRICT 1
#define CODE_GENERATOR 2
#define CODE_ASYNC 4
#define CODE_NEEDS_ENV 8
#define CODE_USES_ARGUMENTS 16
#define CODE_SIMPLE_PARAMS 32
#define CODE_HAS_PARAM_EXPRS 64
#define CODE_HAS_DIRECT_EVAL 128
#define CODE_HAS_WITH 256
#define CODE_MAPPED_ARGS 512
#define CODE_CLASS_CTOR 1024
#define CODE_DERIVED_CTOR 2048
#define CODE_ARROW 4096
#define CODE_METHOD 8192
#define CODE_GETTER 16384
#define CODE_SETTER 32768
#define CODE_CLASS_FIELD_INIT 65536
#define CODE_CLASS_STATIC 131072
#define CODE_CLASS_STATIC_INIT 262144
#define CODE_MODULE 524288
#define CODE_SCRIPT 1048576
#define CODE_EVAL 2097152
#define CODE_THIS_TDZ 4194304   /* this starts EMPTY (derived constructor) */
#define CODE_HAS_SUPER_CALL 8388608
#define CODE_USES_NEW_TARGET 16777216
#define CODE_TOPLEVEL_AWAIT 33554432
#define CODE_ASYNC_ITER 67108864
#define CODE_FUNCTION_KIND_MASK (CODE_MODULE | CODE_SCRIPT | CODE_EVAL)


struct FjsCodeBlock {
    FjsCell cell;
    FjsExecutable *exec;
    u8 *bytes;
    u32 length;
    u32 src_start;      /* offsets into exec->source */
    u32 src_end;
    u32 first_line;
    u32 first_column;
    u32 name_key;       /* key id of the function name, 0 = none */
    JSValue *consts;
    u32 n_consts;
    FjsCodeBlock **children;
    u32 n_children;
    FjsHandler *handlers;
    u32 n_handlers;
    FjsResumePoint *resume_points;
    u32 n_resume_points;
    FjsIC *ics;
    u32 n_ics;
    u32 *line_pcs;      /* sorted pcs */
    u32 *line_numbers;
    u32 n_lines;
    FjsScopeDesc *scope;  /* env slot names, NULL if none */
    u32 *var_names;       /* eval: hoisted var names (key ids) */
    u32 n_var_names;
    u32 n_params;
    u32 n_locals;      /* register-backed variables */
    u32 n_env_slots;
    u32 n_regs;
    u32 strict_mode_registers; /* unused */
    u32 flags;
    u32 kind;          /* CK_* */
    u32 param_start;   /* usually 1 */
    u32 this_register;
    u32 expected_length;  /* Function "length": parameters before the first default/rest */
    u32 pad;
    /* runtime */
    void *jit_code;        /* compiled entry point */
    struct FjsJitCode *jit_owner;
    u32 jit_version;
    u32 tier;
    u32 exec_count;
    u32 pad2;
};

enum FjsCodeKind {
    CK_FUNCTION = 0,
    CK_ARROW,
    CK_METHOD,
    CK_GETTER,
    CK_SETTER,
    CK_CLASS_METHOD,
    CK_CLASS_FIELD_INIT,
    CK_CLASS_STATIC_INIT,
    CK_CONSTRUCTOR,
    CK_SCRIPT,
    CK_MODULE,
    CK_EVAL
};

struct FjsExecutable {
    FjsCell cell;
    char *filename;      /* malloc, UTF-8 */
    u8 *source;          /* malloc, UTF-16? no: raw UTF-8 */
    u32 source_len;
    u32 refcount;
    FjsCodeBlock **blocks;
    u32 n_blocks;
    struct FjsModuleRecord *module;
    struct FjsExecutable *next;   /* VM list of executables (GC roots) */
    struct FjsExecutable *prev;
    u8 is_eval;
};

/* ====================================================================== */
/* Call frames                                                            */
/* ====================================================================== */

#define FRAME_RESUME_NONE 0
#define FRAME_RESUME_THROW 1
#define FRAME_RESUME_RETURN 2


struct FjsCallFrame {
    FjsCallFrame *caller;
    FjsFunction *callee;
    FjsCodeBlock *code;
    JSValue *regs;
    const u8 *pc;
    FjsEnv *env;
    JSValue new_target;
    const JSValue *args;      /* actual arguments (caller registers or a stack copy) */
    FjsFrameStorage *storage; /* generator/async saved state owner */
    FjsObject *generator;     /* generator object when running its body */
    FjsObject *result_promise; /* async function result promise */
    u32 argc;
    u32 reg_base;
    u8 resume_kind;
    u8 is_construct_call;
    u8 in_handler;
    u8 pad;
};

/* ====================================================================== */
/* Modules                                                                */
/* ====================================================================== */

struct FjsModuleRequest {
    u32 specifier;   /* key id */
    u32 resolved;    /* key id of the resolved name, 0 = unresolved */
};

struct FjsModuleBinding {
    u32 name;            /* key id of the export name */
    u32 local_name;      /* key id of the local variable */
    u8 kind;             /* MB_* */
    u8 pad[3];
};

#define MB_LOCAL 0
#define MB_INDIRECT 1
#define MB_STAR 2

struct FjsModuleImportEntry {
    u32 import_name;   /* key id, or 0 for namespace */
    u32 local_name;    /* key id */
    u32 module_request; /* index into requests */
    u8 is_namespace;
    u8 pad[3];
};

struct FjsModuleExportEntry {
    u32 export_name;
    u32 import_name;    /* for indirect: name in the requested module */
    u32 local_name;
    u32 module_request;
    u8 kind;
    u8 pad[3];
};

struct FjsModuleRecord {
    FjsCell cell;
    FjsExecutable *exec;
    FjsCodeBlock *code;
    char *resolved_name;
    u32 state;              /* MS_* */
    FjsModuleRequest *requests;
    u32 n_requests;
    FjsModuleImportEntry *imports;
    u32 n_imports;
    FjsModuleExportEntry *exports;  /* local exports */
    u32 n_exports;
    FjsModuleExportEntry *indirects; /* indirect + star exports */
    u32 n_indirects;
    struct FjsModuleRecord **dependencies;
    u32 n_dependencies;
    FjsObject *namespace_object; /* module namespace exotic object */
    FjsEnv *env;
    JSValue evaluation_error;
    FjsObject *top_level_capability;
    FjsObject *async_generator_object;
    u8 has_tla;
    u8 pad[3];
    struct FjsModuleRecord *next;
};

#define MS_UNLINKED 0
#define MS_LINKING 1
#define MS_LINKED 2
#define MS_EVALUATING 3
#define MS_EVALUATED 4
#define MS_EVALUATING_ASYNC 5
#define MS_EVALUATING_ERROR 6

/* ====================================================================== */
/* Jobs                                                                   */
/* ====================================================================== */


typedef void (*FjsJobFunc)(FjsVM *vm, FjsJob *job);

struct FjsJob {
    FjsCell cell;
    FjsJobFunc func;
    JSValue a, b, c, d;
    FjsJob *next;
};

struct FjsMacrotask {
    FjsTaskCallback callback;
    void *user_data;
    struct FjsMacrotask *next;
};

/* ====================================================================== */
/* Garbage collector                                                      */
/* ====================================================================== */

#define FJS_BLOCK_SIZE 16384
#define FJS_BLOCK_HEADER 64
#define FJS_NUM_SIZE_CLASSES 21

struct FjsBlock {
    struct FjsBlock *next;
    struct FjsBlock *prev;
    u32 cell_size;      /* payload bytes per cell */
    u32 cell_count;
    u32 free_head;      /* index of first free cell, or FJS_NO_FREE */
    u32 live_count;     /* allocated cells */
    u32 young_count;    /* allocated cells that are not tenured yet */
    u32 raw_size;       /* malloc size, for freeing */
    u32 sweep_seq;      /* gc_seq of the cycle that last swept this block */
    u8 is_large;        /* one cell of arbitrary size, never in a size class list */
    u8 created_in_cycle;/* created while a major cycle was in progress */
    u8 pad[2];
    /* cells follow at +FJS_BLOCK_HEADER */
};

#define FJS_NO_FREE 0xffffffffu

struct FjsHandleEntry {
    void *slot;    /* JSValue* or FjsCell** */
    u8 kind;       /* 0 = JSValue slot, 1 = cell pointer slot */
};

struct FjsPersistent {
    struct FjsPersistent *next;
    JSValue value;
    u32 count;
};

struct FjsJitCode;

enum FjsGcState {
    GC_IDLE = 0,
    GC_MARKING,
    GC_SWEEPING
};

/* ====================================================================== */
/* Intrinsics                                                             */
/* ====================================================================== */

#define FJS_INTR_OBJECTS(X) \
    X(object_prototype) X(function_prototype) X(array_prototype) X(string_prototype) X(number_prototype) \
    X(boolean_prototype) X(symbol_prototype) X(bigint_prototype) X(error_prototype) X(regexp_prototype) \
    X(date_prototype) X(map_prototype) X(set_prototype) X(weakmap_prototype) X(weakset_prototype) \
    X(weakref_prototype) X(finalization_registry_prototype) X(promise_prototype) X(generator_prototype) X(generator_function_prototype) \
    X(async_generator_prototype) X(async_generator_function_prototype) X(array_iterator_prototype) X(string_iterator_prototype) X(map_iterator_prototype) \
    X(set_iterator_prototype) X(regexp_string_iterator_prototype) X(arraybuffer_prototype) X(sharedarraybuffer_prototype) X(dataview_prototype) \
    X(typedarray_prototype) X(arguments_prototype) X(module_namespace_prototype) X(async_iterator_prototype) X(iterator_prototype) \
    X(object_function) X(function_function) X(array_function) X(string_function) X(number_function) \
    X(boolean_function) X(symbol_function) X(bigint_function) X(regexp_function) X(date_function) \
    X(map_function) X(set_function) X(weakmap_function) X(weakset_function) X(weakref_function) \
    X(finalization_registry_function) X(promise_function) X(generator_function) X(async_function_prototype) X(async_generator_function) \
    X(arraybuffer_function) X(sharedarraybuffer_function) X(dataview_function) X(iterator_proxy_prototype) X(async_iterator_proxy_prototype) \
    X(eval_function) X(throw_type_error) X(array_from) X(promise_resolve) X(promise_then) \
    X(async_iterator_proto_async_iterator) X(object_tostring) X(array_prototype_values)
#define FJS_INTR_SYMBOLS(X) \
    X(sym_iterator) X(sym_async_iterator) X(sym_tostringtag) X(sym_has_instance) X(sym_species) \
    X(sym_is_concat_spreadable) X(sym_unscopables) X(sym_match) X(sym_match_all) X(sym_replace) \
    X(sym_search) X(sym_split) X(sym_to_primitive) X(sym_dispose) X(sym_async_dispose) \
    X(sym_metadata) X(sym_field_init) X(sym_promise_capability) X(sym_already_resolved) X(sym_generator_brand) \
    X(sym_async_generator_brand) X(sym_iterated_string) X(sym_array_iterator) X(sym_map_iterator) X(sym_set_iterator) \
    X(sym_regexp_string_iterator) X(sym_forin_iter) X(sym_frozen) X(sym_source_text) X(sym_original_source) \
    X(sym_original_flags) X(sym_async_generator_queue) X(sym_state) X(sym_value) X(sym_done) \
    X(sym_error) X(sym_host_data)

enum FjsIntrinsicSymbol {
#define FJS_SYM_ENUM(name) FJS_SYM_##name,
    FJS_INTR_SYMBOLS(FJS_SYM_ENUM)
#undef FJS_SYM_ENUM
    FJS_SYM_COUNT
};

struct FjsIntrinsics {
#define FJS_INTR_FIELD(name) FjsObject *name;
    FJS_INTR_OBJECTS(FJS_INTR_FIELD)
#undef FJS_INTR_FIELD
    FjsObject *error_functions[16];
    FjsObject *error_prototypes[16];
    u32 sym_keys[FJS_SYM_COUNT];  /* key ids of the well-known symbols */
    FjsObject *typedarray_prototypes[13];
    FjsObject *typedarray_functions[13];
#define FJS_INTR_FIELD(name) FjsSymbol *name;
    FJS_INTR_SYMBOLS(FJS_INTR_FIELD)
#undef FJS_INTR_FIELD
    u32 error_count;
};

/* ====================================================================== */
/* VM                                                                     */
/* ====================================================================== */


/* Property names used by the engine itself; interned once per VM into
 * vm->wk[FJS_WK_<name>] so builtins avoid repeated hashing. */
#define FJS_WELL_KNOWN_KEYS(X) \
    X(length, "length") X(name, "name") X(prototype, "prototype") X(constructor, "constructor") X(value, "value") \
 X(enumerable, "enumerable") X(configurable, "configurable") X(writable, "writable") X(cause, "cause") \
    X(done, "done") X(next, "next") X(then, "then") X(message, "message") X(stack, "stack") X(to_string, "toString") \
    X(value_of, "valueOf") X(call, "call") X(apply, "apply") X(bind, "bind") X(push, "push") X(pop, "pop") \
    X(shift, "shift") X(unshift, "unshift") X(slice, "slice") X(splice, "splice") X(concat, "concat") X(join, "join") \
    X(index_of, "indexOf") X(last_index_of, "lastIndexOf") X(includes, "includes") X(starts_with, "startsWith") \
    X(ends_with, "endsWith") X(char_at, "charAt") X(char_code_at, "charCodeAt") X(code_point_at, "codePointAt") \
    X(from_char_code, "fromCharCode") X(from_code_point, "fromCodePoint") X(split, "split") X(substring, "substring") \
    X(substr, "substr") X(to_upper_case, "toUpperCase") X(to_lower_case, "toLowerCase") X(trim, "trim") \
    X(trim_start, "trimStart") X(trim_end, "trimEnd") X(pad_start, "padStart") X(pad_end, "padEnd") \
    X(repeat, "repeat") X(replace, "replace") X(replace_all, "replaceAll") X(search, "search") X(match, "match") \
    X(match_all, "matchAll") X(exec, "exec") X(test, "test") X(source, "source") X(flags, "flags") \
    X(last_index, "lastIndex") X(global, "global") X(ignore_case, "ignoreCase") X(multiline, "multiline") \
    X(sticky, "sticky") X(unicode, "unicode") X(dot_all, "dotAll") X(has_indices, "hasIndices") X(escape, "escape") \
    X(unescape, "unescape") X(parse_int, "parseInt") X(parse_float, "parseFloat") X(is_nan, "isNaN") \
    X(is_finite, "isFinite") X(to_string_radix, "toString") X(to_fixed, "toFixed") X(to_exponential, "toExponential") \
    X(to_precision, "toPrecision") X(to_locale_string, "toLocaleString") X(get, "get") X(set, "set") X(has, "has") \
    X(delete_property, "deleteProperty") X(own_keys, "ownKeys") \
    X(get_own_property_descriptor, "getOwnPropertyDescriptor") X(define_property, "defineProperty") \
    X(get_prototype_of, "getPrototypeOf") X(set_prototype_of, "setPrototypeOf") X(is_extensible, "isExtensible") \
    X(prevent_extensions, "preventExtensions") X(freeze, "freeze") X(is_frozen, "isFrozen") X(seal, "seal") \
    X(is_sealed, "isSealed") X(keys, "keys") X(entries, "entries") X(values, "values") X(for_each, "forEach") \
    X(map, "map") X(filter, "filter") X(reduce, "reduce") X(reduce_right, "reduceRight") X(some, "some") \
    X(every, "every") X(find, "find") X(find_index, "findIndex") X(find_last, "findLast") \
    X(find_last_index, "findLastIndex") X(fill, "fill") X(copy_within, "copyWithin") X(sort, "sort") \
    X(reverse, "reverse") X(flat, "flat") X(flat_map, "flatMap") X(compat, "at") X(iterator, "iterator") \
    X(async_iterator, "asyncIterator") X(to_primitive, "toPrimitive") X(to_string_tag, "toStringTag") \
    X(has_instance, "hasInstance") X(species, "species") X(is_concat_spreadable, "isConcatSpreadable") \
    X(unscopables, "unscopables") X(add, "add") X(clear, "clear") X(size, "size") X(get_of, "get") \
    X(get_or_insert, "getOrInsert") X(has_of, "has") X(deref, "deref") X(register_, "register") \
    X(unregister, "unregister") X(cleanup_some, "cleanupSome") X(finally_, "finally") X(all, "all") \
    X(all_settled, "allSettled") X(race, "race") X(any, "any") X(with_resolvers, "withResolvers") X(try_, "try") \
    X(resolve, "resolve") X(reject, "reject") X(return_, "return") X(throw_, "throw") X(byte_length, "byteLength") \
    X(byte_offset, "byteOffset") X(buffer, "buffer") X(detach, "detach") X(transfer, "transfer") \
    X(transfer_to_fixed_length, "transferToFixedLength") X(resizable, "resizable") \
    X(max_byte_length, "maxByteLength") X(grow, "grow") X(shrink, "shrink") X(get_float64, "getFloat64") \
    X(set_float64, "setFloat64") X(get_big_int64, "getBigInt64") X(set_big_int64, "setBigInt64") \
    X(get_uint8, "getUint8") X(set_uint8, "setUint8") X(get_int32, "getInt32") X(set_int32, "setInt32") \
    X(subarray, "subarray") X(get_index, "getIndex") X(set_index, "setIndex") X(get_uint8_clamped, "getUint8Clamped") \
    X(get_float32, "getFloat32") X(get_int8, "getInt8") X(get_uint16, "getUint16") X(get_int16, "getInt16") \
    X(get_uint32, "getUint32") X(get_big_uint64, "getBigUint64") X(set_big_uint64, "setBigUint64") \
    X(set_int8, "setInt8") X(set_uint16, "setUint16") X(set_int16, "setInt16") X(set_uint32, "setUint32") \
    X(set_float32, "setFloat32") X(get_big_int64_, "getBigInt64") X(now, "now") X(parse, "parse") X(utc, "UTC") \
    X(get_time, "getTime") X(get_full_year, "getFullYear") X(set_full_year, "setFullYear") X(get_month, "getMonth") \
    X(set_month, "setMonth") X(get_date, "getDate") X(set_date, "setDate") X(get_day, "getDay") \
    X(get_hours, "getHours") X(set_hours, "setHours") X(get_minutes, "getMinutes") X(set_minutes, "setMinutes") \
    X(get_seconds, "getSeconds") X(set_seconds, "setSeconds") X(get_milliseconds, "getMilliseconds") \
    X(set_milliseconds, "setMilliseconds") X(get_timezone_offset, "getTimezoneOffset") X(set_time, "setTime") \
    X(to_iso_string, "toISOString") X(to_json, "toJSON") X(to_date_string, "toDateString") \
    X(to_time_string, "toTimeString") X(get_utc_full_year, "getUTCFullYear") X(set_utc_full_year, "setUTCFullYear") \
    X(get_utc_month, "getUTCMonth") X(set_utc_month, "setUTCMonth") X(get_utc_date, "getUTCDate") \
    X(set_utc_date, "setUTCDate") X(get_utc_day, "getUTCDay") X(get_utc_hours, "getUTCHours") \
    X(set_utc_hours, "setUTCHours") X(get_utc_minutes, "getUTCMinutes") X(set_utc_minutes, "setUTCMinutes") \
    X(get_utc_seconds, "getUTCSeconds") X(set_utc_seconds, "setUTCSeconds") \
    X(get_utc_milliseconds, "getUTCMilliseconds") X(set_utc_milliseconds, "setUTCMilliseconds") \
    X(to_gmt_string, "toGMTString") X(to_utc_string, "toUTCString") X(get_year, "getYear") X(set_year, "setYear") \
    X(stringify, "stringify") X(raw, "raw") X(cooked, "cooked") X(arguments_, "arguments") X(caller, "caller") \
    X(callee, "callee") X(symbol, "Symbol") X(description, "description") X(key_for, "keyFor") \
    X(async_iterator_, "asyncIterator") X(symbol_species, "species") X(meta, "meta") X(url, "url") X(eval_, "eval") \
    X(target, "target") X(handler, "handler") X(revoke, "revoke") X(json, "json") \
    X(to_locale_upper_case, "toLocaleUpperCase") X(to_locale_lower_case, "toLocaleLowerCase") \
    X(locale_compare, "localeCompare") X(normalize, "normalize") X(encode_uri, "encodeURI") \
    X(encode_uri_component, "encodeURIComponent") X(decode_uri, "decodeURI") \
    X(decode_uri_component, "decodeURIComponent") X(bigint, "BigInt") X(as_int_n, "asIntN") X(as_uint_n, "asUintN") \
    X(to_locale_date_string, "toLocaleDateString") X(to_locale_time_string, "toLocaleTimeString") X(from, "from") \
    X(of, "of") X(iterate, "iterate") X(notify, "notify") X(import_, "import") X(default_, "default") \
    X(namespace, "namespace") X(dispose_, "dispose") X(async_dispose, "asyncDispose") X(suppressed, "suppressed") \
    X(error_, "error") X(symbol_match, "match") X(symbol_replace, "replace") X(symbol_search, "search") \
    X(symbol_split, "split") X(symbol_match_all, "matchAll") X(indices, "indices") X(groups, "groups") \
    X(string_index, "string") X(regexp_index, "regexp") X(realm, "realm") X(identity, "identity") X(uint8, "uint8")

enum FjsWellKnownKey {
#define FJS_WK_ENUM(name, text) FJS_WK_##name,
    FJS_WELL_KNOWN_KEYS(FJS_WK_ENUM)
#undef FJS_WK_ENUM
    FJS_WK_COUNT
};

struct FjsEngine {
    FjsErrorInfo error_info;
    int backend;
    unsigned long heap_limit_bytes;
    int interrupted;
    /* --- GC / heap --- */
    FjsBlock *blocks[FJS_NUM_SIZE_CLASSES];        /* tenured, full: swept only by major GC */
    FjsBlock *nursery_blocks[FJS_NUM_SIZE_CLASSES]; /* allocatable and/or holding young cells */
    u32 nursery_bytes;
    FjsBlock *large_blocks;
    FjsBlock *dead_blocks;       /* empty blocks waiting for the remembered-set rescan */
    u32 sweep_class;               /* incremental sweep cursor: size class, 21 = old lists, 22 = large */
    FjsBlock *sweep_cursor;
    FjsBlock *sweep_cursor_list;   /* sweep cursor sentinel (see sweep_step) */
    u32 gc_state;
    u32 gc_kind;           /* 0 = major, 1 = minor */
    u32 gc_white;          /* color value meaning "unmarked" in the current cycle */
    u32 gc_black;
    u32 gc_seq;
    u32 gc_nursery_limit;
    u32 gc_incremental;    /* incremental major marking allowed */
    FjsCell *gc_promoting; /* non-null while the promotion barrier scans a cell */
    u64 gc_marked_this_cycle;
    u64 bytes_allocated_total;
    u64 bytes_allocated_since_gc;
    u64 alloc_count_since_gc;
    u64 heap_bytes;
    u64 live_cells;
    u64 limit_bytes_soft;
    u32 stress_every_n;
    u64 alloc_counter;
    u64 minor_collections;
    u64 major_collections;
    u64 last_major_marked;
    u64 last_major_freed_bytes;
    u64 last_major_ns;
    u64 last_minor_ns;
    u32 gc_full_pending;
    u32 gc_steps_per_safepoint;
    u64 gc_mark_budget;
    u64 gc_bytes_at_mark_start;
    FjsCell **grey_stack;
    u32 grey_count;
    u32 grey_capacity;
    u8 grey_overflow;
    u8 in_gc;
    u8 gc_sweep_done;
    u8 gc_debug;
    FjsCell **remembered;        /* old cells that may reference young ones */
    u8 remembered_overflow;      /* set could not grow: next minor is a full collection */
    FjsCell *gc_probe;           /* remembered cell being checked for young children */
    u8 gc_probe_hit;
    u32 remembered_count;
    u32 remembered_capacity;
    FjsObject **weak_objects;   /* WeakMap, WeakSet, WeakRef, FinalizationRegistry */
    u32 weak_count;
    u32 weak_capacity;
    /* FinalizationRegistry cells whose target died in a collection; the job
     * queue turns them into cleanup jobs (never during the collection). */
    FjsObject **pending_cleanup_registries;
    FjsCellRecord **pending_cleanup_records;
    u32 pending_cleanup_count;
    u32 pending_cleanup_capacity;
    /* --- stack --- */
    JSValue *stack;
    u32 stack_size;
    u32 stack_top;        /* next free register index */
    u32 max_stack_frames;
    FjsCallFrame *top_frame;
    FjsCallFrame *frames;          /* frame_count entries, parallel to the stack */
    u32 frames_capacity;
    u32 frame_count;
    u32 native_depth;              /* interpreter re-entries through native code */
    JSValue current_native_callee; /* function object of the native call in progress (root) */
    u32 loop_budget;
    /* --- handles --- */
    FjsHandleEntry *handles;
    u32 handle_count;
    u32 handle_capacity;
    FjsPersistent *persistents;
    /* --- roots --- */
    FjsObject *global_object;
    FjsEnv *global_lex_env;
    FjsIntrinsics intr;
    JSValue s_undefined;          /* singletons for ToString */
    JSValue s_null;
    JSValue s_true;
    JSValue s_false;
    JSValue s_empty_string;
    FjsKeyTable keys;
    FjsExecutable *executables;
    FjsModuleRecord *modules;
    JSValue pending_exception;
    JSValue result_value;
    JSValue oom_error;          /* preallocated RangeError for heap exhaustion */
    JSValue stack_overflow_error;/* preallocated RangeError for deep recursion */
    JSValue interrupt_error;    /* preallocated Error for fjs_interrupt */
    JSValue uncaught_exception;  /* last exception nobody caught in a job */
    u32 pending_exception_set;
    u8 init_failed;
    FjsStackTrace *stack_trace;
    FjsJob *job_head;
    FjsJob *job_tail;
    FjsJob *current_job;      /* job being run (root once unqueued) */
    u32 job_count;
    FjsMacrotask *task_head;
    FjsMacrotask *task_tail;
    JSValue *keep_alive;
    u32 keep_alive_count;
    u32 keep_alive_capacity;
    JSValue *host_keys_buffer;
    u32 host_keys_count;
    u32 host_keys_capacity;
    /* --- error info --- */
    char *error_name;
    char *error_message;
    char *error_stack;
    char *error_filename;
    int error_line;
    int error_column;
    int error_is_native;
    /* --- hooks --- */
    FjsModuleLoader module_loader;
    void *module_loader_data;
    FjsUncaughtHandler uncaught_handler;
    void *uncaught_handler_data;
    int (*should_interrupt)(void *user_data);
    void *interrupt_data;
    u32 interrupt_poll_counter;
    /* --- misc --- */
    u64 random_state;
    char *string_buffer;
    u16 *utf16_buffer;           /* engine-owned UTF-8/UTF-16 copies for the C API */
    u32 utf16_buffer_capacity;
    u32 string_buffer_capacity;
    u32 string_buffer_length;
    char *format_buffer;
    u32 format_buffer_capacity;
    u32 format_pos;
    u32 next_key_id;
    u32 wk[FJS_WK_COUNT];   /* well known key ids */
    u32 epoch_proto;
    FjsDict *shared_empty;
    FjsShape *empty_shape;
    u32 gc_stress;
    u32 jit_threshold;
    u32 jit_enabled;
    u32 osr_enabled;
    u32 dump_bytecode;
    u32 trace_gc;
    u32 strict_eval_only;
    u32 host_object_count;
    struct FjsJitState *jit;
    struct FjsCgenState *cgen;
    char *aot_image_path;
    struct FjsAotEntry *aot_entries;
    u32 aot_entry_count;
    double time_origin_ms;
    u32 global_this_is_global;
    u32 stack_trace_limit;
    u32 option_flags;
    u32 pad_end;
};

#define FJS_DEFAULT_TRACE_LIMIT 10
#define FJS_OPTION_TRACE_GC 1
#define FJS_OPTION_DUMP_BYTECODE 2

/* Well known error indexes */
#define FJS_ERR_ERROR 0
#define FJS_ERR_TYPE 1
#define FJS_ERR_RANGE 2
#define FJS_ERR_REFERENCE 3
#define FJS_ERR_SYNTAX 4
#define FJS_ERR_URI 5
#define FJS_ERR_EVAL 6
#define FJS_ERR_AGGREGATE 7
#define FJS_ERR_INTERNAL 8
#define FJS_ERR_COUNT 9


/* ====================================================================== */
/* VM core (vm.cpp)                                                       */
/* ====================================================================== */

FjsVM *fjs_vm_create(int backend, unsigned long heap_limit_bytes);   /* NULL on failure */
void fjs_vm_destroy(FjsVM *vm);
/* Raises the preallocated stack overflow error and returns FJS_EXCEPTION
 * when `slots` more registers do not fit. */
int fjs_stack_reserve(FjsVM *vm, u32 slots);
/* Text for error messages describing a value: "undefined", "number", ... */
const char *fjs_type_desc(JSValue v);
/* Recomputes the FjsErrorInfo fields of the pending exception. */
void fjs_error_info_update(FjsVM *vm);
/* Parses "TypeError" & co.; FJS_ERR_ERROR for anything else. */
int fjs_error_index_from_name(const char *name);
const char *fjs_error_name(int error_index);
/* True for Error objects (type FJS_T_ERROR). */
int fjs_is_error_object(JSValue v);
/* Builtin functions created from FjsHostFunction records (runtime.cpp). */
void fjs_object_free_host_record(FjsFunction *fn);
/* Error info accessor for the C API (declared in fakejs.h as FjsErrorInfo). */
/* Resource release hooks called from the collector. */
void fjs_buffer_release(FjsVM *vm, FjsBuffer *buf);
void fjs_regexp_free_data(FjsVM *vm, FjsObject *regexp);
void fjs_host_finalize(FjsVM *vm, FjsObject *obj);
/* Backing store of a new ArrayBuffer (refcount 1). */
FjsBuffer *fjs_buffer_new(FjsVM *vm, u32 size);
/* Reports an exception nobody caught (handler, or the CLI default). */
void fjs_report_uncaught(FjsVM *vm);

/* Jobs. */
int fjs_enqueue_job(FjsVM *vm, FjsJobFunc func, JSValue a, JSValue b, JSValue c, JSValue d);
/* Runs microtasks until the queue is empty, then the finalization cleanups
 * that became due. Uncaught exceptions go to the uncaught handler. */
int fjs_run_jobs(FjsVM *vm);

/* Persistent roots (fjs_pin / fjs_unpin). */
JSValue fjs_persistent_add(FjsVM *vm, JSValue v);
int fjs_persistent_remove(FjsVM *vm, JSValue v);

/* ====================================================================== */
/* Environments (function.cpp)                                            */
/* ====================================================================== */

FjsScopeDesc *fjs_scope_desc_new(FjsVM *vm, u32 capacity);
void fjs_scope_desc_release(FjsScopeDesc *desc);
int fjs_scope_desc_push(FjsVM *vm, FjsScopeDesc *desc, u32 key);     /* FJS_EXCEPTION on OOM */
int fjs_scope_desc_find(FjsScopeDesc *desc, u32 key);                /* -1 when absent */
/* Declarative (or global lexical) environment; slots start JS_EMPTY. */
FjsEnv *fjs_env_new(FjsVM *vm, int kind, FjsScopeDesc *desc, FjsEnv *parent, u32 n_slots);
FjsEnv *fjs_env_with(FjsVM *vm, FjsObject *obj, FjsEnv *parent);
void fjs_env_free(FjsVM *vm, FjsEnv *env);                            /* GC hook */
/* Adds a slot to a single environment (direct eval). */
int fjs_env_add_slot(FjsVM *vm, FjsEnv *env, u32 key, u32 *out_slot);
JSValue fjs_env_get(FjsEnv *env, u32 slot);
void fjs_env_set(FjsVM *vm, FjsEnv *env, u32 slot, JSValue v);
/* Lookup by name through the parent chain (direct eval, with). */
int fjs_env_resolve(FjsVM *vm, FjsEnv *env, u32 key, FjsEnv **out_env, u32 *out_slot);

/* ====================================================================== */
/* Functions (function.cpp)                                               */
/* ====================================================================== */

/* Builtin / host function with %Function.prototype% as its prototype. */
JSValue fjs_function_new_native(FjsVM *vm, FjsBuiltin fn, const char *name, int length);
/* Closure over `env`; `proto` may be 0 (no prototype). */
JSValue fjs_function_new_js(FjsVM *vm, FjsCodeBlock *code, FjsEnv *env, FjsObject *proto);
JSValue fjs_function_new_bound(FjsVM *vm, JSValue target, JSValue this_arg, u32 argc, const JSValue *argv);
int fjs_function_set_name(FjsVM *vm, FjsObject *fn, JSValue name);            /* SetFunctionName */
int fjs_function_set_name_cstr(FjsVM *vm, FjsObject *fn, const char *name);
int fjs_function_set_length(FjsVM *vm, FjsObject *fn, int length);
int fjs_function_make_constructor(FjsVM *vm, FjsObject *fn, int writable_proto);   /* MakeConstructor */
int fjs_proto_from_ctor(FjsVM *vm, JSValue ctor, FjsObject *default_proto, FjsObject **out); /* GetPrototypeFromConstructor */
/* Copies desc when it is shared, so that only this environment grows. */
int fjs_scope_desc_make_private(FjsVM *vm, FjsEnv *env);
/* Own "name" data property when it is a string, else undefined. */
JSValue fjs_function_name_value(FjsVM *vm, FjsObject *fn);
/* OrdinaryCreateFromConstructor(newTarget, %Object.prototype%). */
JSValue fjs_create_this(FjsVM *vm, JSValue new_target);
void fjs_object_free_resources(FjsVM *vm, FjsObject *obj);                /* GC hook */

/* ====================================================================== */
#define FJS_SYM_KEY(vm, sym_name) ((vm)->intr.sym_keys[FJS_SYM_##sym_name])

/* ====================================================================== */
/* Primitive wrappers: FJS_T_WRAPPER objects around a primitive value.     */
/* ====================================================================== */
JSValue fjs_wrapper_new(FjsVM *vm, int cell_type, JSValue value, FjsObject *proto);
JSValue fjs_string_object_new(FjsVM *vm, JSValue string_value);   /* builtins_string.cpp */

/* ====================================================================== */
/* Number conversion (numconv.cpp)                                         */
/* ====================================================================== */

int fjs_dtoa_shortest(double v, char *digits, int *out_exp10);
int fjs_dtoa_radix(double v, int radix, char *digits, int *out_exp);
int fjs_dtoa_fixed(double v, int f, char *buf);
int fjs_dtoa_precision(double v, int keep, char *digits, int *out_exp10);
double fjs_digits_to_double(int sign, const char *digits, int n, int exp10);
int fjs_is_js_space_ascii(int c);
/* Number::toString output, at most 32 chars (sign included). */
int fjs_number_to_string_buffer(double v, char *buf);
int fjs_number_to_string_abs(double v, char *buf);
int fjs_number_to_radix_abs(double v, int radix, char *buf);
int fjs_number_to_fixed(double v, int f, char *buf);          /* f in 0..100 */
int fjs_number_to_exponential(double v, int f, char *buf);    /* f in 0..100 */
int fjs_number_to_precision(double v, int p, char *buf);      /* p in 1..100 */
/* ToNumber(string) of an ASCII range: the whole range must be a numeric
 * literal after whitespace trimming. 1 and *out, or 0 (NaN). */
int fjs_strtod_ascii(const char *s, u32 len, double *out);
/* parseFloat: longest valid prefix. 1 and *out / *consumed, or 0 (NaN). */
int fjs_parse_float_prefix(const char *s, u32 len, double *out, u32 *consumed);
/* parseInt after trimming: 1 and *out, or 0 (NaN). */
int fjs_parse_int_radix(const char *s, u32 len, int radix, double *out);
double fjs_string_to_number(FjsVM *vm, FjsString *s);          /* ToNumber of a string */

/* ====================================================================== */
/* BigInt (bigint.cpp): values are FjsBigInt cells with 32-bit digits in  */
/* u64 slots, little endian, sign in `sign`, no leading zero digits.       */
/* ====================================================================== */

JSValue fjs_bigint_from_i64(FjsVM *vm, long long v);
JSValue fjs_bigint_from_u64(FjsVM *vm, u64 v);
JSValue fjs_bigint_from_double(FjsVM *vm, double d);          /* RangeError unless integral */
int fjs_bigint_is_zero(JSValue v);
int fjs_bigint_equals(JSValue a, JSValue b);
int fjs_bigint_compare(JSValue a, JSValue b);                 /* -1, 0, 1 */
double fjs_bigint_to_number(FjsVM *vm, JSValue v);
JSValue fjs_bigint_to_string(FjsVM *vm, JSValue v, int radix);  /* JS_EMPTY on OOM */
/* StringToBigInt: JS_UNDEF when the text is not a BigInt literal. */
JSValue fjs_bigint_from_string(FjsVM *vm, FjsString *s, int radix);
int fjs_bigint_fits_i64(JSValue v, long long *out);

/* ====================================================================== */
/* Builtin registration helpers (builtins.cpp)                               */
/* ====================================================================== */

JSValue fjs_symbol_new(FjsVM *vm, const char *description, int flags);
/* Creates a builtin function and defines it on obj (FJS_OK / FJS_EXCEPTION). */
JSValue fjs_def_function(FjsVM *vm, FjsObject *obj, const char *name, int length, u32 attrs, FjsBuiltin fn);
JSValue fjs_def_function_key(FjsVM *vm, FjsObject *obj, u32 key, int length, u32 attrs, FjsBuiltin fn, const char *name);
JSValue fjs_def_method(FjsVM *vm, FjsObject *obj, const char *name, int length, FjsBuiltin fn);
int fjs_def_accessor(FjsVM *vm, FjsObject *obj, const char *name, FjsBuiltin getter, FjsBuiltin setter);
int fjs_def_value(FjsVM *vm, FjsObject *obj, const char *name, JSValue value, u32 attrs);
int fjs_def_int(FjsVM *vm, FjsObject *obj, const char *name, int value);
int fjs_def_double(FjsVM *vm, FjsObject *obj, const char *name, double value);
int fjs_def_magic(FjsVM *vm, FjsObject *obj, const char *name, double value);   /* NaN, Infinity, -0 */

/* ====================================================================== */
/* Argument access: missing arguments are undefined. */
static inline JSValue fjs_arg(int argc, JSValue *argv, int i) {
    return i < argc ? argv[i] : JS_UNDEF;
}

JSValue bi_function_prototype(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target);

/* Generic operations used by many builtins. */
int fjs_require_object_coercible(FjsVM *vm, JSValue v, const char *what);   /* TypeError message */
int fjs_require_object(FjsVM *vm, JSValue v, const char *what);
int fjs_has_own_property(FjsVM *vm, JSValue obj, u32 key, int *out);        /* ToObject + HasOwnProperty */
int fjs_length_of_array_like(FjsVM *vm, JSValue obj, u64 *out);
/* The list lives on the VM stack: the caller resets vm->stack_top afterwards. */
int fjs_create_list_from_array_like(FjsVM *vm, JSValue obj, int keys_only, u32 *out_argc, JSValue **out_argv);
JSValue fjs_create_array_from_list(FjsVM *vm, u32 argc, const JSValue *argv);
int fjs_enumerable_own_names(FjsVM *vm, JSValue obj, int kind, JSValue *out);  /* 0 keys, 1 values, 2 entries */
int fjs_set_integrity_level(FjsVM *vm, FjsObject *obj, int frozen);            /* 1 / 0 / FJS_EXCEPTION */
int fjs_test_integrity_level(FjsVM *vm, FjsObject *obj, int frozen);           /* 1 / 0 / FJS_EXCEPTION */
int fjs_is_array_value(FjsVM *vm, JSValue v, int *out);
int fjs_instanceof_operator(FjsVM *vm, JSValue value, JSValue ctor, int *out);
int fjs_ordinary_has_instance(FjsVM *vm, JSValue ctor, JSValue value, int *out);
int fjs_object_define_property_or_throw(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc);
int fjs_object_define_properties(FjsVM *vm, FjsObject *obj, JSValue properties);

/* Intrinsic installation, in dependency order (builtins*.cpp). */
int fjs_init_object(FjsVM *vm);      /* Object */
int fjs_init_function(FjsVM *vm);    /* Function */
int fjs_init_errors(FjsVM *vm);      /* Error and friends */


/* Front end (parser.cpp, bytecode.cpp): compile and evaluate source text.
 * Returns FJS_OK, FJS_COMPILE_ERROR, FJS_EXCEPTION, FJS_STACK_OVERFLOW,
 * FJS_OUT_OF_MEMORY, FJS_INTERRUPTED or FJS_NOT_IMPLEMENTED. */
int fjs_compile_and_run(FjsVM *vm, const u8 *source, u32 length, const char *filename, int kind, JSValue *out_result);
void fjs_jit_code_free(FjsVM *vm, FjsCodeBlock *code);   /* jit.cpp; no-op without the JIT */

/* Interpreter (interp.cpp)                                               */
/* ====================================================================== */

/* Sets up a frame for `callee` whose registers start at `reg_base`; args
 * points at argc values that stay valid for the call (the caller's registers
 * or a region below reg_base). Returns the frame, or 0 after a stack
 * overflow. */
FjsCallFrame *fjs_push_frame(FjsVM *vm, JSValue callee, JSValue this_arg, const JSValue *args, u32 argc,
                             JSValue new_target, u32 reg_base);
void fjs_pop_frame(FjsVM *vm);
/* Runs frames until `frame` completes. Returns the completion value or
 * JS_EXC with the pending exception set. */
JSValue fjs_interp_enter(FjsVM *vm, FjsCallFrame *frame);
/* Line / column of a pc inside a code block (1-based). */
void fjs_code_position(FjsCodeBlock *code, u32 pc, u32 *line, u32 *column);
u8 fjs_op_operands(u32 op);

/* ====================================================================== */
/* Generators (generator.cpp) and async functions (async.cpp). */
JSValue fjs_generator_create(FjsVM *vm, JSValue func, JSValue this_arg, const JSValue *argv, u32 argc, JSValue new_target);
int fjs_async_frame_begin(FjsVM *vm, FjsCallFrame *frame);
/* Result of an async frame: the promise; a synchronously thrown exception
 * rejects it instead of propagating. */
JSValue fjs_async_frame_result(FjsVM *vm, FjsCallFrame *frame, JSValue interp_result);

/* Function(p1, ..., pn, body): compiles a function from its arguments. */
JSValue fjs_compile_function_constructor(FjsVM *vm, int argc, JSValue *argv, JSValue new_target);

/* Error stack text (builtins_error.cpp): "Name: message\n    at ...". */
JSValue fjs_error_stack_string(FjsVM *vm, JSValue error);

/* Proxy (proxy.cpp), string exotic objects (builtins_string.cpp), host
 * objects (host.cpp), typed arrays (typedarray.cpp), namespace (module.cpp) */
/* ====================================================================== */

JSValue fjs_proxy_call(FjsVM *vm, FjsObject *proxy, JSValue this_arg, int argc, const JSValue *argv);
JSValue fjs_proxy_construct(FjsVM *vm, FjsObject *proxy, int argc, const JSValue *argv, JSValue new_target);
JSValue fjs_proxy_new(FjsVM *vm, JSValue target, JSValue handler);

/* Host objects (host.cpp). */
JSValue fjs_host_object_new(FjsVM *vm, const FjsHostObjectClass *cls, void *user_data, FjsObject *proto);
JSValue fjs_host_object_call(FjsVM *vm, FjsObject *obj, JSValue this_arg, int argc, JSValue *argv, JSValue new_target);
void *fjs_host_object_data(FjsObject *obj);
const FjsHostObjectClass *fjs_host_object_class(FjsObject *obj);
void fjs_host_push_key(FjsVM *vm, JSValue key);
/* Arguments objects (function.cpp). */
JSValue fjs_arguments_object_new(FjsVM *vm, FjsCallFrame *frame, int mapped);
int fjs_arguments_is_mapped(FjsObject *obj);

/* ====================================================================== */
/* Platform                                                               */
/* ====================================================================== */

void *fjs_pal_alloc(unsigned long size);
void fjs_pal_free(void *ptr);
void *fjs_pal_realloc(void *ptr, unsigned long size);
void fjs_pal_log(const char *message);
long fjs_pal_monotonic_ns(void);
void *fjs_pal_alloc_exec(unsigned long size);
int fjs_pal_protect_exec(void *ptr, unsigned long size);
void fjs_pal_flush_icache(void *ptr, unsigned long size);
void *fjs_pal_reserve(unsigned long size);
int fjs_pal_commit(void *ptr, unsigned long size);
void fjs_pal_free_exec(void *ptr, unsigned long size);
void *fjs_pal_open_library(const char *path);
void *fjs_pal_sym(void *handle, const char *name);
void fjs_pal_close_library(void *handle);
int fjs_pal_supports_exec(void);
int fjs_pal_supports_dynlib(void);
char *fjs_pal_load_file(const char *path, unsigned long *out_length);
int fjs_pal_write_file(const char *path, const void *data, unsigned long length);
int fjs_pal_run(const char *const *argv, char *const *envp);
const char *fjs_pal_temp_dir(void);
long long fjs_pal_wall_time_ms(void);
int fjs_pal_local_offset(long long utc_ms);
int fjs_pal_env(const char *name, char *buf, unsigned long cap);
void fjs_pal_abort(const char *message);
const char *fjs_pal_cc_path(int backend);

/* ====================================================================== */
/* Utilities                                                              */
/* ====================================================================== */

int fjs_streq(const char *a, const char *b);
u32 fjs_hash_bytes(const void *data, u32 len);
void fjs_sort_u32(u32 *values, u32 count);   /* ascending, in place */
u32 fjs_hash_cstr(const char *s);
u32 fjs_hash_mix(u32 h, u32 v);
u64 fjs_random_u64(FjsVM *vm);
u32 fjs_round_up_pow2(u32 v);
int fjs_popcount64(u64 v);
int fjs_ctz64(u64 v);
char *fjs_sprintf_dup(const char *fmt, ...);
int fjs_format_double_c(char *buf, u32 cap, double d);   /* for debug */
int fjs_utf8_decode(const u8 *s, u32 len, u32 *pos, u32 *out_cp);
int fjs_utf8_encode(u32 cp, u8 *out);
u32 fjs_utf8_length(u32 cp);


/* ====================================================================== */
/* Garbage collector (gc.cpp)                                             */
/* ====================================================================== */

/* Allocate a zeroed cell of `size` bytes (including the FjsCell header).
 * Returns 0 when the heap limit is reached after a full collection. */
FjsCell *fjs_gc_alloc(FjsVM *vm, int type, u32 size);
/* Slow path of fjs_gc_store. */
void fjs_gc_write_slow(FjsVM *vm, FjsCell *holder, JSValue *slot, JSValue value);
void fjs_gc_mark_cell(FjsVM *vm, void *cell);
void fjs_gc_mark_value(FjsVM *vm, JSValue v);
void fjs_gc_collect(FjsVM *vm, int full);
/* Loop back-edges and function entries: interrupt check, GC step, tiering. */
void fjs_gc_safepoint(FjsVM *vm);
void fjs_gc_register_weak(FjsVM *vm, FjsObject *obj);
void fjs_gc_keep_alive(FjsVM *vm, JSValue v);
void fjs_gc_clear_keep_alive(FjsVM *vm);
int fjs_gc_handles_mark(FjsVM *vm);
void fjs_gc_handles_release(FjsVM *vm, int mark);
void fjs_gc_push_handle(FjsVM *vm, void *slot, int is_cell_ptr);
void fjs_gc_heap_iterate(FjsVM *vm, void (*fn)(FjsVM *vm, FjsCell *cell, void *data), void *data);
void fjs_gc_free_buffer(FjsVM *vm, FjsBuffer *buf); /* release an ArrayBuffer backing store reference */
void fjs_gc_shutdown(FjsVM *vm);
void fjs_finalization_run_pending(FjsVM *vm);

/* Store a value into a heap slot tracked by the collector. Applies the
 * generational barrier (old holder, young value) and the incremental
 * marking barrier (black holder, unmarked value). */
static inline void fjs_gc_store(FjsVM *vm, FjsCell *holder, JSValue *slot, JSValue value) {
    if (JS_IS_PTR(value)) {
        FjsCell *vc = (FjsCell *)JS_PTR(value);
        u8 hg = holder->gc;
        u8 vg = vc->gc;
        if ((hg & FJS_GC_OLD) != 0 && (vg & FJS_GC_OLD) == 0) {
            fjs_gc_write_slow(vm, holder, slot, value);
        } else if (vm->gc_state == GC_MARKING && (hg & FJS_GC_BLACK) != 0 && (vg & FJS_GC_BLACK) == 0) {
            fjs_gc_write_slow(vm, holder, slot, value);
        }
    }
    *slot = value;
}

/* The same barrier for a plain cell pointer field (proto, env, code...). */
void fjs_gc_write_slow_cell(FjsVM *vm, FjsCell *holder, void **slot, FjsCell *value);
static inline void fjs_gc_store_cell(FjsVM *vm, FjsCell *holder, void **slot, FjsCell *value) {
    if (value != 0) {
        u8 hg = holder->gc;
        u8 vg = value->gc;
        if ((hg & FJS_GC_OLD) != 0 && (vg & FJS_GC_OLD) == 0) {
            fjs_gc_write_slow_cell(vm, holder, slot, value);
        } else if (vm->gc_state == GC_MARKING && (hg & FJS_GC_BLACK) != 0 && (vg & FJS_GC_BLACK) == 0) {
            fjs_gc_write_slow_cell(vm, holder, slot, value);
        }
    }
    *slot = value;
}

/* Handle scopes for C locals that must survive allocation. */
#define FJS_HANDLE_SCOPE(vm) int fjs_handle_mark__ = fjs_gc_handles_mark(vm)
#define FJS_HANDLE_SCOPE_END(vm) fjs_gc_handles_release(vm, fjs_handle_mark__)
#define FJS_HANDLE(vm, slot) fjs_gc_push_handle(vm, (void *)(slot), 0)
#define FJS_HANDLE_CELL(vm, slot) fjs_gc_push_handle(vm, (void *)(slot), 1)


/* ====================================================================== */
/* Strings and keys (string.cpp)                                          */
/* ====================================================================== */

typedef struct FjsStrBuilder {
    u16 *units;    /* UTF-16 storage once widened */
    u8 *lat;       /* Latin-1 storage */
    u32 len;
    u32 cap;
} FjsStrBuilder;

FjsString *fjs_string_new_latin1(FjsVM *vm, const u8 *data, u32 len);
FjsString *fjs_string_new_utf16(FjsVM *vm, const u16 *units, u32 len);
FjsString *fjs_string_new_ascii(FjsVM *vm, const char *data, u32 len);
FjsString *fjs_string_new_cstr(FjsVM *vm, const char *cstr);
JSValue fjs_string_from_cstr(FjsVM *vm, const char *cstr);
JSValue fjs_string_from_ascii(FjsVM *vm, const char *data, u32 len);
JSValue fjs_string_from_latin1(FjsVM *vm, const u8 *data, u32 len);
JSValue fjs_string_from_utf16(FjsVM *vm, const u16 *units, u32 len);
JSValue fjs_string_from_utf8(FjsVM *vm, const u8 *utf8, u32 len);
JSValue fjs_string_from_number(FjsVM *vm, double d);
JSValue fjs_string_from_int32(FjsVM *vm, int i);
JSValue fjs_string_from_int64(FjsVM *vm, long long v);
int fjs_string_is_flat(FjsString *s);
int fjs_string_is_latin1(FjsString *s);
void fjs_string_flatten(FjsVM *vm, FjsString *s);
u32 fjs_string_char_at(FjsString *s, u32 i);       /* flat strings only */
u32 fjs_string_hash(FjsVM *vm, FjsString *s);
JSValue fjs_string_concat(FjsVM *vm, JSValue a, JSValue b);
JSValue fjs_string_substring(FjsVM *vm, JSValue s, u32 start, u32 end);
int fjs_string_compare(FjsVM *vm, JSValue a, JSValue b);   /* -1, 0, 1 */
int fjs_string_equals(FjsVM *vm, JSValue a, JSValue b);
int fjs_string_equals_ascii(FjsVM *vm, JSValue a, const char *ascii, u32 len);
int fjs_string_equals_cstr(FjsVM *vm, JSValue a, const char *ascii);
char *fjs_string_to_utf8(FjsVM *vm, JSValue s, u32 *out_len);       /* malloc'd */
u16 *fjs_string_to_utf16(FjsVM *vm, JSValue s, u32 *out_len);       /* malloc'd */
int fjs_string_to_ascii(FjsVM *vm, JSValue s, char *buf, u32 cap, u32 *out_len);
JSValue fjs_string_empty(FjsVM *vm);
/* Returns a malloc'd ASCII copy for strings that are pure ASCII, else 0. */
char *fjs_string_to_ascii_alloc(FjsVM *vm, JSValue s, u32 *out_len);

void fjs_sb_init(FjsStrBuilder *sb);
void fjs_sb_free(FjsStrBuilder *sb);
int fjs_sb_push_unit(FjsStrBuilder *sb, u32 unit);
int fjs_sb_push_units(FjsStrBuilder *sb, const u16 *units, u32 n);
int fjs_sb_push_ascii(FjsStrBuilder *sb, const char *s, u32 len);
int fjs_sb_push_string(FjsVM *vm, FjsStrBuilder *sb, FjsString *s);
JSValue fjs_sb_finish(FjsVM *vm, FjsStrBuilder *sb);

/* Property keys: interned per VM, 1-based ids. */
u32 fjs_key_from_string(FjsVM *vm, JSValue v);
u32 fjs_key_from_ascii(FjsVM *vm, const char *s, u32 len);
u32 fjs_key_from_cstr(FjsVM *vm, const char *s);
u32 fjs_key_from_symbol(FjsVM *vm, FjsSymbol *sym);
u32 fjs_key_from_value(FjsVM *vm, JSValue v);      /* 0 unless string/symbol */
JSValue fjs_key_value(FjsVM *vm, u32 key);
int fjs_key_is_symbol(FjsVM *vm, u32 key);
/* Private (engine-internal) symbols: never listed by [[OwnPropertyKeys]]. */
int fjs_key_is_private(FjsVM *vm, u32 key);
int fjs_key_is_ascii(FjsVM *vm, u32 key, const char *ascii);
u32 fjs_key_index(FjsVM *vm, u32 key);   /* FJS_KEY_NOT_INDEX unless a canonical index string */
u32 fjs_key_from_index(FjsVM *vm, u32 index);   /* key of the canonical index string */
void fjs_keys_shutdown(FjsVM *vm);


/* ====================================================================== */
/* Abstract operations (convert.cpp) and function calls (vm.cpp)          */
/* ====================================================================== */

int fjs_to_boolean(JSValue v);
int fjs_is_callable(JSValue v);
int fjs_is_constructor(JSValue v);
/* Return JS_EXC after a throw. */
JSValue fjs_to_primitive(FjsVM *vm, JSValue v, int hint);       /* hint 'n', 's' or 0 (no hint) */
JSValue fjs_to_num(FjsVM *vm, JSValue v);                    /* always a number value */
JSValue fjs_to_numeric(FjsVM *vm, JSValue v);                   /* number or BigInt */
JSValue fjs_to_i32(FjsVM *vm, JSValue v);                     /* ToNumber then ToInt32, boxed */
JSValue fjs_to_u32(FjsVM *vm, JSValue v);
JSValue fjs_to_str(FjsVM *vm, JSValue v);                    /* always a string value */
JSValue fjs_to_object(FjsVM *vm, JSValue v);                    /* TypeError for undefined/null */
/* Canonical number values: int-tagged when they fit in int32, else double. */
JSValue fjs_number_from_double(double d);
JSValue fjs_number_from_u32(u32 v);
JSValue fjs_number_from_i64(long long v);
JSValue fjs_number_from_u64(u64 v);
int fjs_to_length(FjsVM *vm, JSValue v, u64 *out);              /* FJS_OK / FJS_EXCEPTION */
int fjs_to_index(FjsVM *vm, JSValue v, u64 *out);
int fjs_to_integer_or_inf(FjsVM *vm, JSValue v, double *out);   /* FJS_OK / FJS_EXCEPTION */
int fjs_is_js_space(u32 code_unit);
const char *fjs_typeof(JSValue v);                              /* the typeof operator's string */

/* Equality without conversion: ===, Object.is, Map/Set key equality. */
int fjs_strict_equals(JSValue a, JSValue b);
int fjs_same_value(JSValue a, JSValue b);
int fjs_same_value_zero(JSValue a, JSValue b);
int fjs_bigint_equals(JSValue a, JSValue b);                    /* both must be BigInt values */

/* Calls a function value (TypeError when not callable). argv may be 0 when
 * argc is 0; the arguments are copied onto the VM stack, so they stay
 * protected for the whole call. JS_EXC after a throw. */
JSValue fjs_callv(FjsVM *vm, JSValue func, JSValue this_arg, int argc, const JSValue *argv);
JSValue fjs_call_method(FjsVM *vm, JSValue this_arg, u32 key, int argc, const JSValue *argv);
JSValue fjs_constructv(FjsVM *vm, JSValue func, JSValue new_target, int argc, const JSValue *argv);


/* ====================================================================== */
/* Errors and exceptions (vm.cpp)                                         */
/* ====================================================================== */

/* Every fjs_throw_* sets the pending exception and returns FJS_EXCEPTION. */
int fjs_throw_value(FjsVM *vm, JSValue v);
int fjs_throw_error(FjsVM *vm, const char *error_name, const char *message);
int fjs_throw_error_value(FjsVM *vm, int error_index, JSValue message);
int fjs_throw_type_error(FjsVM *vm, const char *message);
int fjs_throw_range_error(FjsVM *vm, const char *message);
int fjs_throw_reference_error(FjsVM *vm, const char *message);
int fjs_throw_syntax_error(FjsVM *vm, const char *message);
int fjs_throw_uri_error(FjsVM *vm, const char *message);
int fjs_throw_native_error(FjsVM *vm, int error_index, const char *message);
/* TypeErrors that name a property key (message text uses the key). */
int fjs_throw_cannot_define(FjsVM *vm, u32 key);
int fjs_throw_read_only(FjsVM *vm, u32 key);
int fjs_throw_not_a_function(FjsVM *vm, u32 key);
int fjs_throw_cannot_delete(FjsVM *vm, u32 key);
int fjs_throw_cannot_redefine(FjsVM *vm, u32 key);
/* Property access on undefined/null: "Cannot read properties of undefined (reading 'x')" */
int fjs_throw_no_base(FjsVM *vm, JSValue base, u32 key, int is_set);
/* Formatted message (vsnprintf subset shared by host and fakecc runtimes). */
int fjs_throw_errorf(FjsVM *vm, int error_index, const char *fmt, ...);
const char *fjs_vformat(FjsVM *vm, const char *fmt, va_list ap);   /* VM-owned buffer */
JSValue fjs_key_display_value(FjsVM *vm, u32 key);   /* key text; "Symbol(desc)" for symbols */
JSValue fjs_message_with_key(FjsVM *vm, const char *before, u32 key, const char *after);
/* Heap exhaustion or stack overflow: uses the preallocated error object so
 * it cannot fail. Callers return JS_EXC / FJS_EXCEPTION afterwards. */
void fjs_vm_raise_oom(FjsVM *vm);
void fjs_vm_raise_stack_overflow(FjsVM *vm);
void fjs_vm_raise_interrupt(FjsVM *vm);
int fjs_vm_has_exception(FjsVM *vm);
void fjs_vm_clear_exception(FjsVM *vm);
/* Creates an Error object of the given kind (FJS_ERR_*); JS_EMPTY on OOM. */
JSValue fjs_error_new(FjsVM *vm, int error_index, JSValue message);
JSValue fjs_error_new_cstr(FjsVM *vm, int error_index, const char *message);
/* Captures the current JS stack into the error's "stack" property. */
void fjs_error_capture_stack(FjsVM *vm, FjsObject *error);
/* Records where a compile error happened for fjs_get_error_info. */
void fjs_vm_set_compile_error(FjsVM *vm, int error_index, const char *message, const char *filename,
                              int line, int column);
int fjs_vm_init(FjsVM *vm);
void fjs_vm_shutdown(FjsVM *vm);
/* Installs the global object and all intrinsics. Helpers record allocation
 * failure in vm->init_failed; the engine is unusable after that. */
int fjs_builtins_init(FjsVM *vm);


/* ====================================================================== */
/* Shapes (shape.cpp)                                                     */
/* ====================================================================== */

FjsShape *fjs_shape_new_empty(FjsVM *vm);
FjsShape *fjs_shape_new_unique(FjsVM *vm);
void fjs_shape_retain(FjsShape *s);
void fjs_shape_release(FjsVM *vm, FjsShape *s);
int fjs_shape_find(FjsShape *s, u32 key);
FjsShape *fjs_shape_add(FjsVM *vm, FjsShape *parent, u32 key, u8 attrs, u8 kind);
FjsShape *fjs_shape_with_attrs(FjsVM *vm, FjsShape *src, u32 index, u8 attrs, u8 kind);


/* ====================================================================== */
/* Objects (object.cpp, elements.cpp)                                     */
/* ====================================================================== */

/* Internal method table. Exotic objects (arrays, strings, proxies, typed
 * arrays, namespace objects, host objects) override entries; ordinary
 * objects use fjs_ordinary_ops(). Return conventions: *_own return 1 when
 * the property exists; *_set / *_define_own return 1 on success, 0 on
 * failure, FJS_EXCEPTION after throwing. */
typedef struct FjsExoticOps FjsExoticOps;
struct FjsExoticOps {
    int (*get_own)(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc);
    int (*define_own)(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc);
    int (*get)(FjsVM *vm, FjsObject *obj, u32 key, JSValue receiver, JSValue *out);
    int (*set)(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, JSValue receiver);
    int (*has)(FjsVM *vm, FjsObject *obj, u32 key);
    int (*delete_prop)(FjsVM *vm, FjsObject *obj, u32 key);
    int (*own_keys)(FjsVM *vm, FjsObject *obj, FjsKeyList *list);
    int (*get_proto)(FjsVM *vm, FjsObject *obj, JSValue *out);   /* out: object or null */
    int (*set_proto)(FjsVM *vm, FjsObject *obj, JSValue proto);  /* 1 ok, 0 refused */
    int (*is_extensible)(FjsVM *vm, FjsObject *obj);
    int (*prevent_extensions)(FjsVM *vm, FjsObject *obj);
    int (*is_noexotic)(FjsVM *vm, FjsObject *obj);   /* 1 for plain ordinary behaviour (ICs) */
};

/* The ordinary internal methods, for exotic tables that keep some of them. */
int fjs_ordinary_get_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc);
int fjs_ordinary_define_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc);
int fjs_ordinary_get(FjsVM *vm, FjsObject *obj, u32 key, JSValue receiver, JSValue *out);
int fjs_ordinary_set(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, JSValue receiver);
int fjs_ordinary_has(FjsVM *vm, FjsObject *obj, u32 key);
int fjs_ordinary_delete(FjsVM *vm, FjsObject *obj, u32 key);
int fjs_ordinary_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list);
int fjs_ordinary_get_proto(FjsVM *vm, FjsObject *obj, JSValue *out);
int fjs_ordinary_set_proto(FjsVM *vm, FjsObject *obj, JSValue proto);
int fjs_ordinary_is_extensible(FjsVM *vm, FjsObject *obj);
int fjs_ordinary_prevent_extensions(FjsVM *vm, FjsObject *obj);
const FjsExoticOps *fjs_object_ops(FjsObject *obj);
const FjsExoticOps *fjs_ordinary_ops(void);
/* Tables of the exotic objects, defined next to their implementations. */
extern const FjsExoticOps fjs_ops_proxy;
extern const FjsExoticOps fjs_ops_string;         /* String exotic objects */
extern const FjsExoticOps fjs_ops_typedarray;
extern const FjsExoticOps fjs_ops_namespace;
extern const FjsExoticOps fjs_ops_host;
extern const FjsExoticOps fjs_ops_arguments;      /* mapped arguments objects */

/* Allocation. header_size is sizeof the concrete struct (FjsObject for
 * plain objects); inline_slots property values follow it in the same cell. */
FjsObject *fjs_object_alloc(FjsVM *vm, int type, u32 header_size, u32 inline_slots, FjsObject *proto);
JSValue fjs_object_new(FjsVM *vm, FjsObject *proto);                  /* ordinary object */
JSValue fjs_object_new_inline(FjsVM *vm, FjsObject *proto, u32 inline_slots);
int fjs_object_grow_slots(FjsVM *vm, FjsObject *obj, u32 needed);     /* FJS_EXCEPTION on OOM */

/* Own named properties of ordinary objects. */
int fjs_object_find_own(FjsObject *obj, u32 key, FjsPropSlot *out);
int fjs_object_find_data_slot(FjsObject *obj, u32 key, u32 *slot);     /* fast path: shape data property */
/* Value of an own data property: 1 and *out, 0 when absent or an accessor. */
int fjs_object_get_own_data(FjsObject *obj, u32 key, JSValue *out);
/* Defines or overwrites; `value` is a JSValue for data and a boxed FjsAccessor
 * for kind 1. */
int fjs_object_define_slot(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, u8 attrs, u8 kind);
int fjs_object_define_data(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, u8 attrs);
int fjs_object_define_accessor(FjsVM *vm, FjsObject *obj, u32 key, JSValue getter, JSValue setter, u8 attrs);
/* Define (or overwrite) a property with default attributes; returns its slot. */
int fjs_object_put(FjsVM *vm, FjsObject *obj, u32 key, JSValue value);
int fjs_object_put_attrs(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, u8 attrs);
JSValue fjs_object_get_slot(FjsObject *obj, u32 slot);
void fjs_object_set_slot(FjsVM *vm, FjsObject *obj, u32 slot, JSValue value);
/* Sets a data property's value when it is known to be a writable own data
 * property of `obj` in shape mode. */
int fjs_object_store_data(FjsVM *vm, FjsObject *obj, u32 key, JSValue value);
int fjs_object_to_dictionary(FjsVM *vm, FjsObject *obj);
int fjs_object_dict_add(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, u8 attrs, u8 kind);
void fjs_object_bump_epoch(FjsVM *vm, FjsObject *obj);
void fjs_object_set_shape(FjsVM *vm, FjsObject *obj, FjsShape *shape); /* releases the old, retains the new */

/* Generic internal methods (dispatch on the object's ops). */
int fjs_object_get_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc);  /* [[GetOwnProperty]] */
int fjs_object_define_own(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc);
int fjs_object_get_key(FjsVM *vm, FjsObject *obj, u32 key, JSValue receiver, JSValue *out);
int fjs_object_set_key(FjsVM *vm, FjsObject *obj, u32 key, JSValue value, JSValue receiver);
int fjs_object_has_key(FjsVM *vm, FjsObject *obj, u32 key);
int fjs_object_delete_key(FjsVM *vm, FjsObject *obj, u32 key);
int fjs_object_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list);
int fjs_object_get_prototype(FjsVM *vm, FjsObject *obj, JSValue *out);
int fjs_object_set_prototype(FjsVM *vm, FjsObject *obj, JSValue proto);
int fjs_object_is_extensible(FjsVM *vm, FjsObject *obj);
int fjs_object_prevent_extensions(FjsVM *vm, FjsObject *obj);
/* Value-level helpers: obj is an object value, key a string/symbol value. */
JSValue fjs_get_value(FjsVM *vm, JSValue obj, u32 key);                 /* JS_EXC after a throw */
int fjs_set_value(FjsVM *vm, JSValue obj, u32 key, JSValue value);      /* FJS_OK / FJS_EXCEPTION; throws in strict semantics */
int fjs_has_value(FjsVM *vm, JSValue obj, u32 key);                     /* 1 / 0 / FJS_EXCEPTION */
int fjs_delete_value(FjsVM *vm, JSValue obj, u32 key, int strict);    /* 1 / 0 / FJS_EXCEPTION */
JSValue fjs_get_property_key(FjsVM *vm, JSValue obj, JSValue key);      /* ToPropertyKey + [[Get]] */
int fjs_set_property_key(FjsVM *vm, JSValue obj, JSValue key, JSValue value);
int fjs_define_property_key(FjsVM *vm, JSValue obj, JSValue key, FjsPropDesc *desc);
int fjs_create_data_property(FjsVM *vm, FjsObject *obj, u32 key, JSValue value);  /* CreateDataProperty */
int fjs_create_data_property_or_throw(FjsVM *vm, FjsObject *obj, u32 key, JSValue value);
int fjs_set_or_throw(FjsVM *vm, JSValue obj, u32 key, JSValue value);   /* Set(..) with throw */
JSValue fjs_get_method(FjsVM *vm, JSValue obj, u32 key);               /* undefined when absent/not callable */
int fjs_method_or_undefined(FjsVM *vm, JSValue obj, u32 key, JSValue *out);

/* Property descriptors. */
int fjs_desc_from_object(FjsVM *vm, JSValue desc_obj, FjsPropDesc *desc);   /* ToPropertyDescriptor */
JSValue fjs_desc_to_object(FjsVM *vm, const FjsPropDesc *desc);             /* FromPropertyDescriptor */
int fjs_validate_and_apply(FjsVM *vm, FjsObject *obj, u32 key, FjsPropDesc *desc, FjsPropDesc *current, int extensible);
void fjs_prop_desc_clear(FjsPropDesc *desc);
/* Fills a descriptor from a stored slot: a JSValue for data, a boxed
 * FjsAccessor for accessors. */
void fjs_desc_fill(FjsPropDesc *desc, JSValue stored, u8 attrs, u8 kind);
/* ValidateAndApplyPropertyDescriptor for an existing, fully known descriptor:
 * 1 when `desc` may be applied to it. */
int fjs_desc_is_compatible(const FjsPropDesc *desc, const FjsPropDesc *current);
int fjs_key_list_push(FjsVM *vm, FjsKeyList *list, u32 key);
void fjs_key_list_free(FjsKeyList *list);
/* The key id of a value used as a property key, after ToPropertyKey. */
int fjs_to_property_key(FjsVM *vm, JSValue key, u32 *out_key);              /* FJS_OK / FJS_EXCEPTION */
/* True for ordinary, non-exotic objects: inline caches may key on shape. */
int fjs_object_is_ordinary(FjsObject *obj);

/* Calls the getter of an accessor property with `receiver` as this. */
JSValue fjs_object_call_getter(FjsVM *vm, JSValue getter, JSValue receiver);
int fjs_object_call_setter(FjsVM *vm, JSValue setter, JSValue receiver, JSValue value);

/* Elements (indexed properties), elements.cpp. Dense storage kinds hold
 * JSValue / i32 / f64 with optional holes (JS_HOLE in the ANY kinds); sparse
 * storage is an FjsElemDict. Elements of arrays never exceed the length. */
FjsElements *fjs_elements_new(FjsVM *vm, int kind, u32 capacity, u32 length);
FjsElements *fjs_elements_grow(FjsVM *vm, FjsElements *el, u32 needed);  /* new storage; attach it */
/* Generic index define on arrays and ordinary objects (ValidateAndApply for
 * an array index); `desc` must be validated by the caller. */
/* ValidateAndApply for an array index, without interning the index string. */
int fjs_object_define_index(FjsVM *vm, FjsObject *obj, u32 index, FjsPropDesc *desc);

void fjs_elements_attach(FjsVM *vm, FjsObject *obj, FjsElements *el);   /* barriered store */
int fjs_elements_get_own(FjsVM *vm, FjsObject *obj, u32 index, FjsPropDesc *desc);   /* 1 / 0 / FJS_EXCEPTION */
int fjs_elements_apply(FjsVM *vm, FjsObject *obj, u32 index, FjsPropDesc *desc, int exists);  /* validated define */
int fjs_elements_delete(FjsVM *vm, FjsObject *obj, u32 index);          /* 1 / 0 / FJS_EXCEPTION */
/* ArraySetLength step 18: deletes every element >= new_len in descending order. */
int fjs_elements_trim(FjsVM *vm, FjsObject *obj, u32 new_len, u32 *failed_index);
int fjs_elements_own_keys(FjsVM *vm, FjsObject *obj, FjsKeyList *list);  /* ascending indices */
int fjs_elements_is_holey(FjsElements *el);
int fjs_elements_to_dictionary(FjsVM *vm, FjsObject *obj);
int fjs_object_get_element(FjsVM *vm, FjsObject *obj, u32 index, JSValue *out);     /* own only: 1 found */
int fjs_object_set_element(FjsVM *vm, FjsObject *obj, u32 index, JSValue value);    /* own define, default attrs */
int fjs_object_delete_element(FjsVM *vm, FjsObject *obj, u32 index);                /* 1 deleted */
int fjs_object_has_element(FjsObject *obj, u32 index);
u32 fjs_array_get_length(FjsObject *obj);
int fjs_array_set_length(FjsVM *vm, FjsObject *obj, JSValue new_length);
int fjs_object_array_append(FjsVM *vm, FjsObject *obj, JSValue value);              /* push onto a fast array */
JSValue fjs_array_new(FjsVM *vm, u32 capacity, u32 length);
/* A one-element string of `s` at `i` (flat string). */
JSValue fjs_string_char_at_value(FjsVM *vm, FjsString *s, u32 i);

#endif
