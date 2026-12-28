/*
 * upo — Universal Package Orchestrator
 *
 * file    : tests/unit/test_command.c
 * purpose : Unit tests for src/core/command.c
 * depends : core/command.h, core/error.h
 *
 * ISO/IEC 25010 attributes verified:
 *   Reliability     — command never holds invalid state after failed add
 *   Security        — shell metacharacters rejected at input boundary
 *   Maintainability — every function and code path has explicit coverage
 *
 * Test sections:
 *   §1  upo_command_init
 *   §2  upo_command_add_package — valid inputs
 *   §3  upo_command_add_package — invalid inputs
 *   §4  upo_command_dedup
 *   §5  upo_command_validate
 *   §6  upo_operation_str
 *   §7  lifecycle integration
 */

#include "core/command.h"
#include "core/error.h"

#include <stdio.h>
#include <string.h>
#include <stdarg.h>

/* ═══════════════════════════════════════════════════════════════════════════
 * Harness
 *
 * Design notes:
 *   g_test_failed is reset before each test and checked after.
 *   This gives correct pass/fail accounting even when ASSERT returns early.
 *   ASSERT never corrupts the counter — it sets the flag and exits the test.
 * ═══════════════════════════════════════════════════════════════════════════ */

static int         g_total       = 0;
static int         g_passed      = 0;
static int         g_failed      = 0;
static int         g_test_failed = 0;   /* per-test flag, reset by RUN      */
static const char *g_current     = NULL;

/* ── Macros ──────────────────────────────────────────────────────────────── */

#define TEST(name)  static void test_##name(void)

#define RUN(name)  do {                                                 \
    g_total++;                                                          \
    g_current     = #name;                                              \
    g_test_failed = 0;                                                  \
    printf("  %-64s", #name);                                           \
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

#define ASSERT_OK(r)  do {                                              \
    if (!(r).ok) {                                                      \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         expected ok=true, got error: %s\n"            \
                "         at %s:%d\n",                                  \
                g_current, (r).err.message, __FILE__, __LINE__);        \
        g_failed++;                                                     \
        g_test_failed = 1;                                              \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_FAIL(r)  do {                                            \
    if ((r).ok) {                                                       \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         expected ok=false, got ok=true\n"             \
                "         at %s:%d\n",                                  \
                g_current, __FILE__, __LINE__);                         \
        g_failed++;                                                     \
        g_test_failed = 1;                                              \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_ERR(r, code_)  do {                                      \
    if ((r).ok) {                                                       \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         expected error %d, got ok=true\n"             \
                "         at %s:%d\n",                                  \
                g_current, (int)(code_), __FILE__, __LINE__);           \
        g_failed++;                                                     \
        g_test_failed = 1;                                              \
        return;                                                         \
    }                                                                   \
    if ((r).err.code != (code_)) {                                      \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         expected error code %d, got %d\n"             \
                "         at %s:%d\n",                                  \
                g_current, (int)(code_), (int)(r).err.code,             \
                __FILE__, __LINE__);                                     \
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
 * Helpers
 * ═══════════════════════════════════════════════════════════════════════════ */

/*
 * Build a name of exactly `len` 'a' characters.
 * buf must be at least len+1 bytes.
 */
static void make_name(char *buf, size_t len)
{
    for (size_t i = 0; i < len; i++)
        buf[i] = 'a';
    buf[len] = '\0';
}

/*
 * Fill cmd to exactly UPO_MAX_PACKAGES unique packages.
 * Returns 1 on success, 0 if any add fails.
 */
static int fill_to_capacity(UPO_Command *cmd)
{
    char name[16];
    for (int i = 0; i < UPO_MAX_PACKAGES; i++) {
        snprintf(name, sizeof(name), "pkg%d", i);
        if (!upo_command_add_package(cmd, name, NULL).ok)
            return 0;
    }
    return 1;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §1 — upo_command_init
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(init_zeroes_all_fields)
{
    UPO_Command cmd;
    memset(&cmd, 0xFF, sizeof(cmd));   /* poison memory */

    upo_command_init(&cmd);

    ASSERT(cmd.package_count    == 0);
    ASSERT(cmd.batch_count      == 0);
    ASSERT(cmd.operation        == UPO_OP_INSTALL);
    ASSERT(cmd.flags.dry_run      == false);
    ASSERT(cmd.flags.verbose      == false);
    ASSERT(cmd.flags.assume_yes   == false);
    ASSERT(cmd.flags.no_confirm   == false);
    ASSERT(cmd.flags.ignore_errors == false);
}

TEST(init_sets_default_operation_to_install)
{
    /*
     * UPO_OP_INSTALL == 0, but we verify explicitly because
     * callers depend on this default being set correctly.
     */
    UPO_Command cmd;
    memset(&cmd, 0xFF, sizeof(cmd));

    upo_command_init(&cmd);

    ASSERT_INT(cmd.operation, UPO_OP_INSTALL);
}

TEST(init_all_package_slots_are_empty)
{
    UPO_Command cmd;
    memset(&cmd, 0xFF, sizeof(cmd));

    upo_command_init(&cmd);

    for (int i = 0; i < UPO_MAX_PACKAGES; i++) {
        ASSERT(cmd.packages[i].name[0]       == '\0');
        ASSERT(cmd.packages[i].manager_id[0] == '\0');
        ASSERT(cmd.packages[i].confidence    == UPO_ROUTE_UNKNOWN);
    }
}

TEST(init_null_does_not_crash)
{
    /*
     * Null is caller error but must never segfault.
     * upo_command_init checks for null before memset.
     */
    upo_command_init(NULL);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §2 — upo_command_add_package: valid inputs
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(add_simple_package)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));

    ASSERT_INT(cmd.package_count, 1);
    ASSERT_STR(cmd.packages[0].name, "curl");
    ASSERT(cmd.packages[0].manager_id[0] == '\0');
    ASSERT_INT(cmd.packages[0].confidence, UPO_ROUTE_UNKNOWN);
}

TEST(add_npm_scoped_package)
{
    /* @ and / are both required for scoped npm packages */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "@nestjs/core", NULL));
    ASSERT_STR(cmd.packages[0].name, "@nestjs/core");
}

