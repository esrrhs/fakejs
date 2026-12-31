package fakejs;

int printf(char *fmt, ...);
int fjs_streq(char *a, char *b);

char *fjs_version(void);
char *fjs_backend_name(int backend);
int fjs_parse_backend(char *name, int *out);
int fjs_backend_count(void);
int fjs_backend_enabled(int backend);
char *fjs_backend_description(int backend);
typedef struct FjsEngine FjsEngine;
FjsEngine *fjs_engine_create(int backend, unsigned long heap_limit_bytes);
void fjs_engine_destroy(FjsEngine *engine);
int fjs_eval(FjsEngine *engine, char *source, unsigned long length, char *filename);

int fjs_strlen(char *s) {
    int n = 0;
    if (s == 0) return 0;
    while (s[n] != 0) n = n + 1;
    return n;
}

void print_help(void) {
    printf("FakeJS %s - ECMAScript engine skeleton for fakeos browser\n\n", fjs_version());
    printf("Usage:\n");
    printf("  fjs --help\n");
    printf("  fjs --version\n");
    printf("  fjs --list-backends\n");
    printf("  fjs [--backend interp|fakecc|tcc|gcc|llvm] -e <source>\n");
    printf("  fjs [--backend interp|fakecc|tcc|gcc|llvm] <file>\n\n");
    printf("The default backend is interp. JavaScript execution is not implemented yet.\n");
}

void print_backends(void) {
    int i;
    for (i = 0; i < fjs_backend_count(); i = i + 1) {
        char *state = "planned";
        if (!fjs_backend_enabled(i)) {
            state = "disabled";
        }
        printf("%s\t%s\t%s\n", fjs_backend_name(i), state, fjs_backend_description(i));
    }
}

int main(int argc, char **argv) {
    int i = 1;
    int backend = 0;
    int expression = 0;
    FjsEngine *engine;
    int status;

    if (argc == 1) {
        printf("FakeJS %s\n", fjs_version());
        print_backends();
        return 0;
    }
    if (fjs_streq(argv[1], "--help") || fjs_streq(argv[1], "-h")) {
        if (argc != 2) return 2;
        print_help();
        return 0;
    }
    if (fjs_streq(argv[1], "--version")) {
        if (argc != 2) return 2;
        printf("FakeJS %s\n", fjs_version());
        return 0;
    }
    if (fjs_streq(argv[1], "--list-backends")) {
        if (argc != 2) return 2;
        print_backends();
        return 0;
    }
    if (fjs_streq(argv[1], "--backend")) {
        if (argc < 3) {
            printf("fjs: --backend requires a value\n");
            return 2;
        }
        if (fjs_parse_backend(argv[2], &backend) != 0) {
            printf("fjs: unknown backend: %s\n", argv[2]);
            return 2;
        }
        i = 3;
    }
    if (i >= argc) {
        printf("fjs: missing script\n");
        return 2;
    }
    if (fjs_streq(argv[i], "-e")) {
        expression = 1;
        if (argc != i + 2) {
            print_help();
            return 2;
        }
    } else if (argc != i + 1 || argv[i][0] == '-') {
        print_help();
        return 2;
    }

    engine = fjs_engine_create(backend, 256 * 1024 * 1024);
    if (engine == 0) {
        printf("fjs: backend is disabled or invalid: %s\n", fjs_backend_name(backend));
        return 2;
    }
    if (expression) {
        status = fjs_eval(engine, argv[i + 1], (unsigned long)fjs_strlen(argv[i + 1]), "<command>");
    } else {
        status = fjs_eval(engine, "", 0, argv[i]);
    }
    fjs_engine_destroy(engine);
    if (status == 1) {
        printf("fjs: JavaScript execution is not implemented yet (backend: %s)\n", fjs_backend_name(backend));
        return 3;
    }
    return status == 0 ? 0 : 1;
}
