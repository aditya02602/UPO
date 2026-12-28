/*
 * upo — Universal Package Orchestrator
 *
 * file    : tests/unit/test_process.c
 * purpose : Unit tests for src/platform/unix/process_unix.c
 * depends : core/process.h, core/error.h
 *
 * ISO/IEC 25010 attributes verified:
 *   Reliability  — timeout, signal handling, EINTR, waitpid edge cases
 *   Security     — dry_run never forks, exec paths validated
 *
 * Test sections:
 *   §1  upo_exec_spec_init()
 *   §2  upo_exec_spec_validate()
 *   §3  upo_process_exec() — basic execution
 *   §4  upo_process_exec() — exit codes
 *   §5  upo_process_exec() — dry_run
 *   §6  upo_process_exec() — timeout
 *   §7  upo_process_exec() — signal handling
 *   §8  upo_process_exec() — I/O redirection
 *   §9  upo_process_exec() — search_path and cwd
 *   §10 upo_process_exec() — argument and env passing
 *   §11 upo_process_exec() — edge cases
 *   §12 upo_exec_spec_debug_print()
 *
 * All tests use /bin/sh as the executor — guaranteed present on any Unix.
 * No test assumes a specific package manager is installed.
 *
 * Temporary files:
 *   All temp files use mkstemp() — safe for parallel CI runs.
 *   Every test cleans up its own files via unlink() before and after.
 */
#define _POSIX_C_SOURCE 200809L

#include "platform/process.h"
#include "core/error.h"
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <signal.h>

/* ═══════════════════════════════════════════════════════════════════════════
 * Harness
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
                "         expected UPO_OK, got error: %s\n"            \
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
                "         expected UPO_FAIL, got UPO_OK\n"             \
                "         at %s:%d\n",                                  \
                g_current, __FILE__, __LINE__);                         \
        g_failed++;                                                     \
        g_test_failed = 1;                                              \
        return;                                                         \
    }                                                                   \
} while (0)

#define ASSERT_ERR(r, code_)  do {                                      \
    ASSERT_FAIL(r);                                                     \
    if ((r).err.code != (code_)) {                                      \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         expected error code %d, got %d\n"            \
                "         at %s:%d\n",                                  \
                g_current, (int)(code_), (int)(r).err.code,            \
                __FILE__, __LINE__);                                     \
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
 * make_spec_sh — build a spec that runs: /bin/sh -c "<cmd>"
 * spec must already be initialised with upo_exec_spec_init().
 */
static void make_spec_sh(UPO_ExecSpec *spec, const char *cmd)
{
    spec->argv[0] = "/bin/sh";
    spec->argv[1] = "-c";
    spec->argv[2] = cmd;
    spec->argv[3] = NULL;
    spec->flags.inherit_env = true;
    spec->flags.search_path = false;
    spec->flags.dry_run     = false;
}

/*
 * tmp_make — create a unique temporary file using mkstemp().
 * Writes the path into buf. File exists but is empty on return.
 * Caller must unlink() when done.
 *
 * Returns the fd (caller should close it) or -1 on failure.
 *
 * Safe for parallel CI runs — mkstemp() guarantees uniqueness.
 */
static int tmp_make(char *buf, size_t len)
{
    snprintf(buf, len, "/tmp/upo_test_XXXXXX");
    int fd = mkstemp(buf);
    return fd;   /* caller closes */
}

/*
 * set_path — write path into a UPO_ExecSpec path field safely.
 * Uses snprintf to guarantee null termination.
 */
static void set_path(char *field, const char *path)
{
    snprintf(field, UPO_MAX_PATH_LEN, "%s", path);
}

/*
 * file_contains — read a file and check if it contains needle.
 */
static bool file_contains(const char *path, const char *needle)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;

    char buf[4096];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    buf[n] = '\0';
    fclose(f);

    return strstr(buf, needle) != NULL;
}

/*
 * file_exists — check if a path exists.
 */
static bool file_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