TEST(add_npm_types_package)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "@types/node", NULL));
    ASSERT_STR(cmd.packages[0].name, "@types/node");
}

TEST(add_pip_dotted_namespace)
{
    /* Dots are required for pip namespace packages */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "zope.interface", NULL));
    ASSERT_STR(cmd.packages[0].name, "zope.interface");
}

TEST(add_pip_hyphenated)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "python-dateutil", NULL));
    ASSERT_STR(cmd.packages[0].name, "python-dateutil");
}

TEST(add_apt_dev_package)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "libssl-dev", NULL));
    ASSERT_STR(cmd.packages[0].name, "libssl-dev");
}

TEST(add_apt_digit_hyphen_package)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "python3-pip", NULL));
    ASSERT_STR(cmd.packages[0].name, "python3-pip");
}

TEST(add_package_with_underscore)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "my_package", NULL));
    ASSERT_STR(cmd.packages[0].name, "my_package");
}

TEST(add_normalizes_name_to_lowercase)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "CURL", NULL));
    ASSERT_STR(cmd.packages[0].name, "curl");
}

TEST(add_normalizes_mixed_case_name)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "OpenSSL", NULL));
    ASSERT_STR(cmd.packages[0].name, "openssl");
}

TEST(add_explicit_manager_sets_confidence)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "pandas", "pip"));
    ASSERT_STR(cmd.packages[0].manager_id, "pip");
    ASSERT_INT(cmd.packages[0].confidence, UPO_ROUTE_EXPLICIT);
}

TEST(add_normalizes_manager_id_to_lowercase)
{
    /* "APT" and "apt" must resolve to the same registry entry */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", "APT"));
    ASSERT_STR(cmd.packages[0].manager_id, "apt");
}

TEST(add_manager_id_hyphen_is_valid)
{
    /* apt-get is a legitimate manager id */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", "apt-get"));
    ASSERT_STR(cmd.packages[0].manager_id, "apt-get");
}

TEST(add_manager_id_with_digit_is_valid)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "pandas", "pip3"));
    ASSERT_STR(cmd.packages[0].manager_id, "pip3");
}

TEST(add_null_manager_means_auto_detect)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));
    ASSERT(cmd.packages[0].manager_id[0] == '\0');
    ASSERT_INT(cmd.packages[0].confidence, UPO_ROUTE_UNKNOWN);
}

