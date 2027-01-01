/* Exact number <-> string conversions. The expected values come from
 * Python (repr / float()) and from the ECMA-262 fixed/exponential rules. */
#include "tests.h"
#include "fakejs_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static double from_hex(const char *hex) {
    union { double d; u64 u; } c;
    c.u = strtoull(hex, 0, 16);
    return c.d;
}

static u64 bits_of(double d) {
    union { double d; u64 u; } c;
    c.d = d;
    return c.u;
}

static void check_tostring(const char *hex, const char *want) {
    char buf[64];
    int n = fjs_number_to_string_buffer(from_hex(hex), buf);
    buf[n] = 0;
    CHECK_STR(buf, want);
}

static void check_parse(const char *text, const char *want_hex) {
    double d = 0;
    char got[32];
    int ok = fjs_strtod_ascii(text, (u32)strlen(text), &d);
    if (want_hex == 0) {
        CHECK(ok == 0);
        return;
    }
    CHECK(ok == 1);
    snprintf(got, sizeof got, "%016llx", bits_of(d));
    CHECK_STR(got, want_hex);
}

static void check_fixed(const char *hex, int f, const char *want) {
    char buf[1300];
    int n = fjs_number_to_fixed(from_hex(hex), f, buf);
    buf[n] = 0;
    CHECK_STR(buf, want);
}

static void check_exp(const char *hex, int f, const char *want) {
    char buf[1300];
    int n = fjs_number_to_exponential(from_hex(hex), f, buf);
    buf[n] = 0;
    CHECK_STR(buf, want);
}

static void check_prec(const char *hex, int p, const char *want) {
    char buf[1300];
    int n = fjs_number_to_precision(from_hex(hex), p, buf);
    buf[n] = 0;
    CHECK_STR(buf, want);
}