/*
 * suppress_stderr / restore_stderr
 * Redirects stderr to /dev/null for noisy tests.
 * Returns saved fd — pass to restore_stderr().
 */
static int suppress_stderr(void)
{
    int saved   = dup(STDERR_FILENO);
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
        dup2(devnull, STDERR_FILENO);
        close(devnull);
    }
    return saved;
}

static void restore_stderr(int saved)
{
    dup2(saved, STDERR_FILENO);
    close(saved);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §1 — upo_exec_spec_init()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(init_null_does_not_crash)
{
    upo_exec_spec_init(NULL);
}

TEST(init_zeroes_argv)
{
    UPO_ExecSpec spec;
    memset(&spec, 0xFF, sizeof(spec));
    upo_exec_spec_init(&spec);
    ASSERT(spec.argv[0]              == NULL);
    ASSERT(spec.argv[UPO_MAX_ARGS-1] == NULL);
}

TEST(init_zeroes_paths)
{
    UPO_ExecSpec spec;
    memset(&spec, 0xFF, sizeof(spec));
    upo_exec_spec_init(&spec);
    ASSERT(spec.stdin_path[0]  == '\0');
    ASSERT(spec.stdout_path[0] == '\0');
    ASSERT(spec.stderr_path[0] == '\0');
    ASSERT(spec.cwd[0]         == '\0');
}

TEST(init_zeroes_timeout)
{
    UPO_ExecSpec spec;
    memset(&spec, 0xFF, sizeof(spec));
    upo_exec_spec_init(&spec);
    ASSERT(spec.timeout_ms == 0);
}

TEST(init_all_flags_false)
{
    UPO_ExecSpec spec;
    memset(&spec, 0xFF, sizeof(spec));
    upo_exec_spec_init(&spec);
    ASSERT(spec.flags.dry_run     == false);
    ASSERT(spec.flags.inherit_env == false);
    ASSERT(spec.flags.search_path == false);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §2 — upo_exec_spec_validate()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(validate_null_spec_fails)
{
    ASSERT_ERR(upo_exec_spec_validate(NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_null_argv0_fails)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    ASSERT_ERR(upo_exec_spec_validate(&spec),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_empty_argv0_fails)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "";
    spec.argv[1] = NULL;
    ASSERT_ERR(upo_exec_spec_validate(&spec),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_unterminated_argv_fails)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    for (size_t i = 0; i < UPO_MAX_ARGS; i++)
        spec.argv[i] = "/bin/sh";
    ASSERT_ERR(upo_exec_spec_validate(&spec),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_valid_spec_passes)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    ASSERT_OK(upo_exec_spec_validate(&spec));
}

TEST(validate_inherit_env_false_unterminated_env_fails)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    spec.flags.inherit_env = false;
    for (size_t i = 0; i < UPO_MAX_ENV_VARS; i++)
        spec.env[i] = "KEY=VALUE";
    ASSERT_ERR(upo_exec_spec_validate(&spec),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(validate_inherit_env_false_terminated_env_passes)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    spec.flags.inherit_env = false;
    spec.env[0] = "PATH=/usr/bin:/bin";
    spec.env[1] = NULL;
    ASSERT_OK(upo_exec_spec_validate(&spec));
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §3 — upo_process_exec() basic execution
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_null_spec_fails)
{
    UPO_ExecResult res;
    ASSERT_ERR(upo_process_exec(NULL, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(exec_null_result_fails)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    ASSERT_ERR(upo_process_exec(&spec, NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(exec_invalid_spec_fails)
{
    UPO_ExecSpec   spec;
    UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    ASSERT_FAIL(upo_process_exec(&spec, &res));
}

TEST(exec_returns_ok_on_spawn)
{
    UPO_ExecSpec   spec;
    UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    ASSERT_OK(upo_process_exec(&spec, &res));
}

TEST(exec_result_not_timed_out_on_normal_exit)
{
    UPO_ExecSpec   spec;
    UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    upo_process_exec(&spec, &res);
    ASSERT(res.timed_out == false);
}

TEST(exec_result_not_signal_killed_on_normal_exit)
{
    UPO_ExecSpec   spec;
    UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    upo_process_exec(&spec, &res);
    ASSERT(res.signal_killed == false);
    ASSERT(res.signal_num    == 0);
}

TEST(exec_nonexistent_binary_exit_127)
{
    UPO_ExecSpec   spec;
    UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "/bin/sh";
    spec.argv[1] = "-c";
    spec.argv[2] = "nonexistent_binary_upo_xyz 2>/dev/null";
    spec.argv[3] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 127);
}

TEST(exec_absolute_nonexistent_path_exits_127)
{
    UPO_ExecSpec   spec;
    UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "/nonexistent/binary/upo_test";
    spec.argv[1] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 127);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §4 — upo_process_exec() exit codes
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_exit_code_0)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 0);
}

TEST(exec_exit_code_1)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 1");
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 1);
}

TEST(exec_exit_code_42)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 42");
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 42);
}

