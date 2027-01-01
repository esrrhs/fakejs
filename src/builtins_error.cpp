/* Error objects: the Error hierarchy, Error.prototype.toString and the
 * lazily formatted "stack" property. */
#include "fakejs_internal.h"

#include <string.h>
#include <stddef.h>

static const char *const error_cstr[FJS_ERR_COUNT] = {
    "Error", "TypeError", "RangeError", "ReferenceError", "SyntaxError",
    "EvalError", "URIError", "AggregateError", "InternalError"
};

/* InstallErrorCause: options.cause becomes an own "cause" property. */
static int install_error_cause(FjsVM *vm, FjsObject *err, JSValue options) {
    int has;
    JSValue cause;
    if (!JS_IS_OBJECT(options)) {
        return FJS_OK;
    }
    has = fjs_has_value(vm, options, vm->wk[FJS_WK_cause]);
    if (has != 1) {
        return has == FJS_EXCEPTION ? FJS_EXCEPTION : FJS_OK;
    }
    cause = fjs_get_value(vm, options, vm->wk[FJS_WK_cause]);
    if (cause == JS_EXC) {
        return FJS_EXCEPTION;
    }
    if (fjs_object_define_data(vm, err, vm->wk[FJS_WK_cause], cause, PROP_WRITABLE | PROP_CONFIGURABLE) != FJS_OK) {
        fjs_vm_raise_oom(vm);
        return FJS_EXCEPTION;
    }
    return FJS_OK;
}

/* The body shared by every Error constructor. */
static JSValue error_construct(FjsVM *vm, int index, JSValue message, JSValue options, JSValue new_target) {
    FjsErrorObject *err;
    FjsObject *proto = vm->intr.error_prototypes[index];
    JSValue ev;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &message);
    FJS_HANDLE(vm, &options);
    FJS_HANDLE(vm, &ev);
    if (JS_IS_OBJECT(new_target)
        && fjs_proto_from_ctor(vm, new_target, vm->intr.error_prototypes[index], &proto) != FJS_OK) {
        FJS_HANDLE_SCOPE_END(vm);
        return JS_EXC;
    }
    err = (FjsErrorObject *)fjs_object_alloc(vm, FJS_T_ERROR, (u32)sizeof(FjsErrorObject), 0, proto);
    if (err == 0) {
        fjs_vm_raise_oom(vm);
        FJS_HANDLE_SCOPE_END(vm);
        return JS_EXC;
    }
    ev = JS_BOX_PTR(err);
    if (message != JS_UNDEF) {
        JSValue str = fjs_to_str(vm, message);
        if (str == JS_EXC) {
            ev = JS_EXC;
        } else if (fjs_object_define_data(vm, &err->obj, vm->wk[FJS_WK_message], str,
                                          PROP_WRITABLE | PROP_CONFIGURABLE) != FJS_OK) {
            fjs_vm_raise_oom(vm);
            ev = JS_EXC;
        }
    }
    if (JS_IS_OBJECT(ev) && install_error_cause(vm, &err->obj, options) != FJS_OK) {
        ev = JS_EXC;
    }
    if (JS_IS_OBJECT(ev)) {
        fjs_error_capture_stack(vm, &err->obj);
    }
    FJS_HANDLE_SCOPE_END(vm);
    return ev;
}

static JSValue bi_error(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    return error_construct(vm, FJS_ERR_ERROR, fjs_arg(argc, argv, 0), fjs_arg(argc, argv, 1), new_target);
}

static JSValue bi_type_error(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    return error_construct(vm, FJS_ERR_TYPE, fjs_arg(argc, argv, 0), fjs_arg(argc, argv, 1), new_target);
}

static JSValue bi_range_error(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    return error_construct(vm, FJS_ERR_RANGE, fjs_arg(argc, argv, 0), fjs_arg(argc, argv, 1), new_target);
}

static JSValue bi_reference_error(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    return error_construct(vm, FJS_ERR_REFERENCE, fjs_arg(argc, argv, 0), fjs_arg(argc, argv, 1), new_target);
}

static JSValue bi_syntax_error(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    return error_construct(vm, FJS_ERR_SYNTAX, fjs_arg(argc, argv, 0), fjs_arg(argc, argv, 1), new_target);
}

static JSValue bi_eval_error(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    return error_construct(vm, FJS_ERR_EVAL, fjs_arg(argc, argv, 0), fjs_arg(argc, argv, 1), new_target);
}

static JSValue bi_uri_error(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    (void)this_val;
    return error_construct(vm, FJS_ERR_URI, fjs_arg(argc, argv, 0), fjs_arg(argc, argv, 1), new_target);
}