int fjs_test_numconv(void) {
    /* shortest round-trip digits and the toString(10) layout rules */
    check_tostring("3ff0000000000000", "1");
    check_tostring("8000000000000000", "0");
    check_tostring("3fb999999999999a", "0.1");
    check_tostring("3fd3333333333333", "0.3");
    check_tostring("3ff0000000000001", "1.0000000000000002");
    check_tostring("4005bf0a8b145769", "2.718281828459045");
    check_tostring("4340000000000000", "9007199254740992");
    check_tostring("4340000000000001", "9007199254740994");
    check_tostring("433fffffffffffff", "9007199254740991");
    check_tostring("44b52d02c7e14af6", "1e+23");
    check_tostring("44b52d02c7e14af5", "9.999999999999997e+22");
    check_tostring("435276cf15c82051", "20788725506146628");
    check_tostring("3eb0c6f7a0b5ed8d", "0.000001");
    check_tostring("3eb0c6f7a0b5ed8c", "9.999999999999997e-7");
    check_tostring("3e7ad7f29abcaf48", "1e-7");
    check_tostring("3e7ad7f29abcaf47", "9.999999999999998e-8");
    check_tostring("44b52d02c7e14af6", "1e+23");
    check_tostring("44b52d02c7e14af7", "1.0000000000000001e+23");
    check_tostring("0000000000000001", "5e-324");
    check_tostring("000fffffffffffff", "2.225073858507201e-308");
    check_tostring("0010000000000000", "2.2250738585072014e-308");
    check_tostring("7fefffffffffffff", "1.7976931348623157e+308");
    check_tostring("00000000000007e8", "1e-320");
    check_tostring("3ff0000000000000", "1");
    check_tostring("4059000000000000", "100");
    check_tostring("3ff8000000000000", "1.5");
    check_tostring("40fe240000000000", "123456");
    
    check_tostring("415e740640000000", "7983129");
    check_tostring("3fee666666666666", "0.95");
    check_tostring("3fefd70a3d70a3d7", "0.995");
    check_tostring("3fb999999999999a", "0.1");
    check_tostring("3ff8000000000000", "1.5");
    check_tostring("7ff8000000000000", "NaN");
    check_tostring("7ff0000000000000", "Infinity");
    check_tostring("fff0000000000000", "-Infinity");
    check_tostring("8000000000000000", "0");
    check_tostring("bff0000000000000", "-1");
    check_tostring("bf9999999999999a", "-0.025");
    check_tostring("bff0000000000000", "-1");

    /* string -> number, correctly rounded */
    check_parse("0.1", "3fb999999999999a");
    check_parse("1e23", "44b52d02c7e14af6");
    check_parse("9007199254740993", "4340000000000000");
    check_parse("2.2250738585072011e-308", "000fffffffffffff");
    check_parse("1.7976931348623157e308", "7fefffffffffffff");
    check_parse("0.1000000000000000055511151231257827", "3fb999999999999a");
    check_parse("123456789012345678901234567890", "45f8ee90ff6c373e");
    check_parse("4.9406564584124654e-324", "0000000000000001");
    check_parse("1.0000000000000002", "3ff0000000000001");
    check_parse("5e-324", "0000000000000001");
    check_parse("1e308", "7fe1ccf385ebc8a0");
    check_parse("3.14159265358979323846264338327950288", "400921fb54442d18");
    check_parse("2.2250738585072014e-308", "0010000000000000");
    check_parse("0.30000000000000004", "3fd3333333333334");
    check_parse("263953100405240", "42ee020bd92f3f00");
    check_parse("0x10", "4030000000000000");
    check_parse("0b101", "4014000000000000");
    check_parse("0o17", "402e000000000000");
    check_parse("-0", "8000000000000000");
    check_parse(" +0 ", "0000000000000000");
    check_parse("", "0000000000000000");
    check_parse("   ", "0000000000000000");
    check_parse("Infinity", "7ff0000000000000");
    check_parse("-Infinity", "fff0000000000000");
    check_parse("1e309", "7ff0000000000000");
    check_parse("1e-400", "0000000000000000");
    check_parse("abc", 0);
    check_parse("1e", 0);
    check_parse("0x", 0);
    check_parse("1 2", 0);
    check_parse("1e+", 0);
    check_parse(".", 0);

    /* toFixed */
    check_fixed("3ff8000000000000", 0, "2");
    check_fixed("3ff8000000000000", 2, "1.50");
    check_fixed("3ff0000000000000", 2, "1.00");
    check_fixed("bff0000000000000", 2, "-1.00");
    check_fixed("3fb999999999999a", 20, "0.10000000000000000555");
    check_fixed("40fe240000000000", 2, "123456.00");
    check_fixed("3fe0000000000000", 1, "0.5");
    check_fixed("3fe0000000000000", 0, "1");
    check_fixed("3fd3333333333333", 1, "0.3");
    check_fixed("3fb999999999999a", 1, "0.1");
    check_fixed("0000000000000001", 2, "0.00");
    check_fixed("8000000000000000", 2, "0.00");
    check_fixed("bff0000000000000", 0, "-1");
    check_fixed("bf9999999999999a", 2, "-0.03");
    check_fixed("4058ff3cfc79c16c", 2, "99.99");
    check_fixed("4058ff3cfc79c16c", 1, "100.0");
    check_fixed("0000000000000001", 100, "0.0000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000000");

    /* toExponential */
    check_exp("3ff8000000000000", 2, "1.50e+0");
    check_exp("3ff8000000000000", 0, "2e+0");
    check_exp("3fb999999999999a", 3, "1.000e-1");
    check_exp("4058ff3cfc79c16c", 1, "1.0e+2");
    check_exp("3fb999999999999a", 20, "1.00000000000000005551e-1");
    check_exp("0000000000000001", 3, "4.941e-324");
    check_exp("bff0000000000000", 0, "-1e+0");

    /* toPrecision */
    check_prec("3ff8000000000000", 3, "1.50");
    check_prec("3fb999999999999a", 3, "0.100");
    check_prec("3fb999999999999a", 1, "0.1");
    check_prec("3fb999999999999a", 21, "0.100000000000000005551");
    check_prec("3fb999999999999a", 22, "0.1000000000000000055511");
    check_prec("4058ff3cfc79c16c", 2, "1.0e+2");
    check_prec("0000000000000001", 3, "4.94e-324");
    check_prec("bff0000000000000", 2, "-1.0");
    check_prec("8000000000000000", 2, "0.0");

    return 0;
}