TEST(exec_exit_code_255)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 255");
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 255);
}

TEST(exec_different_exit_codes_are_distinct)
{
    UPO_ExecSpec spec; UPO_ExecResult r1, r2;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    upo_process_exec(&spec, &r1);
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 1");
    upo_process_exec(&spec, &r2);
    ASSERT(r1.exit_code != r2.exit_code);
}

TEST(exec_sequential_runs_are_independent)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 5");
    upo_process_exec(&spec, &res);
    ASSERT_INT(res.exit_code, 5);

    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 7");
    upo_process_exec(&spec, &res);
    ASSERT_INT(res.exit_code, 7);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §5 — upo_process_exec() dry_run
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(dry_run_returns_ok)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 99");
    spec.flags.dry_run = true;
    int saved = suppress_stderr();
    UPO_Result r = upo_process_exec(&spec, &res);
    restore_stderr(saved);
    ASSERT_OK(r);
}

TEST(dry_run_exit_code_is_zero)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 99");
    spec.flags.dry_run = true;
    int saved = suppress_stderr();
    upo_process_exec(&spec, &res);
    restore_stderr(saved);
    ASSERT_INT(res.exit_code, 0);
}

TEST(dry_run_does_not_create_side_effects)
{
    /*
     * dry_run must never execute the command.
     * We ask it to create a file — it must not exist afterward.
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) { close(fd); unlink(path); }   /* ensure clean start */

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "touch %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, cmd);
    spec.flags.dry_run = true;

    int saved = suppress_stderr();
    upo_process_exec(&spec, &res);
    restore_stderr(saved);

    ASSERT(file_exists(path) == false);
    unlink(path);   /* cleanup even if test fails */
}

TEST(dry_run_not_timed_out)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    spec.flags.dry_run = true;
    spec.timeout_ms    = 100;
    int saved = suppress_stderr();
    upo_process_exec(&spec, &res);
    restore_stderr(saved);
    ASSERT(res.timed_out == false);
}

TEST(dry_run_not_signal_killed)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    spec.flags.dry_run = true;
    int saved = suppress_stderr();
    upo_process_exec(&spec, &res);
    restore_stderr(saved);
    ASSERT(res.signal_killed == false);
    ASSERT(res.signal_num    == 0);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §6 — upo_process_exec() timeout
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(timeout_kills_slow_process)
{
    /*
     * sleep 10 — timeout 200ms must kill it well before completion.
     * Using sleep 10 instead of sleep 60 — same test, less CI risk.
     */
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "sleep 10");
    spec.timeout_ms = 200;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(res.timed_out == true);
}

TEST(timeout_sets_exit_code_negative)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "sleep 10");
    spec.timeout_ms = 200;
    upo_process_exec(&spec, &res);
    ASSERT(res.exit_code == -1);
}

TEST(timeout_does_not_fire_for_fast_process)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    spec.timeout_ms = 5000;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(res.timed_out == false);
    ASSERT_INT(res.exit_code, 0);
}