static const FjsBuiltin error_constructors[FJS_ERR_AGGREGATE] = {
    bi_error, bi_type_error, bi_range_error, bi_reference_error, bi_syntax_error, bi_eval_error, bi_uri_error
};

/* ---- Error.prototype.toString ---- */

static int push_u32(FjsStrBuilder *sb, u32 v) {
    char buf[12];
    u32 n = 0;
    do {
        buf[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n) {
        if (!fjs_sb_push_ascii(sb, &buf[--n], 1)) {
            return 0;
        }
    }
    return 1;
}

/* Name and message of an error-like object composed as "Name: message". */
static int push_name_message(FjsVM *vm, FjsStrBuilder *sb, JSValue obj, JSValue *error_out) {
    JSValue name = JS_UNDEF;
    JSValue message = JS_UNDEF;
    int ok = 1;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &name);
    FJS_HANDLE(vm, &message);
    name = fjs_get_value(vm, obj, vm->wk[FJS_WK_name]);
    if (name == JS_EXC) {
        ok = 0;
    } else if (JS_IS_UNDEF(name)) {
        name = fjs_string_from_ascii(vm, "Error", 5);
    } else {
        name = fjs_to_str(vm, name);
    }
    if (!ok || name == JS_EMPTY) {
        ok = 0;
    } else if (name == JS_EXC) {
        ok = 0;
        *error_out = JS_EXC;
    } else {
        message = fjs_get_value(vm, obj, vm->wk[FJS_WK_message]);
        if (message == JS_EXC) {
            ok = 0;
            *error_out = JS_EXC;
        } else {
            message = JS_IS_UNDEF(message) ? vm->s_empty_string : fjs_to_str(vm, message);
            if (message == JS_EXC) {
                ok = 0;
                *error_out = JS_EXC;
            } else if (message == JS_EMPTY || name == JS_EMPTY) {
                ok = 0;
            }
        }
    }
    if (ok) {
        FjsString *n = (FjsString *)JS_PTR(name);
        FjsString *m = (FjsString *)JS_PTR(message);
        if (n->length == 0) {
            ok = fjs_sb_push_string(vm, sb, m);
        } else if (m->length == 0) {
            ok = fjs_sb_push_string(vm, sb, n);
        } else {
            ok = fjs_sb_push_string(vm, sb, n) && fjs_sb_push_ascii(sb, ": ", 2) && fjs_sb_push_string(vm, sb, m);
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return ok;
}

static JSValue bi_error_to_string(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    FjsStrBuilder sb;
    JSValue result = JS_UNDEF;
    int ok;
    (void)argc;
    (void)argv;
    (void)new_target;
    if (!JS_IS_OBJECT(this_val)) {
        fjs_throw_type_error(vm, "Error.prototype.toString requires that 'this' be an Object");
        return JS_EXC;
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &this_val);
    FJS_HANDLE(vm, &result);
    fjs_sb_init(&sb);
    ok = push_name_message(vm, &sb, this_val, &result);
    if (ok) {
        result = fjs_sb_finish(vm, &sb);
        if (result == JS_EMPTY) {
            fjs_vm_raise_oom(vm);
            result = JS_EXC;
        }
    } else {
        fjs_sb_free(&sb);
        if (result != JS_EXC) {
            fjs_vm_raise_oom(vm);
            result = JS_EXC;
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return result;
}

/* ---- stack ---- */

/* "Name: message" followed by one "    at ..." line per recorded frame,
 * innermost first. */
JSValue fjs_error_stack_string(FjsVM *vm, JSValue error) {
    FjsErrorObject *err = (FjsErrorObject *)JS_PTR(error);
    FjsStackTrace *t;
    FjsStrBuilder sb;
    JSValue result = JS_UNDEF;
    int ok;
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &error);
    FJS_HANDLE(vm, &result);
    fjs_sb_init(&sb);
    ok = push_name_message(vm, &sb, error, &result);
    for (t = err->stack_trace; ok && t; t = t->next) {
        FjsString *file = JS_IS_STRING(t->filename) ? (FjsString *)JS_PTR(t->filename) : 0;
        FjsString *name = JS_IS_STRING(t->function_name) ? (FjsString *)JS_PTR(t->function_name) : 0;
        if (file == 0) {
            continue;
        }
        ok = fjs_sb_push_ascii(&sb, "\n    at ", 8);
        if (ok && name && name->length) {
            ok = fjs_sb_push_string(vm, &sb, name) && fjs_sb_push_ascii(&sb, " (", 2);
        }
        if (ok) {
            ok = fjs_sb_push_string(vm, &sb, file) && fjs_sb_push_ascii(&sb, ":", 1)
                && push_u32(&sb, t->line) && fjs_sb_push_ascii(&sb, ":", 1) && push_u32(&sb, t->column);
        }
        if (ok && name && name->length) {
            ok = fjs_sb_push_ascii(&sb, ")", 1);
        }
    }
    if (ok) {
        result = fjs_sb_finish(vm, &sb);
        if (result == JS_EMPTY) {
            fjs_vm_raise_oom(vm);
            result = JS_EXC;
        }
    } else {
        fjs_sb_free(&sb);
        if (result != JS_EXC) {
            fjs_vm_raise_oom(vm);
            result = JS_EXC;
        }
    }
    FJS_HANDLE_SCOPE_END(vm);
    return result;
}

/* Error.prototype.stack: computed on first access, then cached as an own
 * data property of the error. */
static JSValue bi_error_stack_get(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_to_object(vm, this_val);
    JSValue stack = JS_UNDEF;
    (void)argc;
    (void)argv;
    (void)new_target;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    if (!fjs_is_error_object(o) || o == JS_BOX_PTR(vm->intr.error_prototypes[FJS_ERR_ERROR])) {
        return JS_UNDEF;
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &o);
    FJS_HANDLE(vm, &stack);
    stack = fjs_error_stack_string(vm, o);
    if (stack == JS_EXC) {
        FJS_HANDLE_SCOPE_END(vm);
        return JS_EXC;
    }
    if (JS_IS_STRING(stack)
        && fjs_object_define_data(vm, FJS_OBJ(o), vm->wk[FJS_WK_stack], stack,
                                  PROP_WRITABLE | PROP_CONFIGURABLE) != FJS_OK) {
        fjs_vm_raise_oom(vm);
        stack = JS_EXC;
    }
    FJS_HANDLE_SCOPE_END(vm);
    return stack;
}

static JSValue bi_error_stack_set(FjsVM *vm, JSValue this_val, int argc, JSValue *argv, JSValue new_target) {
    JSValue o = fjs_to_object(vm, this_val);
    JSValue v = fjs_arg(argc, argv, 0);
    (void)new_target;
    if (o == JS_EXC) {
        return JS_EXC;
    }
    FJS_HANDLE_SCOPE(vm);
    FJS_HANDLE(vm, &o);
    FJS_HANDLE(vm, &v);
    if (fjs_object_define_data(vm, FJS_OBJ(o), vm->wk[FJS_WK_stack], v, PROP_WRITABLE | PROP_CONFIGURABLE) != FJS_OK) {
        fjs_vm_raise_oom(vm);
        o = JS_EXC;
    }
    FJS_HANDLE_SCOPE_END(vm);
    return JS_IS_OBJECT(o) ? JS_UNDEF : JS_EXC;
}

/* ---- installation ---- */

int fjs_init_errors(FjsVM *vm) {
    u32 attrs = PROP_WRITABLE | PROP_CONFIGURABLE;
    int i;
    FjsObject *proto;
    for (i = 0; i < FJS_ERR_AGGREGATE; i++) {
        JSValue pv = fjs_object_new_inline(vm, vm->intr.object_prototype, 4);
        JSValue c;
        if (!JS_IS_OBJECT(pv)) {
            return FJS_EXCEPTION;
        }
        proto = FJS_OBJ(pv);
        vm->intr.error_prototypes[i] = proto;
        c = fjs_def_function(vm, vm->global_object, error_cstr[i], 1, attrs, error_constructors[i]);
        if (c == JS_EMPTY) {
            return FJS_EXCEPTION;
        }
        vm->intr.error_functions[i] = FJS_OBJ(c);
        FJS_OBJ(c)->flags |= OBJ_CONSTRUCTOR;
        fjs_def_value(vm, FJS_OBJ(c), "prototype", JS_BOX_PTR(proto), PROP_WRITABLE);
        fjs_def_value(vm, proto, "constructor", c, attrs);
        fjs_def_value(vm, proto, "name", fjs_string_from_ascii(vm, error_cstr[i], (u32)strlen(error_cstr[i])), attrs);
    }
    proto = vm->intr.error_prototypes[FJS_ERR_ERROR];
    fjs_def_value(vm, proto, "message", vm->s_empty_string, attrs);
    fjs_def_method(vm, proto, "toString", 0, bi_error_to_string);
    fjs_def_accessor(vm, proto, "stack", bi_error_stack_get, bi_error_stack_set);
    return FJS_OK;
}