TEST(add_empty_string_manager_means_auto_detect)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", ""));
    ASSERT(cmd.packages[0].manager_id[0] == '\0');
    ASSERT_INT(cmd.packages[0].confidence, UPO_ROUTE_UNKNOWN);
}

TEST(add_multiple_packages_increments_count)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl",    NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "pandas",  NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "express", NULL));

    ASSERT_INT(cmd.package_count, 3);
    ASSERT_STR(cmd.packages[0].name, "curl");
    ASSERT_STR(cmd.packages[1].name, "pandas");
    ASSERT_STR(cmd.packages[2].name, "express");
}

TEST(add_package_at_exact_max_length)
{
    /* 214 chars — exactly at the limit — must succeed */
    UPO_Command cmd;
    upo_command_init(&cmd);

    char name[UPO_MAX_PACKAGE_LEN + 1];
    make_name(name, UPO_MAX_PACKAGE_LEN);

    ASSERT_OK(upo_command_add_package(&cmd, name, NULL));
    ASSERT_INT(cmd.package_count, 1);
}

TEST(add_fills_to_max_capacity)
{
    /* All 64 slots must accept packages without error */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT(fill_to_capacity(&cmd));
    ASSERT_INT(cmd.package_count, UPO_MAX_PACKAGES);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §3 — upo_command_add_package: invalid inputs
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(reject_null_cmd)
{
    ASSERT_ERR(upo_command_add_package(NULL, "curl", NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(reject_null_name)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, NULL, NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_empty_name)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_starting_with_dash)
{
    /*
     * Leading dash is an argument injection vector.
     * Some managers treat -name as an option flag, not a package.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "-malicious", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_semicolon)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl;rm -rf /", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_pipe)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl|whoami", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_ampersand)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl&ls", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_dollar)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "$(whoami)", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_backtick)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "`id`", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_backslash)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl\\evil", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_single_quote)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl'evil", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_double_quote)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl\"evil", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_newline)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl\nevil", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_carriage_return)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl\revil", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_tab)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl\tevil", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_non_printable_byte)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl\x01evil", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_with_del_byte)
{
    /* 0x7F DEL — non-printable, above standard ASCII range */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl\x7f" "evil", NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_name_one_over_max_length)
{
    /* 215 chars — one over the limit */
    UPO_Command cmd;
    upo_command_init(&cmd);

    char name[UPO_MAX_PACKAGE_LEN + 2];
    make_name(name, UPO_MAX_PACKAGE_LEN + 1);

    ASSERT_ERR(upo_command_add_package(&cmd, name, NULL),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_manager_id_with_semicolon)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl", "apt;evil"),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_manager_id_with_space)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl", "apt get"),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_manager_id_invalid_charset_after_normalize)
{
    /*
     * "APT!" normalizes to "apt!" — exclamation mark fails charset.
     * Verifies normalize-then-validate order is correct.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl", "APT!"),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_manager_id_over_max_length)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    char long_id[UPO_MANAGER_ID_MAX + 1];
    make_name(long_id, UPO_MANAGER_ID_MAX);

    ASSERT_ERR(upo_command_add_package(&cmd, "curl", long_id),
               UPO_ERR_INVALID_ARGUMENT);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(reject_65th_package_when_list_full)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT(fill_to_capacity(&cmd));
    ASSERT_INT(cmd.package_count, UPO_MAX_PACKAGES);

    ASSERT_ERR(upo_command_add_package(&cmd, "onemore", NULL),
               UPO_ERR_INVALID_ARGUMENT);

    /* count must be unchanged */
    ASSERT_INT(cmd.package_count, UPO_MAX_PACKAGES);
}

TEST(command_state_unchanged_after_failed_add)
{
    /*
     * Critical invariant: if add_package returns UPO_FAIL the command
     * must be in exactly the same state as before the call.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));
    ASSERT_INT(cmd.package_count, 1);

    ASSERT_FAIL(upo_command_add_package(&cmd, "", NULL));

    ASSERT_INT(cmd.package_count, 1);
    ASSERT_STR(cmd.packages[0].name, "curl");
    ASSERT_INT(cmd.packages[0].confidence, UPO_ROUTE_UNKNOWN);
}

TEST(second_slot_clean_after_failed_add)
{
    /*
     * After a failed add, packages[1] must remain zeroed.
     * Verifies failed validation does not partially write to the slot.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));
    ASSERT_FAIL(upo_command_add_package(&cmd, ";evil", NULL));

    ASSERT(cmd.packages[1].name[0] == '\0');
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §4 — upo_command_dedup
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(dedup_removes_exact_duplicate)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 1);
    ASSERT_STR(cmd.packages[0].name, "curl");
}

TEST(dedup_removes_triple_duplicate)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 1);
}

TEST(dedup_keeps_same_name_different_manager)
{
    /*
     * requests via pip and requests via npm are entirely different packages.
     * Dedup must treat them as distinct entries.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "requests", "pip"));
    ASSERT_OK(upo_command_add_package(&cmd, "requests", "npm"));

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 2);
    ASSERT_STR(cmd.packages[0].manager_id, "pip");
    ASSERT_STR(cmd.packages[1].manager_id, "npm");
}

TEST(dedup_keeps_different_names_same_manager)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", "apt"));
    ASSERT_OK(upo_command_add_package(&cmd, "wget", "apt"));

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 2);
}

TEST(dedup_preserves_insertion_order)
{
    /*
     * First occurrence of a duplicate is kept.
     * Order of all surviving entries must be preserved.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl",    NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "pandas",  NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "curl",    NULL)); /* dup */
    ASSERT_OK(upo_command_add_package(&cmd, "express", NULL));

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 3);
    ASSERT_STR(cmd.packages[0].name, "curl");
    ASSERT_STR(cmd.packages[1].name, "pandas");
    ASSERT_STR(cmd.packages[2].name, "express");
}

TEST(dedup_same_name_same_explicit_manager_is_duplicate)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "pandas", "pip"));
    ASSERT_OK(upo_command_add_package(&cmd, "pandas", "pip"));

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 1);
    ASSERT_STR(cmd.packages[0].manager_id, "pip");
}