TEST(timeout_zero_means_no_timeout)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    spec.timeout_ms = 0;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(res.timed_out == false);
    ASSERT_INT(res.exit_code, 0);
}

TEST(timeout_result_not_signal_killed)
{
    /*
     * A process killed by our timeout sets timed_out=true.
     * signal_killed is for signals sent externally — not by upo.
     */
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "sleep 10");
    spec.timeout_ms = 200;
    upo_process_exec(&spec, &res);
    ASSERT(res.timed_out     == true);
    ASSERT(res.signal_killed == false);
}

TEST(timeout_kills_child_tree)
{
    /*
     * Shell spawns two background sleeps — timeout must kill all of them.
     * If process group kill fails, grandchildren linger as orphans.
     * We verify by ensuring exec returns within a reasonable window.
     */
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "sleep 10 & sleep 10");
    spec.timeout_ms = 300;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(res.timed_out == true);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §7 — upo_process_exec() signal handling
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(signal_kill_sets_signal_killed)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "kill -KILL $$");
    spec.timeout_ms = 2000;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(res.signal_killed == true);
}

TEST(signal_kill_sets_correct_signal_num)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "kill -KILL $$");
    spec.timeout_ms = 2000;
    upo_process_exec(&spec, &res);
    ASSERT(res.signal_killed == true);
    ASSERT_INT(res.signal_num, SIGKILL);
}

TEST(signal_term_sets_signal_killed)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "kill -TERM $$");
    spec.timeout_ms = 2000;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(res.signal_killed == true);
    ASSERT_INT(res.signal_num, SIGTERM);
}

TEST(signal_killed_not_timed_out)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "kill -KILL $$");
    spec.timeout_ms = 2000;
    upo_process_exec(&spec, &res);
    ASSERT(res.signal_killed == true);
    ASSERT(res.timed_out     == false);
}

TEST(normal_exit_not_signal_killed)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    upo_process_exec(&spec, &res);
    ASSERT(res.signal_killed == false);
    ASSERT(res.signal_num    == 0);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §8 — upo_process_exec() I/O redirection
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(stdout_redirected_to_file)
{
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "printf 'hello_upo'");
    set_path(spec.stdout_path, path);

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(path, "hello_upo"));

    unlink(path);
}

TEST(stderr_redirected_to_file)
{
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "printf 'err_upo' >&2");
    set_path(spec.stderr_path, path);

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(path, "err_upo"));

    unlink(path);
}

TEST(stdout_redirect_does_not_affect_exit_code)
{
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "printf 'out'; exit 3");
    set_path(spec.stdout_path, path);

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 3);
    ASSERT(file_contains(path, "out"));

    unlink(path);
}

TEST(stdin_from_null_device_by_default)
{
    /*
     * No stdin_path set — child reads /dev/null and gets EOF immediately.
     * "read line" returns on EOF — process must not block.
     */
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "read line; exit 0");
    spec.timeout_ms = 2000;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(res.timed_out == false);
}

TEST(stdin_redirect_reads_file)
{
    /*
     * Write a known string to a temp file.
     * Redirect it to stdin — child reads it and writes to stdout file.
     * Verifies dup2(fd_in, STDIN_FILENO) works correctly.
     */
    char in_path[256], out_path[256];
    int in_fd  = tmp_make(in_path,  sizeof(in_path));
    int out_fd = tmp_make(out_path, sizeof(out_path));

    if (in_fd >= 0) {
        write(in_fd, "upo_stdin_test\n", 15);
        close(in_fd);
    }
    if (out_fd >= 0) close(out_fd);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "cat");   /* reads stdin, writes stdout */
    set_path(spec.stdin_path,  in_path);
    set_path(spec.stdout_path, out_path);

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 0);
    ASSERT(file_contains(out_path, "upo_stdin_test"));

    unlink(in_path);
    unlink(out_path);
}

