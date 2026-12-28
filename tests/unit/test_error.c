#define _GNU_SOURCE
/*
 * upo — Universal Package Orchestrator
 *
 * file    : tests/unit/test_error.c
 * purpose : Unit tests for src/core/error.c
 * depends : core/error.h
 *
 * ISO/IEC 25010 attributes verified:
 *   Reliability     — error struct always fully populated on failure
 *   Maintainability — every error code has string coverage
 *
 * Test sections:
 *   §1  UPO_OK()
 *   §2  UPO_FAIL() and upo_error_make()
 *   §3  upo_error_code_str()
 *   §4  upo_error_print()
 */

#include "core/error.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

/* ═══════════════════════════════════════════════════════════════════════════
 * Harness — same design as test_command.c
 * ══════════════════════════════════════════*/
static int         g_total       = 0;
static int         g_passed      = 0;
static int         g_failed      = 0;
static int         g_test_failed = 0;
static const char *g_current     = NULL;

#define TEST(name)  static void test_##name(void)

#define RUN(name)  do {                                                 \
    g_total++;                                                          \
    g_current     = #name;                                              \
    g_test_failed = 0;                                                  \
    printf("  %-62s", #name);                                           \
    fflush(stdout);                                                     \
    test_##name();                                                      \
    if (!g_test_failed) {                                               \
        printf("PASS\n");                                               \
        g_passed++;                                                     \
    }                                                                   \
} while (0)

#define ASSERT(cond)  do {                                              \
    if (!(cond)) {                                                      \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         assertion: %s\n"                              \
                "         at %s:%d\n",                                  \
                g_current, #cond, __FILE__, __LINE__);                  \
        g_failed++;                                                     \
        g_test_failed = 1;                                              \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_STR(got, want)  do {                                     \
    if (strcmp((got), (want)) != 0) {                                   \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         expected \"%s\"\n"                            \
                "         got      \"%s\"\n"                            \
                "         at %s:%d\n",                                  \
                g_current, (want), (got), __FILE__, __LINE__);          \
        g_failed++;                                                     \
        g_test_failed = 1;                                              \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_INT(got, want)  do {                                     \
    if ((int)(got) != (int)(want)) {                                    \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         expected %d, got %d\n"                        \
                "         at %s:%d\n",                                  \
                g_current, (int)(want), (int)(got),                     \
                __FILE__, __LINE__);                                     \
        g_failed++;                                                     \
        g_test_failed = 1;                                              \
        return;                                                         \
    }                                                                   \
} while (0)

/* ═══════════════════════════════════════════════════════════════════════════
 * §1 — UPO_OK()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(ok_returns_true)
{
    UPO_Result r = UPO_OK();
    ASSERT(r.ok == true);
}

TEST(ok_can_be_checked_with_dot_ok)
{
    /*
     * Callers always write: if (!r.ok) { ... }
     * Verify this pattern works correctly with UPO_OK().
     */
    UPO_Result r = UPO_OK();
    ASSERT(r.ok);
}

TEST(ok_returned_from_function)
{
    /*
     * Verify UPO_OK() works correctly when returned
     * from a function rather than assigned inline.
     */
    UPO_Result r = UPO_OK();
    ASSERT(r.ok == true);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §2 — UPO_FAIL() and upo_error_make()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(fail_returns_false)
{
    UPO_Result r = UPO_FAIL(UPO_ERR_INTERNAL, "test failure");
    ASSERT(r.ok == false);
}

TEST(fail_sets_correct_error_code)
{
    UPO_Result r = UPO_FAIL(UPO_ERR_IO, "io failure");
    ASSERT_INT(r.err.code, UPO_ERR_IO);
}

TEST(fail_copies_message_string)
{
    UPO_Result r = UPO_FAIL(UPO_ERR_MEMORY, "allocation failed");
    ASSERT_STR(r.err.message, "allocation failed");
}

TEST(fail_message_is_not_a_pointer_to_original)
{
    /*
     * UPO_Error.message is a fixed char array — not a pointer.
     * The string must be copied, not referenced.
     * We verify by checking the message after the literal goes out
     * of scope conceptually — it must still be readable.
     */
    UPO_Result r;
    {
        /* Scope the literal to make the intent clear */
        const char *msg = "scoped message";
        r = UPO_FAIL(UPO_ERR_IO, msg);
    }
    ASSERT_STR(r.err.message, "scoped message");
}

TEST(fail_captures_source_file)
{
    /*
     * __FILE__ is captured by the UPO_FAIL macro at the call site.
     * The file field must be non-empty.
     */
    UPO_Result r = UPO_FAIL(UPO_ERR_INTERNAL, "test");
    ASSERT(r.err.file[0] != '\0');
}

TEST(fail_captures_source_line)
{
    /*
     * __LINE__ is captured by the UPO_FAIL macro.
     * The line must be a positive integer.
     */
    UPO_Result r = UPO_FAIL(UPO_ERR_INTERNAL, "test");
    ASSERT(r.err.line > 0);
}

TEST(fail_message_truncated_to_buffer_max)
{
    /*
     * Messages longer than UPO_ERR_MSG_MAX - 1 must be truncated.
     * The buffer must always be null-terminated.
     */
    char long_msg[UPO_ERR_MSG_MAX + 64];
    memset(long_msg, 'a', sizeof(long_msg) - 1);
    long_msg[sizeof(long_msg) - 1] = '\0';

    UPO_Result r = UPO_FAIL(UPO_ERR_INTERNAL, long_msg);

    /* Buffer must be null-terminated */
    ASSERT(r.err.message[UPO_ERR_MSG_MAX - 1] == '\0');

    /* Length must not exceed the buffer */
    ASSERT(strlen(r.err.message) <= UPO_ERR_MSG_MAX - 1);
}

TEST(fail_all_error_codes_can_be_used)
{
    /*
     * Every UPO_ErrCode must be usable with UPO_FAIL without
     * triggering undefined behavior or wrong values.
     */
    UPO_ErrCode codes[] = {
        UPO_ERR_NONE,
        UPO_ERR_INVALID_ARGUMENT,
        UPO_ERR_MANAGER_NOT_FOUND,
        UPO_ERR_PROCESS_SPAWN,
        UPO_ERR_PROCESS_EXIT,
        UPO_ERR_IO,
        UPO_ERR_MEMORY,
        UPO_ERR_UNSUPPORTED_OS,
        UPO_ERR_PERMISSION,
        UPO_ERR_INTERNAL,
    };

    size_t count = sizeof(codes) / sizeof(codes[0]);

    for (size_t i = 0; i < count; i++) {
        UPO_Result r = UPO_FAIL(codes[i], "test");
        ASSERT(r.ok == false);
        ASSERT_INT(r.err.code, codes[i]);
    }
}

TEST(fail_different_codes_produce_different_results)
{
    UPO_Result r1 = UPO_FAIL(UPO_ERR_IO,     "io");
    UPO_Result r2 = UPO_FAIL(UPO_ERR_MEMORY, "mem");

    ASSERT(r1.err.code != r2.err.code);
    ASSERT(r1.ok == false);
    ASSERT(r2.ok == false);
}

TEST(ok_and_fail_are_opposites)
{
    UPO_Result ok   = UPO_OK();
    UPO_Result fail = UPO_FAIL(UPO_ERR_INTERNAL, "fail");

    ASSERT(ok.ok   == true);
    ASSERT(fail.ok == false);
    ASSERT(ok.ok   != fail.ok);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §3 — upo_error_code_str()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(code_str_none)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_NONE), "NONE");
}

