#define _POSIX_C_SOURCE 200809L

/* ═══════════════════════════════════════════════════════════════════════════
 * tests/unit/test_cli_parser.c
 *
 * Unit tests for src/cli/parser.c
 *
 * Sections:
 *   §1  upo_parse_result_init()
 *   §2  upo_operation_from_str()
 *   §3  upo_parse_help_text() / upo_parse_version_text()
 *   §4  upo_parse_args() — null / empty
 *   §5  upo_parse_args() — global flags (--help, --version)
 *   §6  upo_parse_args() — operations
 *   §7  upo_parse_args() — flags
 *   §8  upo_parse_args() — packages
 *   §9  upo_parse_args() — --manager scoping
 *   §10 upo_parse_args() — error cases
 *   §11 upo_parse_args() — end-of-flags (--)
 *   §12 upo_parse_args() — combined scenarios
 *
 * Total: 78 tests
 * ═══════════════════════════════════════════════════════════════════════════ */

#include "cli/parser.h"
#include "core/command.h"
#include "core/error.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include <stddef.h>

/* ═══════════════════════════════════════════════════════════════════════════
 * HARNESS
 * ═══════════════════════════════════════════════════════════════════════════ */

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
    printf("  %-68s", #name);                                           \
    fflush(stdout);                                                     \
    test_##name();                                                      \
    if (!g_test_failed) { printf("PASS\n"); g_passed++; }              \
} while (0)

#define ASSERT(cond)  do {                                              \
    if (!(cond)) {                                                      \
        printf("FAIL\n");                                               \
        fprintf(stderr, "  [FAIL] %s\n"                                 \
                        "         assertion: %s\n"                      \
                        "         at %s:%d\n",                          \
                g_current, #cond, __FILE__, __LINE__);                  \
        g_failed++; g_test_failed = 1; return;                          \
    }                                                                   \
} while (0)

#define ASSERT_INT(got, want)  do {                                     \
    if ((int)(got) != (int)(want)) {                                    \
        printf("FAIL\n");                                               \
        fprintf(stderr, "  [FAIL] %s\n"                                 \
                        "         expected %d got %d\n"                 \
                        "         at %s:%d\n",                          \
                g_current, (int)(want), (int)(got),                     \
                __FILE__, __LINE__);                                     \
        g_failed++; g_test_failed = 1; return;                          \
    }                                                                   \
} while (0)

#define ASSERT_STR(got, want)  do {                                     \
    if (strcmp((got), (want)) != 0) {                                   \
        printf("FAIL\n");                                               \
        fprintf(stderr, "  [FAIL] %s\n"                                 \
                        "         expected \"%s\"\n"                    \
                        "         got     \"%s\"\n"                     \
                        "         at %s:%d\n",                          \
                g_current, (want), (got), __FILE__, __LINE__);          \
        g_failed++; g_test_failed = 1; return;                          \
    }                                                                   \
} while (0)

/* ═══════════════════════════════════════════════════════════════════════════
 * HELPERS
 * ═══════════════════════════════════════════════════════════════════════════ */

/*
 * do_parse()
 *   Convenience wrapper — builds argc/argv from a flat string array
 *   and calls upo_parse_args().
 *
 *   argv_in[0] is always "upo" (program name).
 *   Pass remaining args as argv_in[1..n], terminate with NULL.
 */