TEST(dedup_auto_detect_and_explicit_are_not_duplicates)
{
    /*
     * "curl" with no manager and "curl" with explicit apt
     * are different routing intents — both must be kept.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "curl", "apt"));

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 2);
}

TEST(dedup_multiple_pairs_of_duplicates)
{
    /* Two separate duplicate pairs — both collapsed independently */
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl",   NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "pandas", NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "curl",   NULL)); /* dup */
    ASSERT_OK(upo_command_add_package(&cmd, "pandas", NULL)); /* dup */

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 2);
    ASSERT_STR(cmd.packages[0].name, "curl");
    ASSERT_STR(cmd.packages[1].name, "pandas");
}

TEST(dedup_empty_command_does_not_crash)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 0);
}

TEST(dedup_single_package_unchanged)
{
    UPO_Command cmd;
    upo_command_init(&cmd);

    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));

    upo_command_dedup(&cmd);

    ASSERT_INT(cmd.package_count, 1);
    ASSERT_STR(cmd.packages[0].name, "curl");
}

TEST(dedup_null_does_not_crash)
{
    upo_command_dedup(NULL);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §5 — upo_command_validate
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(validate_install_with_packages_passes)
{
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_INSTALL;
    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));

    ASSERT_OK(upo_command_validate(&cmd));
}

TEST(validate_remove_with_packages_passes)
{
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_REMOVE;
    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));

    ASSERT_OK(upo_command_validate(&cmd));
}

TEST(validate_update_with_packages_passes)
{
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_UPDATE;
    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));

    ASSERT_OK(upo_command_validate(&cmd));
}

TEST(validate_upgrade_all_no_packages_passes)
{
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_UPGRADE_ALL;

    ASSERT_OK(upo_command_validate(&cmd));
}

