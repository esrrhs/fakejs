/* Unit test registry. Plain table-driven: the fakecc class dialect has no
 * static constructors, so every test file exports fjs_test_<name>() and
 * test_main.cpp lists them. */
#ifndef FAKEJS_TESTS_H
#define FAKEJS_TESTS_H

typedef int (*FjsTestFn)(void);

typedef struct FjsTestEntry {
    const char *name;
    FjsTestFn fn;
} FjsTestEntry;

/* Shared counters updated by CHECK macros. */
extern int fjs_test_failures;
extern int fjs_test_checks;

#define CHECK(cond) do { \
    fjs_test_checks++; \
    if (!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        fjs_test_failures++; \
    } \
} while (0)

#define CHECK_STR(got, want) do { \
    fjs_test_checks++; \
    if (strcmp((got), (want)) != 0) { \
        printf("FAIL %s:%d: got \"%s\" want \"%s\"\n", __FILE__, __LINE__, (got), (want)); \
        fjs_test_failures++; \
    } \
} while (0)

/* Every test file exports one of these; add it to TESTS in test_main.cpp. */
int fjs_test_numconv(void);
int fjs_test_object(void);
int fjs_test_gc(void);

#endif