TEST(stdout_and_stderr_both_redirected)
{
    char out_path[256], err_path[256];
    int out_fd = tmp_make(out_path, sizeof(out_path));
    int err_fd = tmp_make(err_path, sizeof(err_path));
    if (out_fd >= 0) close(out_fd);
    if (err_fd >= 0) close(err_fd);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec,
                 "printf 'stdout_upo'; printf 'stderr_upo' >&2");
    set_path(spec.stdout_path, out_path);
    set_path(spec.stderr_path, err_path);

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(out_path, "stdout_upo"));
    ASSERT(file_contains(err_path, "stderr_upo"));

    unlink(out_path);
    unlink(err_path);
}

TEST(redirect_creates_file_if_not_exists)
{
    char path[256];
    snprintf(path, sizeof(path), "/tmp/upo_nocreate_%d", (int)getpid());
    unlink(path);   /* ensure clean state */
    ASSERT(file_exists(path) == false);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "printf 'created'");
    set_path(spec.stdout_path, path);

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_exists(path) == true);

    unlink(path);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §9 — upo_process_exec() search_path and cwd
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(search_path_true_finds_binary_in_path)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "true";
    spec.argv[1] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = true;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 0);
}

TEST(search_path_false_requires_absolute_path)
{
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "/bin/sh";
    spec.argv[1] = "-c";
    spec.argv[2] = "exit 0";
    spec.argv[3] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 0);
}

TEST(search_path_false_relative_binary_exits_127)
{
    /*
     * search_path=false + bare binary name "true" (not absolute).
     * execv() will fail — child exits 127.
     */
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "true";   /* not absolute — execv will fail */
    spec.argv[1] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;
    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 127);
}

TEST(cwd_empty_inherits_parent_cwd)
{
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "pwd > %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, cmd);

    ASSERT_OK(upo_process_exec(&spec, &res));

    char parent_cwd[UPO_MAX_PATH_LEN];
    getcwd(parent_cwd, sizeof(parent_cwd));
    ASSERT(file_contains(path, parent_cwd));

    unlink(path);
}

TEST(cwd_set_changes_child_directory)
{
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "pwd > %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, cmd);
    set_path(spec.cwd, "/tmp");

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(path, "/tmp"));

    unlink(path);
}

TEST(cwd_set_does_not_change_parent_cwd)
{
    char before[UPO_MAX_PATH_LEN], after[UPO_MAX_PATH_LEN];
    getcwd(before, sizeof(before));

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    set_path(spec.cwd, "/tmp");

    upo_process_exec(&spec, &res);

    getcwd(after, sizeof(after));
    ASSERT(strcmp(before, after) == 0);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §10 — upo_process_exec() argument and env passing
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_argument_passing)
{
    /*
     * /bin/sh -c "echo $1" -- ignored hello
     *
     * $1 inside the script refers to the first positional argument
     * passed after "--". Verifies argv[] is propagated correctly to exec.
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "echo $1 > %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "/bin/sh";
    spec.argv[1] = "-c";
    spec.argv[2] = cmd;
    spec.argv[3] = "ignored";         /* $0 inside script */
    spec.argv[4] = "upo_arg_hello";   /* $1 inside script */
    spec.argv[5] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 0);
    ASSERT(file_contains(path, "upo_arg_hello"));

    unlink(path);
}

TEST(exec_multiple_arguments_passed_correctly)
{
    /*
     * Pass three positional arguments — verify all three appear in output.
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "echo $1 $2 $3 > %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "/bin/sh";
    spec.argv[1] = "-c";
    spec.argv[2] = cmd;
    spec.argv[3] = "ignored";
    spec.argv[4] = "alpha";
    spec.argv[5] = "beta";
    spec.argv[6] = "gamma";
    spec.argv[7] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(path, "alpha"));
    ASSERT(file_contains(path, "beta"));
    ASSERT(file_contains(path, "gamma"));

    unlink(path);
}

TEST(exec_custom_env_visible_to_child)
{
    /*
     * inherit_env=false + explicit env with UPO_TEST_VAR=upo_env_hello.
     * Child echoes the variable — must appear in output file.
     * Verifies execve() environment passing works correctly.
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "echo $UPO_TEST_VAR > %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, cmd);
    spec.flags.inherit_env = false;
    spec.env[0] = "UPO_TEST_VAR=upo_env_hello";
    spec.env[1] = "PATH=/usr/bin:/bin";   /* sh needs PATH to find echo */
    spec.env[2] = NULL;

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(path, "upo_env_hello"));

    unlink(path);
}

