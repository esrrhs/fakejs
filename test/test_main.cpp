#include "tests.h"
#include "fakejs_internal.h"

#include <stdio.h>
#include <string.h>

int fjs_test_failures = 0;
int fjs_test_checks = 0;

static const FjsTestEntry TESTS[] = {
    { "numconv", fjs_test_numconv },
    { "object", fjs_test_object },
    { "gc", fjs_test_gc },
};

int main(int argc, char **argv) {
    u32 i;
    int failed = 0;
    for (i = 0; i < sizeof TESTS / sizeof TESTS[0]; i++) {
        int before = fjs_test_failures;
        int checks_before = fjs_test_checks;
        TESTS[i].fn();
        printf("%-16s %s (%d checks)\n", TESTS[i].name,
               fjs_test_failures == before ? "ok" : "FAILED", fjs_test_checks - checks_before);
        if (fjs_test_failures != before) {
            failed = 1;
        }
    }
    printf("%s: %d checks, %d failures\n", failed ? "FAILURE" : "PASS", fjs_test_checks, fjs_test_failures);
    (void)argc;
    (void)argv;
    return failed;
}