TEST(validate_install_no_packages_fails)
{
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_INSTALL;

    ASSERT_ERR(upo_command_validate(&cmd), UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_remove_no_packages_fails)
{
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_REMOVE;

    ASSERT_ERR(upo_command_validate(&cmd), UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_update_no_packages_fails)
{
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_UPDATE;

    ASSERT_ERR(upo_command_validate(&cmd), UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_upgrade_all_with_packages_fails)
{
    /*
     * upgrade_all means "upgrade everything installed".
     * Passing package names to it is a usage error — not a silent ignore.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_UPGRADE_ALL;
    ASSERT_OK(upo_command_add_package(&cmd, "curl", NULL));

    ASSERT_ERR(upo_command_validate(&cmd), UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_null_fails)
{
    ASSERT_ERR(upo_command_validate(NULL), UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_passes_after_full_lifecycle)
{
    /* init → add → dedup → validate must chain correctly */
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_INSTALL;

    ASSERT_OK(upo_command_add_package(&cmd, "curl",   NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "pandas", NULL));

    upo_command_dedup(&cmd);

    ASSERT_OK(upo_command_validate(&cmd));
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §6 — upo_operation_str
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(operation_str_install)
{
    ASSERT_STR(upo_operation_str(UPO_OP_INSTALL), "install");
}

TEST(operation_str_remove)
{
    ASSERT_STR(upo_operation_str(UPO_OP_REMOVE), "remove");
}

TEST(operation_str_update)
{
    ASSERT_STR(upo_operation_str(UPO_OP_UPDATE), "update");
}

TEST(operation_str_upgrade_all)
{
    ASSERT_STR(upo_operation_str(UPO_OP_UPGRADE_ALL), "upgrade");
}

TEST(operation_str_garbage_value)
{
    ASSERT_STR(upo_operation_str((UPO_Operation)999), "unknown");
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §7 — Lifecycle integration
 *
 * Full end-to-end scenarios that mirror real CLI usage.
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(lifecycle_mixed_ecosystem_install)
{
    /*
     * upo install curl pandas @nestjs/core curl
     *   - all packages added
     *   - duplicate curl removed by dedup
     *   - validate passes with 3 remaining
     */
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_INSTALL;

    ASSERT_OK(upo_command_add_package(&cmd, "curl",         NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "pandas",       NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "@nestjs/core", NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "curl",         NULL)); /* dup */

    ASSERT_INT(cmd.package_count, 4);

    upo_command_dedup(&cmd);
    ASSERT_INT(cmd.package_count, 3);

    ASSERT_OK(upo_command_validate(&cmd));
}

TEST(lifecycle_explicit_manager_routing)
{
    /*
     * upo install pandas --manager=pip express --manager=npm
     *   - different managers — both survive dedup
     *   - both have EXPLICIT confidence
     */
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_INSTALL;

    ASSERT_OK(upo_command_add_package(&cmd, "pandas",  "pip"));
    ASSERT_OK(upo_command_add_package(&cmd, "express", "npm"));

    upo_command_dedup(&cmd);
    ASSERT_INT(cmd.package_count, 2);

    ASSERT_OK(upo_command_validate(&cmd));

    ASSERT_INT(cmd.packages[0].confidence, UPO_ROUTE_EXPLICIT);
    ASSERT_INT(cmd.packages[1].confidence, UPO_ROUTE_EXPLICIT);
    ASSERT_STR(cmd.packages[0].manager_id, "pip");
    ASSERT_STR(cmd.packages[1].manager_id, "npm");
}

TEST(lifecycle_upgrade_all)
{
    /* upo upgrade — no packages, full lifecycle must pass cleanly */
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_UPGRADE_ALL;

    upo_command_dedup(&cmd);

    ASSERT_OK(upo_command_validate(&cmd));
    ASSERT_INT(cmd.package_count, 0);
}

TEST(lifecycle_remove_command)
{
    /* upo remove libssl-dev python3-pip */
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_REMOVE;

    ASSERT_OK(upo_command_add_package(&cmd, "libssl-dev",  NULL));
    ASSERT_OK(upo_command_add_package(&cmd, "python3-pip", NULL));

    upo_command_dedup(&cmd);
    ASSERT_OK(upo_command_validate(&cmd));
    ASSERT_INT(cmd.package_count, 2);
}

TEST(lifecycle_injection_blocked_end_to_end)
{
    /*
     * Malicious input must be stopped at add_package.
     * validate should also fail since nothing was added.
     */
    UPO_Command cmd;
    upo_command_init(&cmd);
    cmd.operation = UPO_OP_INSTALL;

    ASSERT_FAIL(upo_command_add_package(&cmd, "curl;rm -rf /", NULL));
    ASSERT_INT(cmd.package_count, 0);

    ASSERT_FAIL(upo_command_validate(&cmd));
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Runner
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void)
{
    printf("\n");
    printf("╔══════════════════════════════════════════════════════════════════╗\n");
    printf("║              upo — test_command — unit test suite               ║\n");
    printf("╚══════════════════════════════════════════════════════════════════╝\n\n");

    printf("§1  init\n");
    RUN(init_zeroes_all_fields);
    RUN(init_sets_default_operation_to_install);
    RUN(init_all_package_slots_are_empty);
    RUN(init_null_does_not_crash);

    printf("\n§2  add_package — valid inputs\n");
    RUN(add_simple_package);
    RUN(add_npm_scoped_package);
    RUN(add_npm_types_package);
    RUN(add_pip_dotted_namespace);
    RUN(add_pip_hyphenated);
    RUN(add_apt_dev_package);
    RUN(add_apt_digit_hyphen_package);
    RUN(add_package_with_underscore);
    RUN(add_normalizes_name_to_lowercase);
    RUN(add_normalizes_mixed_case_name);
    RUN(add_explicit_manager_sets_confidence);
    RUN(add_normalizes_manager_id_to_lowercase);
    RUN(add_manager_id_hyphen_is_valid);
    RUN(add_manager_id_with_digit_is_valid);
    RUN(add_null_manager_means_auto_detect);
    RUN(add_empty_string_manager_means_auto_detect);
    RUN(add_multiple_packages_increments_count);
    RUN(add_package_at_exact_max_length);
    RUN(add_fills_to_max_capacity);

    printf("\n§3  add_package — invalid inputs\n");
    RUN(reject_null_cmd);
    RUN(reject_null_name);
    RUN(reject_empty_name);
    RUN(reject_name_starting_with_dash);
    RUN(reject_name_with_semicolon);
    RUN(reject_name_with_pipe);
    RUN(reject_name_with_ampersand);
    RUN(reject_name_with_dollar);
    RUN(reject_name_with_backtick);
    RUN(reject_name_with_backslash);
    RUN(reject_name_with_single_quote);
    RUN(reject_name_with_double_quote);
    RUN(reject_name_with_newline);
    RUN(reject_name_with_carriage_return);
    RUN(reject_name_with_tab);
    RUN(reject_name_with_non_printable_byte);
    RUN(reject_name_with_del_byte);
    RUN(reject_name_one_over_max_length);
    RUN(reject_manager_id_with_semicolon);
    RUN(reject_manager_id_with_space);
    RUN(reject_manager_id_invalid_charset_after_normalize);
    RUN(reject_manager_id_over_max_length);
    RUN(reject_65th_package_when_list_full);
    RUN(command_state_unchanged_after_failed_add);
    RUN(second_slot_clean_after_failed_add);

    printf("\n§4  dedup\n");
    RUN(dedup_removes_exact_duplicate);
    RUN(dedup_removes_triple_duplicate);
    RUN(dedup_keeps_same_name_different_manager);
    RUN(dedup_keeps_different_names_same_manager);
    RUN(dedup_preserves_insertion_order);
    RUN(dedup_same_name_same_explicit_manager_is_duplicate);
    RUN(dedup_auto_detect_and_explicit_are_not_duplicates);
    RUN(dedup_multiple_pairs_of_duplicates);
    RUN(dedup_empty_command_does_not_crash);
    RUN(dedup_single_package_unchanged);
    RUN(dedup_null_does_not_crash);

    printf("\n§5  validate\n");
    RUN(validate_install_with_packages_passes);
    RUN(validate_remove_with_packages_passes);
    RUN(validate_update_with_packages_passes);
    RUN(validate_upgrade_all_no_packages_passes);
    RUN(validate_install_no_packages_fails);
    RUN(validate_remove_no_packages_fails);
    RUN(validate_update_no_packages_fails);
    RUN(validate_upgrade_all_with_packages_fails);
    RUN(validate_null_fails);
    RUN(validate_passes_after_full_lifecycle);

    printf("\n§6  operation_str\n");
    RUN(operation_str_install);
    RUN(operation_str_remove);
    RUN(operation_str_update);
    RUN(operation_str_upgrade_all);
    RUN(operation_str_garbage_value);

    printf("\n§7  lifecycle integration\n");
    RUN(lifecycle_mixed_ecosystem_install);
    RUN(lifecycle_explicit_manager_routing);
    RUN(lifecycle_upgrade_all);
    RUN(lifecycle_remove_command);
    RUN(lifecycle_injection_blocked_end_to_end);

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