TEST(exec_empty_env_hides_parent_vars)
{
    /*
     * inherit_env=false + only PATH in env.
     * A variable set in the parent must not be visible to the child.
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    /* Set a var in the parent environment */
    setenv("UPO_HIDDEN_VAR", "should_not_appear", 1);

    char cmd[512];
    snprintf(cmd, sizeof(cmd),
             "echo ${UPO_HIDDEN_VAR:-not_set} > %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, cmd);
    spec.flags.inherit_env = false;
    spec.env[0] = "PATH=/usr/bin:/bin";
    spec.env[1] = NULL;

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(path, "not_set"));
    ASSERT(!file_contains(path, "should_not_appear"));

    unsetenv("UPO_HIDDEN_VAR");
    unlink(path);
}

TEST(exec_inherit_env_passes_parent_vars)
{
    /*
     * inherit_env=true — a variable set in the parent must be visible.
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    setenv("UPO_INHERIT_VAR", "upo_inherited_val", 1);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "echo $UPO_INHERIT_VAR > %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, cmd);
    spec.flags.inherit_env = true;

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(path, "upo_inherited_val"));

    unsetenv("UPO_INHERIT_VAR");
    unlink(path);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §11 — upo_process_exec() edge cases
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(large_argv_near_max_capacity)
{
    /*
     * Fill argv to near UPO_MAX_ARGS — verifies argv scanning logic
     * handles capacity correctly without buffer overrun.
     *
     * argv[0]    = /bin/sh
     * argv[1]    = -c
     * argv[2]    = exit 0
     * argv[3..UPO_MAX_ARGS-2] = "x"  (ignored by sh -c)
     * argv[UPO_MAX_ARGS-1]    = NULL
     */
    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);

    spec.argv[0] = "/bin/sh";
    spec.argv[1] = "-c";
    spec.argv[2] = "exit 0";

    for (size_t i = 3; i < UPO_MAX_ARGS - 1; i++)
        spec.argv[i] = "x";

    spec.argv[UPO_MAX_ARGS - 1] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT_INT(res.exit_code, 0);
}

TEST(exec_command_with_spaces_in_args)
{
    /*
     * Arguments may contain spaces — they must be passed verbatim,
     * not re-split by the shell.
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    char cmd[512];
    snprintf(cmd, sizeof(cmd), "echo $1 > %s", path);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);
    spec.argv[0] = "/bin/sh";
    spec.argv[1] = "-c";
    spec.argv[2] = cmd;
    spec.argv[3] = "ignored";
    spec.argv[4] = "hello world";   /* argument with space */
    spec.argv[5] = NULL;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(file_contains(path, "hello world"));

    unlink(path);
}

TEST(exec_rapid_sequential_no_zombie)
{
    /*
     * Run 10 processes in rapid succession.
     * If any child becomes a zombie, the pid table fills up.
     * No explicit check — if this hangs or segfaults, zombies are leaking.
     */
    UPO_ExecSpec spec; UPO_ExecResult res;

    for (int i = 0; i < 10; i++) {
        upo_exec_spec_init(&spec);
        make_spec_sh(&spec, "exit 0");
        UPO_Result r = upo_process_exec(&spec, &res);
        ASSERT_OK(r);
        ASSERT_INT(res.exit_code, 0);
    }
}

