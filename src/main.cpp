/* Command line: run scripts. */
#include "fakejs/fakejs.h"
#include "fakejs_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_help(void) {
    printf("FakeJS %s - ECMAScript engine\n\n", fjs_version());
    printf("Usage:\n");
    printf("  fjs --help | --version | --list-backends\n");
    printf("  fjs [options] [-e <source> | <file>...]\n\n");
    printf("Options:\n");
    printf("  --backend <name>        interp (default)\n");
    printf("  -e <source>             evaluate source text; prints the completion value\n");
    printf("  --gc-stress <n>         collect garbage every n allocations\n");
    printf("  --trace-gc              print a line per collection\n");
    printf("  --dump-bytecode         print compiled functions\n");
    printf("  --stack-trace-limit <n> frames recorded in error stacks (default 10)\n");
    printf("  --heap-limit-mb <n>     heap limit in MiB (default 256)\n");
}

static void print_backends(void) {
    int i;
    for (i = 0; i < fjs_backend_count(); i++) {
        printf("%s\t%s\t%s\n", fjs_backend_name(i), fjs_backend_enabled(i) ? "available" : "unavailable",
               fjs_backend_description(i));
    }
}

/* Default uncaught-exception reporting: "Uncaught TypeError: msg" plus the
 * recorded stack. */
static void report_uncaught(FjsEngine *engine, fjs_value exception, void *user_data) {
    const FjsErrorInfo *info;
    (void)exception;
    (void)user_data;
    info = fjs_get_error_info(engine);
    if (info->name && info->name[0]) {
        fprintf(stderr, "Uncaught %s%s%s\n", info->name, info->message && info->message[0] ? ": " : "",
                info->message ? info->message : "");
    } else {
        fprintf(stderr, "Uncaught %s\n", info->message ? info->message : "");
    }
    if (info->stack && info->stack[0]) {
        fprintf(stderr, "%s\n", info->stack);
    }
}

static int print_value(FjsEngine *engine, fjs_value v) {
    const char *text;
    unsigned long length;
    if (fjs_is_undefined(v)) {
        return 0;
    }
    if (fjs_to_string_utf8(engine, v, &text, &length) != FJS_OK) {
        report_uncaught(engine, fjs_get_exception(engine), 0);
        fjs_clear_exception(engine);
        return 1;
    }
    printf("%.*s\n", (int)length, text);
    return 0;
}

static int run_source(FjsEngine *engine, const char *source, const char *filename, int print) {
    int status = fjs_eval(engine, source, (unsigned long)strlen(source), filename);
    int failed = 0;
    if (status == FJS_OK) {
        if (print) {
            failed = print_value(engine, fjs_get_result(engine));
        }
    } else if (status == FJS_NOT_IMPLEMENTED) {
        fprintf(stderr, "fjs: JavaScript execution is not implemented yet (backend: %s)\n",
                fjs_backend_name(fjs_engine_backend(engine)));
        failed = 1;
    } else if (status == FJS_OUT_OF_MEMORY) {
        fprintf(stderr, "fjs: out of memory\n");
        failed = 1;
    } else {
        report_uncaught(engine, fjs_get_exception(engine), 0);
        fjs_clear_exception(engine);
        failed = 1;
    }
    if (fjs_run_microtasks(engine) != FJS_OK) {
        failed = 1;
    }
    return failed;
}

typedef struct FjsScript {
    char *text;          /* malloc'd file contents, or the -e argument */
    const char *filename;
    int from_file;
} FjsScript;

#define MAX_SCRIPTS 64

