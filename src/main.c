#include "fakejs_internal.h"

#include <stdio.h>
#include <string.h>

static void print_help(void) {
    printf("FakeJS %s - ECMAScript engine skeleton for fakeos browser\n\n", fjs_version());
    printf("Usage:\n");
    printf("  fjs --help\n");
    printf("  fjs --version\n");
    printf("  fjs --list-backends\n");
    printf("  fjs [--backend interp|fakecc|tcc|gcc|llvm] -e <source>\n");
    printf("  fjs [--backend interp|fakecc|tcc|gcc|llvm] <file>\n\n");
    printf("The default backend is interp. JavaScript execution is not implemented yet.\n");
}

static void print_backends(void) {
    int i;
    for (i = 0; i < fjs_backend_count(); i = i + 1) {
        const char *state = fjs_backend_enabled(i) ? "planned" : "disabled";
        printf("%s\t%s\t%s\n", fjs_backend_name(i), state, fjs_backend_description(i));
    }
}

int main(int argc, char **argv) {
    int i = 1;
    int backend = FJS_BACKEND_INTERP;
    int expression = 0;
    FjsEngine *engine;
    int status;

    if (argc == 1) {
        printf("FakeJS %s\n", fjs_version());
        print_backends();
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        if (argc != 2) return 2;
        print_help();
        return 0;
    }
    if (strcmp(argv[1], "--version") == 0) {
        if (argc != 2) return 2;
        printf("FakeJS %s\n", fjs_version());
        return 0;
    }
    if (strcmp(argv[1], "--list-backends") == 0) {
        if (argc != 2) return 2;
        print_backends();
        return 0;
    }
    if (strcmp(argv[1], "--backend") == 0) {
        if (argc < 3) {
            fprintf(stderr, "fjs: --backend requires a value\n");
            return 2;
        }
        if (fjs_parse_backend(argv[2], &backend) != FJS_OK) {
            fprintf(stderr, "fjs: unknown backend: %s\n", argv[2]);
            return 2;
        }
        i = 3;
    }
    if (i >= argc) {
        fprintf(stderr, "fjs: missing script\n");
        return 2;
    }
    if (strcmp(argv[i], "-e") == 0) {
        expression = 1;
        if (argc != i + 2) {
            print_help();
            return 2;
        }
    } else if (argc != i + 1 || argv[i][0] == '-') {
        print_help();
        return 2;
    }

    engine = fjs_engine_create(backend, 256ul * 1024ul * 1024ul);
    if (engine == 0) {
        fprintf(stderr, "fjs: backend is disabled or invalid: %s\n", fjs_backend_name(backend));
        return 2;
    }
    if (expression) {
        status = fjs_eval(engine, argv[i + 1], (unsigned long)strlen(argv[i + 1]), "<command>");
    } else {
        status = fjs_eval(engine, "", 0, argv[i]);
    }
    fjs_engine_destroy(engine);
    if (status == FJS_NOT_IMPLEMENTED) {
        fprintf(stderr, "fjs: JavaScript execution is not implemented yet (backend: %s)\n",
                fjs_backend_name(backend));
        return 3;
    }
    return status == FJS_OK ? 0 : 1;
}