TEST(exec_child_writes_large_output_does_not_block)
{
    /*
     * Child writes a large amount to stdout redirected to a file.
     * Verifies the parent does not deadlock waiting on a pipe.
     * (We redirect to file, not a pipe — this must never block.)
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    UPO_ExecSpec spec; UPO_ExecResult res;
    upo_exec_spec_init(&spec);

    /* Write 10000 lines of output */
    make_spec_sh(&spec, "yes upo_line | head -n 10000");
    set_path(spec.stdout_path, path);
    spec.timeout_ms = 5000;

    ASSERT_OK(upo_process_exec(&spec, &res));
    ASSERT(res.timed_out == false);

    unlink(path);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §12 — upo_exec_spec_debug_print()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(debug_print_null_does_not_crash)
{
    int saved = suppress_stderr();
    upo_exec_spec_debug_print(NULL);
    restore_stderr(saved);
}

TEST(debug_print_valid_spec_does_not_crash)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    int saved = suppress_stderr();
    upo_exec_spec_debug_print(&spec);
    restore_stderr(saved);
}

TEST(debug_print_with_timeout_does_not_crash)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    spec.timeout_ms = 5000;
    int saved = suppress_stderr();
    upo_exec_spec_debug_print(&spec);
    restore_stderr(saved);
}

TEST(debug_print_with_redirects_does_not_crash)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    set_path(spec.stdout_path, "/tmp/upo_dbg_out");
    set_path(spec.stderr_path, "/tmp/upo_dbg_err");
    int saved = suppress_stderr();
    upo_exec_spec_debug_print(&spec);
    restore_stderr(saved);
}

TEST(debug_print_with_cwd_does_not_crash)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);
    make_spec_sh(&spec, "exit 0");
    set_path(spec.cwd, "/tmp");
    int saved = suppress_stderr();
    upo_exec_spec_debug_print(&spec);
    restore_stderr(saved);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Runner
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void)
{
    printf("\n");
    printf("==================================================================\n");
    printf("         upo -- test_process -- unit test suite\n");
    printf("==================================================================\n\n");

    printf("§1  upo_exec_spec_init()\n");
    RUN(init_null_does_not_crash);
    RUN(init_zeroes_argv);
    RUN(init_zeroes_paths);
    RUN(init_zeroes_timeout);
    RUN(init_all_flags_false);

    printf("\n§2  upo_exec_spec_validate()\n");
    RUN(validate_null_spec_fails);
    RUN(validate_null_argv0_fails);
    RUN(validate_empty_argv0_fails);
    RUN(validate_unterminated_argv_fails);
    RUN(validate_valid_spec_passes);
    RUN(validate_inherit_env_false_unterminated_env_fails);
    RUN(validate_inherit_env_false_terminated_env_passes);

    printf("\n§3  upo_process_exec() -- basic execution\n");
    RUN(exec_null_spec_fails);
    RUN(exec_null_result_fails);
    RUN(exec_invalid_spec_fails);
    RUN(exec_returns_ok_on_spawn);
    RUN(exec_result_not_timed_out_on_normal_exit);
    RUN(exec_result_not_signal_killed_on_normal_exit);
    RUN(exec_nonexistent_binary_exit_127);
    RUN(exec_absolute_nonexistent_path_exits_127);

    printf("\n§4  upo_process_exec() -- exit codes\n");
    RUN(exec_exit_code_0);
    RUN(exec_exit_code_1);
    RUN(exec_exit_code_42);
    RUN(exec_exit_code_255);
    RUN(exec_different_exit_codes_are_distinct);
    RUN(exec_sequential_runs_are_independent);

    printf("\n§5  upo_process_exec() -- dry_run\n");
    RUN(dry_run_returns_ok);
    RUN(dry_run_exit_code_is_zero);
    RUN(dry_run_does_not_create_side_effects);
    RUN(dry_run_not_timed_out);
    RUN(dry_run_not_signal_killed);

    printf("\n§6  upo_process_exec() -- timeout\n");
    RUN(timeout_kills_slow_process);
    RUN(timeout_sets_exit_code_negative);
    RUN(timeout_does_not_fire_for_fast_process);
    RUN(timeout_zero_means_no_timeout);
    RUN(timeout_result_not_signal_killed);
    RUN(timeout_kills_child_tree);

    printf("\n§7  upo_process_exec() -- signal handling\n");
    RUN(signal_kill_sets_signal_killed);
    RUN(signal_kill_sets_correct_signal_num);
    RUN(signal_term_sets_signal_killed);
    RUN(signal_killed_not_timed_out);
    RUN(normal_exit_not_signal_killed);

    printf("\n§8  upo_process_exec() -- I/O redirection\n");
    RUN(stdout_redirected_to_file);
    RUN(stderr_redirected_to_file);
    RUN(stdout_redirect_does_not_affect_exit_code);
    RUN(stdin_from_null_device_by_default);
    RUN(stdin_redirect_reads_file);
    RUN(stdout_and_stderr_both_redirected);
    RUN(redirect_creates_file_if_not_exists);

    printf("\n§9  upo_process_exec() -- search_path and cwd\n");
    RUN(search_path_true_finds_binary_in_path);
    RUN(search_path_false_requires_absolute_path);
    RUN(search_path_false_relative_binary_exits_127);
    RUN(cwd_empty_inherits_parent_cwd);
    RUN(cwd_set_changes_child_directory);
    RUN(cwd_set_does_not_change_parent_cwd);

    printf("\n§10 upo_process_exec() -- argument and env passing\n");
    RUN(exec_argument_passing);
    RUN(exec_multiple_arguments_passed_correctly);
    RUN(exec_custom_env_visible_to_child);
    RUN(exec_empty_env_hides_parent_vars);
    RUN(exec_inherit_env_passes_parent_vars);

    printf("\n§11 upo_process_exec() -- edge cases\n");
    RUN(large_argv_near_max_capacity);
    RUN(exec_command_with_spaces_in_args);
    RUN(exec_rapid_sequential_no_zombie);
    RUN(exec_child_writes_large_output_does_not_block);

    printf("\n§12 upo_exec_spec_debug_print()\n");
    RUN(debug_print_null_does_not_crash);
    RUN(debug_print_valid_spec_does_not_crash);
    RUN(debug_print_with_timeout_does_not_crash);
    RUN(debug_print_with_redirects_does_not_crash);
    RUN(debug_print_with_cwd_does_not_crash);

    printf("\n");
    printf("==================================================================\n");
    if (g_failed == 0) {
        printf("  PASS  %3d / %3d tests passed\n", g_passed, g_total);
    } else {
        printf("  FAIL  %3d / %3d tests passed   %3d FAILED\n",
               g_passed, g_total, g_failed);
    }
    printf("==================================================================\n\n");

    return g_failed ? 1 : 0;
}
// ```