int main(int argc, char **argv) {
    int i;
    int backend = FJS_BACKEND_INTERP;
    int failed = 0;
    unsigned long heap_limit = 256ul * 1024ul * 1024ul;
    const char *gc_stress = 0;
    const char *trace_limit = 0;
    const char *option_trace_gc = 0;
    const char *option_dump = 0;
    FjsEngine *engine;
    FjsScript scripts[MAX_SCRIPTS];
    int n_scripts = 0;

    for (i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (arg[0] != '-' || arg[1] == 0) {
            break;
        }
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            print_help();
            return 0;
        }
        if (strcmp(arg, "--version") == 0) {
            printf("FakeJS %s\n", fjs_version());
            return 0;
        }
        if (strcmp(arg, "--list-backends") == 0) {
            print_backends();
            return 0;
        }
        if (strcmp(arg, "--") == 0) {
            i++;
            break;
        }
        if (strcmp(arg, "-e") == 0) {
            break;  /* scripts follow */
        }
        if (strcmp(arg, "--backend") == 0 && i + 1 < argc) {
            if (fjs_parse_backend(argv[++i], &backend) != FJS_OK) {
                fprintf(stderr, "fjs: unknown backend: %s\n", argv[i]);
                return 2;
            }
        } else if (strcmp(arg, "--gc-stress") == 0 && i + 1 < argc) {
            gc_stress = argv[++i];
        } else if (strcmp(arg, "--trace-gc") == 0) {
            option_trace_gc = "1";
        } else if (strcmp(arg, "--dump-bytecode") == 0) {
            option_dump = "1";
        } else if (strcmp(arg, "--stack-trace-limit") == 0 && i + 1 < argc) {
            trace_limit = argv[++i];
        } else if (strcmp(arg, "--heap-limit-mb") == 0 && i + 1 < argc) {
            heap_limit = (unsigned long)strtoul(argv[++i], 0, 10) * 1024ul * 1024ul;
        } else {
            fprintf(stderr, "fjs: unknown option: %s\n", arg);
            print_help();
            return 2;
        }
    }
    if (!fjs_backend_enabled(backend)) {
        fprintf(stderr, "fjs: backend is not available in this build: %s\n", fjs_backend_name(backend));
        return 2;
    }
    /* the remaining arguments: -e sources and files, in order */
    for (; i < argc; i++) {
        if (n_scripts >= MAX_SCRIPTS) {
            fprintf(stderr, "fjs: too many scripts (at most %d)\n", MAX_SCRIPTS);
            return 2;
        }
        if (strcmp(argv[i], "-e") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "fjs: -e requires source text\n");
                return 2;
            }
            scripts[n_scripts].text = argv[++i];
            scripts[n_scripts].filename = "<command>";
            scripts[n_scripts].from_file = 0;
            n_scripts++;
        } else if (argv[i][0] == '-' && argv[i][1] != 0) {
            fprintf(stderr, "fjs: unknown option: %s\n", argv[i]);
            return 2;
        } else {
            unsigned long length;
            char *text = fjs_pal_load_file(argv[i], &length);
            if (text == 0) {
                fprintf(stderr, "fjs: cannot read %s\n", argv[i]);
                return 2;
            }
            scripts[n_scripts].text = text;
            scripts[n_scripts].filename = argv[i];
            scripts[n_scripts].from_file = 1;
            n_scripts++;
        }
    }
    if (n_scripts == 0) {
        printf("FakeJS %s\n", fjs_version());
        print_backends();
        return 0;
    }
    engine = fjs_engine_create(backend, heap_limit);
    if (engine == 0) {
        fprintf(stderr, "fjs: could not create the engine\n");
        failed = 2;
    } else {
        fjs_set_uncaught_handler(engine, report_uncaught, 0);
        if (gc_stress) {
            fjs_set_option(engine, "gc_stress", gc_stress);
        }
        if (trace_limit) {
            fjs_set_option(engine, "stack_trace_limit", trace_limit);
        }
        if (option_trace_gc) {
            fjs_set_option(engine, "trace_gc", option_trace_gc);
        }
        if (option_dump) {
            fjs_set_option(engine, "dump_bytecode", option_dump);
        }
        for (i = 0; i < n_scripts; i++) {
            failed |= run_source(engine, scripts[i].text, scripts[i].filename, !scripts[i].from_file);
        }
        fjs_engine_destroy(engine);
    }
    for (i = 0; i < n_scripts; i++) {
        if (scripts[i].from_file) {
            fjs_pal_free(scripts[i].text);
        }
    }
    return failed ? 1 : 0;
}