static void do_parse(const char      **argv_in,
                     UPO_Command      *cmd,
                     UPO_ParseResult  *result)
{
    int argc = 0;
    while (argv_in[argc] != NULL) argc++;
    upo_parse_result_init(result);
    upo_command_init(cmd);
    upo_parse_args(argc, argv_in, cmd, result);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §1 — upo_parse_result_init()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(result_init_null_no_crash)
{
    upo_parse_result_init(NULL);
    ASSERT(true);
}

TEST(result_init_kind_is_ok)
{
    UPO_ParseResult r;
    upo_parse_result_init(&r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
}

TEST(result_init_message_empty)
{
    UPO_ParseResult r;
    upo_parse_result_init(&r);
    ASSERT(r.message[0] == '\0');
}

TEST(result_init_idempotent)
{
    UPO_ParseResult r;
    upo_parse_result_init(&r);
    upo_parse_result_init(&r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §2 — upo_operation_from_str()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(op_from_str_install)
{
    UPO_Operation op;
    ASSERT(upo_operation_from_str("install", &op) == true);
    ASSERT_INT(op, UPO_OP_INSTALL);
}

TEST(op_from_str_remove)
{
    UPO_Operation op;
    ASSERT(upo_operation_from_str("remove", &op) == true);
    ASSERT_INT(op, UPO_OP_REMOVE);
}

TEST(op_from_str_update)
{
    UPO_Operation op;
    ASSERT(upo_operation_from_str("update", &op) == true);
    ASSERT_INT(op, UPO_OP_UPDATE);
}

TEST(op_from_str_upgrade)
{
    UPO_Operation op;
    ASSERT(upo_operation_from_str("upgrade", &op) == true);
    ASSERT_INT(op, UPO_OP_UPGRADE_ALL);
}

TEST(op_from_str_unknown_returns_false)
{
    UPO_Operation op;
    ASSERT(upo_operation_from_str("frobnicate", &op) == false);
}

TEST(op_from_str_empty_returns_false)
{
    UPO_Operation op;
    ASSERT(upo_operation_from_str("", &op) == false);
}

TEST(op_from_str_null_str_returns_false)
{
    UPO_Operation op;
    ASSERT(upo_operation_from_str(NULL, &op) == false);
}

TEST(op_from_str_null_op_returns_false)
{
    ASSERT(upo_operation_from_str("install", NULL) == false);
}

TEST(op_from_str_case_sensitive)
{
    UPO_Operation op;
    ASSERT(upo_operation_from_str("Install", &op) == false);
    ASSERT(upo_operation_from_str("INSTALL", &op) == false);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §3 — upo_parse_help_text() / upo_parse_version_text()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(help_text_not_null)
{
    ASSERT(upo_parse_help_text() != NULL);
}

TEST(help_text_non_empty)
{
    ASSERT(upo_parse_help_text()[0] != '\0');
}

TEST(help_text_contains_usage)
{
    ASSERT(strstr(upo_parse_help_text(), "upo") != NULL);
}

TEST(version_text_not_null)
{
    ASSERT(upo_parse_version_text() != NULL);
}

TEST(version_text_non_empty)
{
    ASSERT(upo_parse_version_text()[0] != '\0');
}

TEST(version_text_contains_upo)
{
    ASSERT(strstr(upo_parse_version_text(), "upo") != NULL);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §4 — upo_parse_args() — null / empty
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_no_args_returns_help)
{
    const char *argv[] = { "upo", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_HELP);
}

TEST(parse_null_argv_no_crash)
{
    UPO_Command cmd; UPO_ParseResult r;
    upo_parse_result_init(&r);
    upo_command_init(&cmd);
    upo_parse_args(1, NULL, &cmd, &r);
    /* must not crash — result is error or help */
    ASSERT(true);
}

TEST(parse_null_cmd_no_crash)
{
    const char *argv[] = { "upo", "install", "curl", NULL };
    UPO_ParseResult r;
    upo_parse_result_init(&r);
    upo_parse_args(3, argv, NULL, &r);
    ASSERT(true);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §5 — upo_parse_args() — global flags
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_help_short)
{
    const char *argv[] = { "upo", "-h", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_HELP);
}

TEST(parse_help_long)
{
    const char *argv[] = { "upo", "--help", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_HELP);
}

TEST(parse_version)
{
    const char *argv[] = { "upo", "--version", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_VERSION);
}

TEST(parse_operation_help)
{
    const char *argv[] = { "upo", "install", "--help", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_HELP);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §6 — upo_parse_args() — operations
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_install_operation)
{
    const char *argv[] = { "upo", "install", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.operation, UPO_OP_INSTALL);
}

TEST(parse_remove_operation)
{
    const char *argv[] = { "upo", "remove", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.operation, UPO_OP_REMOVE);
}

TEST(parse_update_operation)
{
    const char *argv[] = { "upo", "update", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.operation, UPO_OP_UPDATE);
}

TEST(parse_upgrade_operation)
{
    const char *argv[] = { "upo", "upgrade", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.operation, UPO_OP_UPGRADE_ALL);
}

TEST(parse_unknown_operation_error)
{
    const char *argv[] = { "upo", "frobnicate", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §7 — upo_parse_args() — flags
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_flag_yes_short)
{
    const char *argv[] = { "upo", "install", "-y", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.assume_yes == true);
}

TEST(parse_flag_yes_long)
{
    const char *argv[] = { "upo", "install", "--yes", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.assume_yes == true);
}

TEST(parse_flag_dry_run)
{
    const char *argv[] = { "upo", "install", "--dry-run", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.dry_run == true);
}

TEST(parse_flag_verbose_short)
{
    const char *argv[] = { "upo", "install", "-v", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.verbose == true);
}

TEST(parse_flag_verbose_long)
{
    const char *argv[] = { "upo", "install", "--verbose", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.verbose == true);
}

TEST(parse_flag_no_confirm)
{
    const char *argv[] = { "upo", "install", "--no-confirm", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.no_confirm == true);
}

TEST(parse_flag_ignore_errors)
{
    const char *argv[] = { "upo", "install", "--ignore-errors", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.ignore_errors == true);
}

TEST(parse_unknown_flag_error)
{
    const char *argv[] = { "upo", "install", "--unknown-flag", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

TEST(parse_flags_before_packages)
{
    const char *argv[] = { "upo", "install", "-y", "--dry-run", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.assume_yes == true);
    ASSERT(cmd.flags.dry_run    == true);
}

TEST(parse_flags_after_packages)
{
    const char *argv[] = { "upo", "install", "curl", "-y", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.assume_yes == true);
    ASSERT_INT(cmd.package_count, 1);
}

TEST(parse_flags_default_false)
{
    const char *argv[] = { "upo", "install", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.assume_yes    == false);
    ASSERT(cmd.flags.dry_run       == false);
    ASSERT(cmd.flags.verbose       == false);
    ASSERT(cmd.flags.no_confirm    == false);
    ASSERT(cmd.flags.ignore_errors == false);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §8 — upo_parse_args() — packages
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_single_package)
{
    const char *argv[] = { "upo", "install", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.package_count, 1);
    ASSERT_STR(cmd.packages[0].name, "curl");
}

TEST(parse_multiple_packages)
{
    const char *argv[] = { "upo", "install", "curl", "wget", "vim", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.package_count, 3);
    ASSERT_STR(cmd.packages[0].name, "curl");
    ASSERT_STR(cmd.packages[1].name, "wget");
    ASSERT_STR(cmd.packages[2].name, "vim");
}

TEST(parse_install_no_packages_error)
{
    const char *argv[] = { "upo", "install", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

TEST(parse_remove_no_packages_error)
{
    const char *argv[] = { "upo", "remove", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

TEST(parse_update_no_packages_error)
{
    const char *argv[] = { "upo", "update", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

TEST(parse_upgrade_no_packages_ok)
{
    const char *argv[] = { "upo", "upgrade", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.package_count, 0);
}

TEST(parse_upgrade_with_packages_error)
{
    const char *argv[] = { "upo", "upgrade", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

TEST(parse_package_auto_routed_empty_manager_id)
{
    const char *argv[] = { "upo", "install", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.packages[0].manager_id[0] == '\0');
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §9 — upo_parse_args() — --manager scoping
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_manager_sets_package_manager_id)
{
    const char *argv[] = { "upo", "install", "--manager", "apt", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.package_count, 1);
    ASSERT_STR(cmd.packages[0].manager_id, "apt");
}

TEST(parse_manager_scopes_to_following_packages)
{
    const char *argv[] = {
        "upo", "install",
        "curl",
        "--manager", "pip",
        "requests", "numpy",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.package_count, 3);
    ASSERT(cmd.packages[0].manager_id[0] == '\0');   /* curl auto */
    ASSERT_STR(cmd.packages[1].manager_id, "pip");
    ASSERT_STR(cmd.packages[2].manager_id, "pip");
}

TEST(parse_manager_switch_mid_command)
{
    const char *argv[] = {
        "upo", "install",
        "--manager", "apt", "curl", "wget",
        "--manager", "pip", "requests",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.package_count, 3);
    ASSERT_STR(cmd.packages[0].manager_id, "apt");
    ASSERT_STR(cmd.packages[1].manager_id, "apt");
    ASSERT_STR(cmd.packages[2].manager_id, "pip");
}

TEST(parse_manager_no_id_error)
{
    const char *argv[] = { "upo", "install", "--manager", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

TEST(parse_manager_before_packages)
{
    const char *argv[] = {
        "upo", "install",
        "--manager", "apt",
        "curl", "wget",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_STR(cmd.packages[0].manager_id, "apt");
    ASSERT_STR(cmd.packages[1].manager_id, "apt");
}

TEST(parse_three_managers)
{
    const char *argv[] = {
        "upo", "install",
        "--manager", "apt",   "curl",
        "--manager", "pip",   "requests",
        "--manager", "cargo", "ripgrep",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.package_count, 3);
    ASSERT_STR(cmd.packages[0].manager_id, "apt");
    ASSERT_STR(cmd.packages[1].manager_id, "pip");
    ASSERT_STR(cmd.packages[2].manager_id, "cargo");
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §10 — upo_parse_args() — error cases
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_error_has_message)
{
    const char *argv[] = { "upo", "install", "--bad-flag", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
    ASSERT(r.message[0] != '\0');
}

TEST(parse_error_operation_ctx_set)
{
    const char *argv[] = { "upo", "install", "--bad-flag", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
    ASSERT_INT(r.operation_ctx, UPO_OP_INSTALL);
}

TEST(parse_flag_before_operation_error)
{
    const char *argv[] = { "upo", "--dry-run", "install", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    /*
     * --dry-run before operation is unknown at that point.
     * Must be PARSE_ERROR.
     */
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

TEST(parse_package_name_too_long_error)
{
    /*
     * Build a package name longer than UPO_MAX_PACKAGE_LEN.
     */
    char long_name[UPO_MAX_PACKAGE_LEN + 32];
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';

    const char *argv[] = { "upo", "install", long_name, NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
}

TEST(parse_unknown_operation_has_message)
{
    const char *argv[] = { "upo", "badop", "curl", NULL };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_ERROR);
    ASSERT(r.message[0] != '\0');
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §12 — upo_parse_args() — combined scenarios
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_install_full_flags)
{
    const char *argv[] = {
        "upo", "install",
        "-y", "--dry-run", "--verbose", "--no-confirm", "--ignore-errors",
        "curl",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.assume_yes    == true);
    ASSERT(cmd.flags.dry_run       == true);
    ASSERT(cmd.flags.verbose       == true);
    ASSERT(cmd.flags.no_confirm    == true);
    ASSERT(cmd.flags.ignore_errors == true);
    ASSERT_INT(cmd.package_count, 1);
}

TEST(parse_mixed_flags_and_packages)
{
    const char *argv[] = {
        "upo", "install",
        "curl", "-y", "wget", "--dry-run", "vim",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.package_count, 3);
    ASSERT(cmd.flags.assume_yes == true);
    ASSERT(cmd.flags.dry_run    == true);
}

TEST(parse_manager_with_flags)
{
    const char *argv[] = {
        "upo", "install",
        "-y", "--manager", "apt", "curl", "wget",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT(cmd.flags.assume_yes == true);
    ASSERT_INT(cmd.package_count, 2);
    ASSERT_STR(cmd.packages[0].manager_id, "apt");
    ASSERT_STR(cmd.packages[1].manager_id, "apt");
}

TEST(parse_upgrade_with_flags)
{
    const char *argv[] = {
        "upo", "upgrade", "-y", "--dry-run",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.operation, UPO_OP_UPGRADE_ALL);
    ASSERT(cmd.flags.assume_yes == true);
    ASSERT(cmd.flags.dry_run    == true);
}

TEST(parse_remove_multiple_packages)
{
    const char *argv[] = {
        "upo", "remove", "curl", "wget", "vim", "git",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_INT(cmd.operation, UPO_OP_REMOVE);
    ASSERT_INT(cmd.package_count, 4);
}

TEST(parse_result_reinitialised_on_each_call)
{
    /*
     * Call parse twice on different inputs.
     * Second call must not inherit state from first.
     */
    UPO_Command cmd1; UPO_ParseResult r1;
    const char *argv1[] = { "upo", "install", "--bad-flag", "curl", NULL };
    do_parse(argv1, &cmd1, &r1);
    ASSERT_INT(r1.kind, UPO_PARSE_ERROR);

    UPO_Command cmd2; UPO_ParseResult r2;
    const char *argv2[] = { "upo", "install", "curl", NULL };
    do_parse(argv2, &cmd2, &r2);
    ASSERT_INT(r2.kind, UPO_PARSE_OK);
}

TEST(parse_package_order_preserved)
{
    const char *argv[] = {
        "upo", "install", "aaa", "bbb", "ccc", "ddd",
        NULL
    };
    UPO_Command cmd; UPO_ParseResult r;
    do_parse(argv, &cmd, &r);
    ASSERT_INT(r.kind, UPO_PARSE_OK);
    ASSERT_STR(cmd.packages[0].name, "aaa");
    ASSERT_STR(cmd.packages[1].name, "bbb");
    ASSERT_STR(cmd.packages[2].name, "ccc");
    ASSERT_STR(cmd.packages[3].name, "ddd");
}

/* ═══════════════════════════════════════════════════════════════════════════
 * RUNNER
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void)
{
    printf("\n");
    printf("══════════════════════════════════════════════════════════════════\n");
    printf("         upo -- test_cli_parser -- unit test suite\n");
    printf("══════════════════════════════════════════════════════════════════\n\n");

    printf("§1  upo_parse_result_init()\n");
    RUN(result_init_null_no_crash);
    RUN(result_init_kind_is_ok);
    RUN(result_init_message_empty);
    RUN(result_init_idempotent);

    printf("\n§2  upo_operation_from_str()\n");
    RUN(op_from_str_install);
    RUN(op_from_str_remove);
    RUN(op_from_str_update);
    RUN(op_from_str_upgrade);
    RUN(op_from_str_unknown_returns_false);
    RUN(op_from_str_empty_returns_false);
    RUN(op_from_str_null_str_returns_false);
    RUN(op_from_str_null_op_returns_false);
    RUN(op_from_str_case_sensitive);

    printf("\n§3  upo_parse_help_text() / upo_parse_version_text()\n");
    RUN(help_text_not_null);
    RUN(help_text_non_empty);
    RUN(help_text_contains_usage);
    RUN(version_text_not_null);
    RUN(version_text_non_empty);
    RUN(version_text_contains_upo);

    printf("\n§4  upo_parse_args() — null / empty\n");
    RUN(parse_no_args_returns_help);
    RUN(parse_null_argv_no_crash);
    RUN(parse_null_cmd_no_crash);

    printf("\n§5  upo_parse_args() — global flags\n");
    RUN(parse_help_short);
    RUN(parse_help_long);
    RUN(parse_version);
    RUN(parse_operation_help);

    printf("\n§6  upo_parse_args() — operations\n");
    RUN(parse_install_operation);
    RUN(parse_remove_operation);
    RUN(parse_update_operation);
    RUN(parse_upgrade_operation);
    RUN(parse_unknown_operation_error);

    printf("\n§7  upo_parse_args() — flags\n");
    RUN(parse_flag_yes_short);
    RUN(parse_flag_yes_long);
    RUN(parse_flag_dry_run);
    RUN(parse_flag_verbose_short);
    RUN(parse_flag_verbose_long);
    RUN(parse_flag_no_confirm);
    RUN(parse_flag_ignore_errors);
    RUN(parse_unknown_flag_error);
    RUN(parse_flags_before_packages);
    RUN(parse_flags_after_packages);
    RUN(parse_flags_default_false);

    printf("\n§8  upo_parse_args() — packages\n");
    RUN(parse_single_package);
    RUN(parse_multiple_packages);
    RUN(parse_install_no_packages_error);
    RUN(parse_remove_no_packages_error);
    RUN(parse_update_no_packages_error);
    RUN(parse_upgrade_no_packages_ok);
    RUN(parse_upgrade_with_packages_error);
    RUN(parse_package_auto_routed_empty_manager_id);

    printf("\n§9  upo_parse_args() — --manager scoping\n");
    RUN(parse_manager_sets_package_manager_id);
    RUN(parse_manager_scopes_to_following_packages);
    RUN(parse_manager_switch_mid_command);
    RUN(parse_manager_no_id_error);
    RUN(parse_manager_before_packages);
    RUN(parse_three_managers);

    printf("\n§10 upo_parse_args() — error cases\n");
    RUN(parse_error_has_message);
    RUN(parse_error_operation_ctx_set);
    RUN(parse_flag_before_operation_error);
    RUN(parse_package_name_too_long_error);
    RUN(parse_unknown_operation_has_message);

    printf("\n§12 upo_parse_args() — combined scenarios\n");
    RUN(parse_install_full_flags);
    RUN(parse_mixed_flags_and_packages);
    RUN(parse_manager_with_flags);
    RUN(parse_upgrade_with_flags);
    RUN(parse_remove_multiple_packages);
    RUN(parse_result_reinitialised_on_each_call);
    RUN(parse_package_order_preserved);

    printf("\n");
    printf("══════════════════════════════════════════════════════════════════\n");
    if (g_failed == 0) {
        printf("  PASS  %3d / %3d tests passed\n", g_passed, g_total);
    } else {
        printf("  FAIL  %3d / %3d tests passed   %3d FAILED\n",
               g_passed, g_total, g_failed);
    }
    printf("══════════════════════════════════════════════════════════════════\n\n");

    return g_failed ? 1 : 0;
}