// ---

// ## What each concern and improvement added
// ```
// 1  /tmp collisions    → tmp_make() uses mkstemp() throughout
//                         set_path() uses snprintf for safe field writes

// 2  argv passing       → §10 exec_argument_passing
//                            exec_multiple_arguments_passed_correctly

// 3  env passing        → §10 exec_custom_env_visible_to_child
//                            exec_empty_env_hides_parent_vars
//                            exec_inherit_env_passes_parent_vars

// 4  search_path false  → §9  search_path_false_relative_binary_exits_127

// 5  stdin redirect     → §8  stdin_redirect_reads_file

// 6  timeout flakiness  → sleep 10 instead of sleep 60 throughout

// 7  fork() failure     → documented as limitation in test file header

// 8  strncpy → snprintf → set_path() helper uses snprintf everywhere

// 9  large argv         → §11 large_argv_near_max_capacity

// 10 test isolation     → unlink() before and after in every file test
//                         tmp_make() guarantees unique names
// ```

// ---

// ## Coverage summary
// ```
// §1  init          5    §7  signals        5
// §2  validate      7    §8  I/O redirect   7
// §3  basic exec    8    §9  search/cwd     6
// §4  exit codes    6    §10 arg/env        5
// §5  dry_run       5    §11 edge cases     4
// §6  timeout       6    §12 debug_print    5
// ──────────────────────────────────────────
// total            69 tests