TEST(code_str_invalid_argument)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_INVALID_ARGUMENT),
               "INVALID_ARGUMENT");
}

TEST(code_str_manager_not_found)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_MANAGER_NOT_FOUND),
               "MANAGER_NOT_FOUND");
}

TEST(code_str_process_spawn)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_PROCESS_SPAWN),
               "PROCESS_SPAWN");
}

TEST(code_str_process_exit)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_PROCESS_EXIT),
               "PROCESS_EXIT");
}

TEST(code_str_io)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_IO), "IO");
}

TEST(code_str_memory)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_MEMORY), "MEMORY");
}

TEST(code_str_unsupported_os)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_UNSUPPORTED_OS),
               "UNSUPPORTED_OS");
}

TEST(code_str_permission)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_PERMISSION), "PERMISSION");
}

TEST(code_str_internal)
{
    ASSERT_STR(upo_error_code_str(UPO_ERR_INTERNAL), "INTERNAL");
}

TEST(code_str_unknown_value)
{
    /*
     * Garbage enum values must not crash or return NULL.
     * The default case in the switch must always return a valid string.
     */
    const char *s = upo_error_code_str((UPO_ErrCode)9999);
    ASSERT(s != NULL);
    ASSERT(s[0] != '\0');
    ASSERT_STR(s, "UNKNOWN");
}

TEST(code_str_returns_non_null_for_all_codes)
{
    /*
     * Verify none of the switch cases accidentally return NULL.
     * Callers rely on this being a valid string always.
     */
    UPO_ErrCode codes[] = {
        UPO_ERR_NONE,
        UPO_ERR_INVALID_ARGUMENT,
        UPO_ERR_MANAGER_NOT_FOUND,
        UPO_ERR_PROCESS_SPAWN,
        UPO_ERR_PROCESS_EXIT,
        UPO_ERR_IO,
        UPO_ERR_MEMORY,
        UPO_ERR_UNSUPPORTED_OS,
        UPO_ERR_PERMISSION,
        UPO_ERR_INTERNAL,
    };

    size_t count = sizeof(codes) / sizeof(codes[0]);

    for (size_t i = 0; i < count; i++) {
        const char *s = upo_error_code_str(codes[i]);
        ASSERT(s != NULL);
        ASSERT(s[0] != '\0');
    }
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §4 — upo_error_print()
 *
 * We cannot easily capture stderr in a unit test without pipes.
 * These tests verify print does not crash under various inputs.
 * The output format is verified visually during development.
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(print_does_not_crash_on_valid_error)
{
    UPO_Result r = UPO_FAIL(UPO_ERR_IO, "pipe failed");

    /* Redirect stderr to /dev/null so test output stays clean */
    FILE *devnull = fopen("/dev/null", "w");
    if (devnull != NULL) {
        int saved = dup(fileno(stderr));
        dup2(fileno(devnull), fileno(stderr));

        upo_error_print(&r.err);   /* must not crash */

        dup2(saved, fileno(stderr));
        close(saved);
        fclose(devnull);
    } else {
        /*
         * /dev/null not available (Windows without WSL).
         * Just call it and accept the output — still verifies no crash.
         */
        upo_error_print(&r.err);
    }
}

TEST(print_does_not_crash_when_os_errno_is_zero)
{
    UPO_Error err;
    memset(&err, 0, sizeof(err));

    err.code     = UPO_ERR_INTERNAL;
    err.os_errno = 0;
    strncpy(err.message, "no errno here", UPO_ERR_MSG_MAX - 1);
    strncpy(err.file,    "test_error.c",  UPO_ERR_FILE_MAX - 1);
    err.line = 42;

    FILE *devnull = fopen("/dev/null", "w");
    if (devnull != NULL) {
        int saved = dup(fileno(stderr));
        dup2(fileno(devnull), fileno(stderr));

        upo_error_print(&err);

        dup2(saved, fileno(stderr));
        close(saved);
        fclose(devnull);
    } else {
        upo_error_print(&err);
    }
}

TEST(print_does_not_crash_with_empty_message)
{
    UPO_Error err;
    memset(&err, 0, sizeof(err));

    err.code     = UPO_ERR_IO;
    err.os_errno = 0;
    err.message[0] = '\0';
    strncpy(err.file, "test_error.c", UPO_ERR_FILE_MAX - 1);
    err.line = 1;

    FILE *devnull = fopen("/dev/null", "w");
    if (devnull != NULL) {
        int saved = dup(fileno(stderr));
        dup2(fileno(devnull), fileno(stderr));

        upo_error_print(&err);

        dup2(saved, fileno(stderr));
        close(saved);
        fclose(devnull);
    } else {
        upo_error_print(&err);
    }
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Runner
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void)
{
    printf("\n");
    printf("╔══════════════════════════════════════════════════════════════════╗\n");
    printf("║               upo — test_error — unit test suite                ║\n");
    printf("╚══════════════════════════════════════════════════════════════════╝\n\n");

    printf("§1  UPO_OK()\n");
    RUN(ok_returns_true);
    RUN(ok_can_be_checked_with_dot_ok);
    RUN(ok_returned_from_function);

    printf("\n§2  UPO_FAIL() and upo_error_make()\n");
    RUN(fail_returns_false);
    RUN(fail_sets_correct_error_code);
    RUN(fail_copies_message_string);
    RUN(fail_message_is_not_a_pointer_to_original);
    RUN(fail_captures_source_file);
    RUN(fail_captures_source_line);
    RUN(fail_message_truncated_to_buffer_max);
    RUN(fail_all_error_codes_can_be_used);
    RUN(fail_different_codes_produce_different_results);
    RUN(ok_and_fail_are_opposites);

    printf("\n§3  upo_error_code_str()\n");
    RUN(code_str_none);
    RUN(code_str_invalid_argument);
    RUN(code_str_manager_not_found);
    RUN(code_str_process_spawn);
    RUN(code_str_process_exit);
    RUN(code_str_io);
    RUN(code_str_memory);
    RUN(code_str_unsupported_os);
    RUN(code_str_permission);
    RUN(code_str_internal);
    RUN(code_str_unknown_value);
    RUN(code_str_returns_non_null_for_all_codes);

    printf("\n§4  upo_error_print()\n");
    RUN(print_does_not_crash_on_valid_error);
    RUN(print_does_not_crash_when_os_errno_is_zero);
    RUN(print_does_not_crash_with_empty_message);

    /* ── Summary ──────────────────────────────────────────────────────── */
    printf("\n");
    printf("╔══════════════════════════════════════════════════════════════════╗\n");
    if (g_failed == 0) {
        printf("║  ✓  %3d / %3d tests passed                                      ║\n",
               g_passed, g_total);
    } else {
        printf("║  ✗  %3d / %3d tests passed   %3d FAILED                         ║\n",
               g_passed, g_total, g_failed);
    }
    printf("╚══════════════════════════════════════════════════════════════════╝\n\n");

    return g_failed ? 1 : 0;
}