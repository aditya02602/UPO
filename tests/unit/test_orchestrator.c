#define _POSIX_C_SOURCE 200809L

/* ═══════════════════════════════════════════════════════════════════════════
 * tests/unit/test_orchestrator.c
 *
 * Unit tests for src/core/orchestrator.c
 *
 * Sections:
 *   §1  upo_orch_result_init()
 *   §2  upo_orchestrator_exec() — null guards
 *   §3  upo_orchestrator_exec() — zero batches
 *   §4  upo_orchestrator_exec() — single batch success
 *   §5  upo_orchestrator_exec() — single batch failure modes
 *   §6  upo_orchestrator_exec() — multi-batch / ignore_errors
 *   §7  upo_orchestrator_exec() — result field correctness
 *   §8  upo_orchestrator_exec() — dry_run
 *   §9  upo_orch_result_debug_print()
 *
 * Strategy:
 *   Build a synthetic UPO_Registry with build_spec functions that
 *   point to real Unix binaries (/usr/bin/true, /usr/bin/false,
 *   /usr/bin/sleep) so exec actually runs without needing real
 *   package managers installed.
 *
 *   Each fake build_spec is a thin wrapper that sets argv[0] to
 *   a specific binary and returns immediately — no package logic.
 *
 * Total: 46 tests
 * ═══════════════════════════════════════════════════════════════════════════ */

#include "core/orchestrator.h"
#include "core/registry.h"
#include "core/command.h"
#include "core/error.h"
#include "platform/process.h"
#include "platform/os_detect.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <stdint.h>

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

#define ASSERT_OK(r)  do {                                              \
    if (!(r).ok) {                                                      \
        printf("FAIL\n");                                               \
        fprintf(stderr, "  [FAIL] %s\n"                                 \
                        "         expected OK, got err=%d msg=\"%s\"\n" \
                        "         at %s:%d\n",                          \
                g_current, (r).err.code, (r).err.message,              \
                __FILE__, __LINE__);                                     \
        g_failed++; g_test_failed = 1; return;                          \
    }                                                                   \
} while (0)

#define ASSERT_FAIL(r)  do {                                            \
    if ((r).ok) {                                                       \
        printf("FAIL\n");                                               \
        fprintf(stderr, "  [FAIL] %s\n"                                 \
                        "         expected FAIL, got OK\n"              \
                        "         at %s:%d\n",                          \
                g_current, __FILE__, __LINE__);                         \
        g_failed++; g_test_failed = 1; return;                          \
    }                                                                   \
} while (0)

#define ASSERT_ERR(r, code_)  do {                                      \
    ASSERT_FAIL(r);                                                     \
    if ((r).err.code != (code_)) {                                      \
        printf("FAIL\n");                                               \
        fprintf(stderr, "  [FAIL] %s\n"                                 \
                        "         expected err=%d got err=%d\n"         \
                        "         at %s:%d\n",                          \
                g_current, (int)(code_), (int)(r).err.code,            \
                __FILE__, __LINE__);                                     \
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
 * FAKE BUILD_SPEC FUNCTIONS
 *
 * Each fake points argv[0] at a specific real Unix binary so that
 * upo_process_exec() actually runs it without needing real managers.
 *
 * All fakes set:
 *   flags.search_path = false  (absolute path)
 *   flags.inherit_env = true
 *   timeout_ms        = 5000   (generous for unit tests)
 * ═══════════════════════════════════════════════════════════════════════════ */

/* Succeeds: /usr/bin/true exits 0 */
static UPO_Result build_spec_true(const UPO_Command    *cmd,
                                   const UPO_RouteBatch *batch,
                                   const char           *binary_path,
                                   UPO_ExecSpec         *spec_out)
{
    (void)batch;
    upo_exec_spec_init(spec_out);
    spec_out->argv[0]           = binary_path;
    spec_out->argv[1]           = NULL;
    spec_out->timeout_ms        = 5000;
    spec_out->flags.search_path = false;
    spec_out->flags.inherit_env = true;
    spec_out->flags.dry_run     = cmd->flags.dry_run;
    return UPO_OK();
}

/* Fails: /usr/bin/false exits 1 */
static UPO_Result build_spec_false(const UPO_Command    *cmd,
                                    const UPO_RouteBatch *batch,
                                    const char           *binary_path,
                                    UPO_ExecSpec         *spec_out)
{
    (void)batch;
    upo_exec_spec_init(spec_out);
    spec_out->argv[0]           = binary_path;
    spec_out->argv[1]           = NULL;
    spec_out->timeout_ms        = 5000;
    spec_out->flags.search_path = false;
    spec_out->flags.inherit_env = true;
    spec_out->flags.dry_run     = cmd->flags.dry_run;
    return UPO_OK();
}

/* Times out: /usr/bin/sleep 10 with 200ms timeout */
static UPO_Result build_spec_sleep(const UPO_Command    *cmd,
                                    const UPO_RouteBatch *batch,
                                    const char           *binary_path,
                                    UPO_ExecSpec         *spec_out)
{
    (void)batch;
    upo_exec_spec_init(spec_out);
    spec_out->argv[0]           = binary_path;
    spec_out->argv[1]           = "10";
    spec_out->argv[2]           = NULL;
    spec_out->timeout_ms        = 200;   /* will timeout */
    spec_out->flags.search_path = false;
    spec_out->flags.inherit_env = true;
    spec_out->flags.dry_run     = cmd->flags.dry_run;
    return UPO_OK();
}

/* Build spec itself fails — simulates bad manager */
static UPO_Result build_spec_fail(const UPO_Command    *cmd,
                                   const UPO_RouteBatch *batch,
                                   const char           *binary_path,
                                   UPO_ExecSpec         *spec_out)
{
    (void)cmd; (void)batch; (void)binary_path; (void)spec_out;
    return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "build_spec failed intentionally");
}

/* ═══════════════════════════════════════════════════════════════════════════
 * REGISTRY BUILDER HELPERS
 *
 * Constructs a UPO_Registry directly without going through os_detect.
 * Manually populates managers[] to point at real binaries.
 * ═══════════════════════════════════════════════════════════════════════════ */

/*
 * reg_add_manager()
 *   Add one manager entry directly into registry->managers[].
 *   available=true, binary_path set to given path.
 */
static void reg_add_manager(UPO_Registry    *reg,
                              const char      *id,
                              const char      *binary_path,
                              UPO_BuildSpecFn  build_spec)
{
    if (reg->count >= UPO_REGISTRY_MAX_MANAGERS) return;

    UPO_ManagerDef *def = &reg->managers[reg->count++];
    memset(def, 0, sizeof(*def));

    strncpy(def->id,          id,          UPO_MANAGER_ID_MAX       - 1);
    strncpy(def->binary_path, binary_path, UPO_MAX_PATH_LEN         - 1);
    strncpy(def->display_name,"Test",      UPO_MANAGER_DISPLAY_NAME_MAX - 1);

    def->id         [UPO_MANAGER_ID_MAX       - 1] = '\0';
    def->binary_path[UPO_MAX_PATH_LEN         - 1] = '\0';
    def->display_name[UPO_MANAGER_DISPLAY_NAME_MAX - 1] = '\0';

    def->supported_ops = UPO_OPS_ALL;
    def->os_priority   = 10;
    def->available     = true;
    def->build_spec    = build_spec;
}

/*
 * make_registry_true()
 *   Registry with one manager: "true-mgr" → /usr/bin/true
 */
static UPO_Registry make_registry_true(void)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "true-mgr", "/usr/bin/true", build_spec_true);
    return reg;
}

/*
 * make_registry_false()
 *   Registry with one manager: "false-mgr" → /usr/bin/false
 */
static UPO_Registry make_registry_false(void)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "false-mgr", "/usr/bin/false", build_spec_false);
    return reg;
}

/*
 * make_registry_two()
 *   Registry with two managers: true-mgr and false-mgr
 */
static UPO_Registry make_registry_two(void)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "true-mgr",  "/usr/bin/true",  build_spec_true);
    reg_add_manager(&reg, "false-mgr", "/usr/bin/false", build_spec_false);
    return reg;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * COMMAND BUILDER HELPERS
 * ═══════════════════════════════════════════════════════════════════════════ */

static UPO_Command make_cmd(UPO_Operation op)
{
    UPO_Command cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.operation = op;
    return cmd;
}

/*
 * cmd_add_batch()
 *   Directly inject a pre-routed batch into cmd->batches[].
 *   Bypasses routing — used to control exactly what orchestrator sees.
 */
static void cmd_add_batch(UPO_Command *cmd, const char *manager_id)
{
    if (cmd->batch_count >= UPO_MAX_PACKAGES) return;
    UPO_RouteBatch *b = &cmd->batches[cmd->batch_count++];
    memset(b, 0, sizeof(*b));
    strncpy(b->manager_id, manager_id, UPO_MANAGER_ID_MAX - 1);
    b->manager_id[UPO_MANAGER_ID_MAX - 1] = '\0';
    b->count = 0;   /* no packages needed — build_spec ignores them */
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §1 — upo_orch_result_init()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(init_null_no_crash)
{
    upo_orch_result_init(NULL);
    ASSERT(true);
}

TEST(init_zeroes_all_fields)
{
    UPO_OrchResult r;
    memset(&r, 0xFF, sizeof(r));   /* poison */
    upo_orch_result_init(&r);
    ASSERT_INT(r.batch_count,     0);
    ASSERT_INT(r.total_batches,   0);
    ASSERT_INT(r.succeeded_count, 0);
    ASSERT_INT(r.failed_count,    0);
    ASSERT(r.stopped_early == false);
    ASSERT(r.dry_run       == false);
}

TEST(init_idempotent)
{
    UPO_OrchResult r;
    upo_orch_result_init(&r);
    upo_orch_result_init(&r);   /* second call must be safe */
    ASSERT_INT(r.batch_count, 0);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §2 — upo_orchestrator_exec() — null guards
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_null_registry_fails)
{
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_ERR(upo_orchestrator_exec(NULL, &cmd, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(exec_null_cmd_fails)
{
    UPO_Registry   reg = make_registry_true();
    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_ERR(upo_orchestrator_exec(&reg, NULL, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(exec_null_result_out_fails)
{
    UPO_Registry reg = make_registry_true();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    ASSERT_ERR(upo_orchestrator_exec(&reg, &cmd, NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §3 — upo_orchestrator_exec() — zero batches
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_zero_batches_returns_ok)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
}

TEST(exec_zero_batches_counts_all_zero)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.batch_count,     0);
    ASSERT_INT(res.succeeded_count, 0);
    ASSERT_INT(res.failed_count,    0);
    ASSERT_INT(res.total_batches,   0);
}

TEST(exec_zero_batches_not_stopped_early)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT(res.stopped_early == false);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §4 — upo_orchestrator_exec() — single batch success
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_single_success_returns_ok)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
}

TEST(exec_single_success_succeeded_count_one)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.succeeded_count, 1);
    ASSERT_INT(res.failed_count,    0);
}

TEST(exec_single_success_batch_count_one)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.batch_count, 1);
}

TEST(exec_single_success_batch_result_flags)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);

    const UPO_BatchResult *br = &res.batch_results[0];
    ASSERT(br->spec_built == true);
    ASSERT(br->spec_valid == true);
    ASSERT(br->executed   == true);
    ASSERT(br->succeeded  == true);
}

TEST(exec_single_success_exit_code_zero)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.batch_results[0].exec_result.exit_code, 0);
}

TEST(exec_single_success_not_stopped_early)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT(res.stopped_early == false);
}

TEST(exec_single_success_manager_id_copied)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_STR(res.batch_results[0].manager_id, "true-mgr");
}

TEST(exec_total_batches_set_correctly)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.total_batches, 1);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §5 — upo_orchestrator_exec() — single batch failure modes
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_exit_nonzero_not_succeeded)
{
    UPO_Registry   reg = make_registry_false();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "false-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
    ASSERT(res.batch_results[0].succeeded == false);
}

TEST(exec_exit_nonzero_failed_count_one)
{
    UPO_Registry   reg = make_registry_false();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "false-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.failed_count,    1);
    ASSERT_INT(res.succeeded_count, 0);
}

TEST(exec_exit_nonzero_executed_true)
{
    /*
     * A nonzero exit is still an execution — executed must be true.
     * Only process spawn failure sets executed=false.
     */
    UPO_Registry   reg = make_registry_false();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "false-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT(res.batch_results[0].executed == true);
}

TEST(exec_timed_out_not_succeeded)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "sleep-mgr", "/usr/bin/sleep", build_spec_sleep);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "sleep-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
    ASSERT(res.batch_results[0].succeeded       == false);
    ASSERT(res.batch_results[0].exec_result.timed_out == true);
}

TEST(exec_build_spec_fail_spec_built_false)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "fail-mgr", "/usr/bin/true", build_spec_fail);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "fail-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
    ASSERT(res.batch_results[0].spec_built == false);
    ASSERT(res.batch_results[0].succeeded  == false);
    ASSERT_INT(res.failed_count, 1);
}

TEST(exec_build_spec_fail_not_executed)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "fail-mgr", "/usr/bin/true", build_spec_fail);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "fail-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT(res.batch_results[0].executed == false);
}

TEST(exec_unknown_manager_returns_fail)
{
    /*
     * Batch references a manager not in the registry.
     * upo_registry_find() will fail → orchestrator returns UPO_FAIL.
     */
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "nonexistent-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    UPO_Result r = upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_FAIL(r);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §6 — upo_orchestrator_exec() — multi-batch / ignore_errors
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_two_success_batches)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "true-mgr-a", "/usr/bin/true", build_spec_true);
    reg_add_manager(&reg, "true-mgr-b", "/usr/bin/true", build_spec_true);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr-a");
    cmd_add_batch(&cmd, "true-mgr-b");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
    ASSERT_INT(res.succeeded_count, 2);
    ASSERT_INT(res.failed_count,    0);
    ASSERT_INT(res.batch_count,     2);
    ASSERT(res.stopped_early == false);
}

TEST(exec_fail_fast_stops_at_first_failure)
{
    /*
     * Batch 0: false-mgr → exits 1 → fails
     * Batch 1: true-mgr  → would succeed
     * ignore_errors=false → must stop after batch 0
     */
    UPO_Registry reg = make_registry_two();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.ignore_errors = false;
    cmd_add_batch(&cmd, "false-mgr");
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
    ASSERT_INT(res.batch_count,  1);   /* only first batch ran */
    ASSERT_INT(res.failed_count, 1);
    ASSERT(res.stopped_early == true);
}

TEST(exec_fail_fast_second_batch_not_recorded)
{
    UPO_Registry reg = make_registry_two();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.ignore_errors = false;
    cmd_add_batch(&cmd, "false-mgr");
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);

    /* second batch result must be zeroed — never written */
    ASSERT(res.batch_results[1].manager_id[0] == '\0');
    ASSERT(res.batch_results[1].executed      == false);
}

TEST(exec_ignore_errors_runs_all_batches)
{
    /*
     * Batch 0: false-mgr → fails
     * Batch 1: true-mgr  → succeeds
     * ignore_errors=true → both must run
     */
    UPO_Registry reg = make_registry_two();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.ignore_errors = true;
    cmd_add_batch(&cmd, "false-mgr");
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
    ASSERT_INT(res.batch_count,     2);
    ASSERT_INT(res.failed_count,    1);
    ASSERT_INT(res.succeeded_count, 1);
    ASSERT(res.stopped_early == false);
}

TEST(exec_ignore_errors_both_fail)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "false-a", "/usr/bin/false", build_spec_false);
    reg_add_manager(&reg, "false-b", "/usr/bin/false", build_spec_false);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.ignore_errors = true;
    cmd_add_batch(&cmd, "false-a");
    cmd_add_batch(&cmd, "false-b");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
    ASSERT_INT(res.failed_count,    2);
    ASSERT_INT(res.succeeded_count, 0);
    ASSERT_INT(res.batch_count,     2);
    ASSERT(res.stopped_early == false);
}

TEST(exec_last_batch_fails_not_stopped_early)
{
    /*
     * Only one batch, it fails.
     * stopped_early must be false — no remaining batches.
     */
    UPO_Registry   reg = make_registry_false();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.ignore_errors = false;
    cmd_add_batch(&cmd, "false-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT(res.stopped_early == false);
}

TEST(exec_three_batches_stop_at_second)
{
    /*
     * Batch 0: true  → succeeds
     * Batch 1: false → fails  → stop here (ignore_errors=false)
     * Batch 2: true  → never runs
     */
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "t1",  "/usr/bin/true",  build_spec_true);
    reg_add_manager(&reg, "f1",  "/usr/bin/false", build_spec_false);
    reg_add_manager(&reg, "t2",  "/usr/bin/true",  build_spec_true);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.ignore_errors = false;
    cmd_add_batch(&cmd, "t1");
    cmd_add_batch(&cmd, "f1");
    cmd_add_batch(&cmd, "t2");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
    ASSERT_INT(res.batch_count,     2);
    ASSERT_INT(res.succeeded_count, 1);
    ASSERT_INT(res.failed_count,    1);
    ASSERT(res.stopped_early == true);
    ASSERT_INT(res.total_batches, 3);
}

TEST(exec_total_batches_reflects_cmd_batch_count)
{
    UPO_Registry reg = make_registry_two();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");
    cmd_add_batch(&cmd, "false-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.total_batches, 2);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §7 — upo_orchestrator_exec() — result field correctness
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_package_count_copied_into_batch_result)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);

    /* add batch with 3 fake packages injected directly */
    if (cmd.batch_count < UPO_MAX_PACKAGES) {
        UPO_RouteBatch *b = &cmd.batches[cmd.batch_count++];
        memset(b, 0, sizeof(*b));
        strncpy(b->manager_id, "true-mgr", UPO_MANAGER_ID_MAX - 1);
        b->count = 3;   /* fake package count */
    }

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.batch_results[0].package_count, 3);
}

TEST(exec_batch_result_err_populated_on_build_fail)
{
    UPO_Registry reg;
    memset(&reg, 0, sizeof(reg));
    reg.os_family = UPO_OS_LINUX;
    reg_add_manager(&reg, "fail-mgr", "/usr/bin/true", build_spec_fail);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "fail-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);

    ASSERT(res.batch_results[0].err.code != UPO_ERR_NONE);
    ASSERT(res.batch_results[0].err.message[0] != '\0');
}

TEST(exec_batch_result_err_clear_on_success)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT_INT(res.batch_results[0].err.code, UPO_ERR_NONE);
}

TEST(exec_multiple_batch_results_independent)
{
    /*
     * Verify batch_results[0] and [1] are independent structs —
     * success/failure in one does not bleed into the other.
     */
    UPO_Registry reg = make_registry_two();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.ignore_errors = true;
    cmd_add_batch(&cmd, "true-mgr");
    cmd_add_batch(&cmd, "false-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);

    ASSERT(res.batch_results[0].succeeded == true);
    ASSERT(res.batch_results[1].succeeded == false);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §8 — upo_orchestrator_exec() — dry_run
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(exec_dry_run_returns_ok)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.dry_run = true;
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    ASSERT_OK(upo_orchestrator_exec(&reg, &cmd, &res));
}

TEST(exec_dry_run_flag_set_in_result)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.dry_run = true;
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT(res.dry_run == true);
}

TEST(exec_dry_run_reports_succeeded)
{
    /*
     * dry_run exits 0 per process layer contract.
     * Result must show succeeded=true.
     */
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.dry_run = true;
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT(res.batch_results[0].succeeded == true);
}

TEST(exec_no_dry_run_flag_not_set)
{
    UPO_Registry   reg = make_registry_true();
    UPO_Command    cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.dry_run = false;
    cmd_add_batch(&cmd, "true-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    ASSERT(res.dry_run == false);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §9 — upo_orch_result_debug_print()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(debug_print_null_no_crash)
{
    upo_orch_result_debug_print(NULL);
    ASSERT(true);
}

TEST(debug_print_empty_result_no_crash)
{
    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orch_result_debug_print(&res);
    ASSERT(true);
}

TEST(debug_print_populated_result_no_crash)
{
    UPO_Registry reg = make_registry_two();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd.flags.ignore_errors = true;
    cmd_add_batch(&cmd, "true-mgr");
    cmd_add_batch(&cmd, "false-mgr");

    UPO_OrchResult res;
    upo_orch_result_init(&res);
    upo_orchestrator_exec(&reg, &cmd, &res);
    upo_orch_result_debug_print(&res);
    ASSERT(true);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * RUNNER
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void)
{
    printf("\n");
    printf("══════════════════════════════════════════════════════════════════\n");
    printf("         upo -- test_orchestrator -- unit test suite\n");
    printf("══════════════════════════════════════════════════════════════════\n\n");

    printf("§1  upo_orch_result_init()\n");
    RUN(init_null_no_crash);
    RUN(init_zeroes_all_fields);
    RUN(init_idempotent);

    printf("\n§2  upo_orchestrator_exec() — null guards\n");
    RUN(exec_null_registry_fails);
    RUN(exec_null_cmd_fails);
    RUN(exec_null_result_out_fails);

    printf("\n§3  upo_orchestrator_exec() — zero batches\n");
    RUN(exec_zero_batches_returns_ok);
    RUN(exec_zero_batches_counts_all_zero);
    RUN(exec_zero_batches_not_stopped_early);

    printf("\n§4  upo_orchestrator_exec() — single batch success\n");
    RUN(exec_single_success_returns_ok);
    RUN(exec_single_success_succeeded_count_one);
    RUN(exec_single_success_batch_count_one);
    RUN(exec_single_success_batch_result_flags);
    RUN(exec_single_success_exit_code_zero);
    RUN(exec_single_success_not_stopped_early);
    RUN(exec_single_success_manager_id_copied);
    RUN(exec_total_batches_set_correctly);

    printf("\n§5  upo_orchestrator_exec() — single batch failure modes\n");
    RUN(exec_exit_nonzero_not_succeeded);
    RUN(exec_exit_nonzero_failed_count_one);
    RUN(exec_exit_nonzero_executed_true);
    RUN(exec_timed_out_not_succeeded);
    RUN(exec_build_spec_fail_spec_built_false);
    RUN(exec_build_spec_fail_not_executed);
    RUN(exec_unknown_manager_returns_fail);

    printf("\n§6  upo_orchestrator_exec() — multi-batch / ignore_errors\n");
    RUN(exec_two_success_batches);
    RUN(exec_fail_fast_stops_at_first_failure);
    RUN(exec_fail_fast_second_batch_not_recorded);
    RUN(exec_ignore_errors_runs_all_batches);
    RUN(exec_ignore_errors_both_fail);
    RUN(exec_last_batch_fails_not_stopped_early);
    RUN(exec_three_batches_stop_at_second);
    RUN(exec_total_batches_reflects_cmd_batch_count);

    printf("\n§7  upo_orchestrator_exec() — result field correctness\n");
    RUN(exec_package_count_copied_into_batch_result);
    RUN(exec_batch_result_err_populated_on_build_fail);
    RUN(exec_batch_result_err_clear_on_success);
    RUN(exec_multiple_batch_results_independent);

    printf("\n§8  upo_orchestrator_exec() — dry_run\n");
    RUN(exec_dry_run_returns_ok);
    RUN(exec_dry_run_flag_set_in_result);
    RUN(exec_dry_run_reports_succeeded);
    RUN(exec_no_dry_run_flag_not_set);

    printf("\n§9  upo_orch_result_debug_print()\n");
    RUN(debug_print_null_no_crash);
    RUN(debug_print_empty_result_no_crash);
    RUN(debug_print_populated_result_no_crash);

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
// ```

// ---

// ## Coverage summary
// ```
// §1  init              3  — null, zeroes, idempotent
// §2  null guards       3  — registry, cmd, result_out
// §3  zero batches      3  — ok, counts zero, not stopped
// §4  single success    8  — ok, counts, flags, exit, stopped, id, total
// §5  failure modes     7  — nonzero exit, executed flag, timeout,
//                            build_spec fail, unknown manager
// §6  multi/ignore     8  — two success, fail fast, second not recorded,
//                            ignore all, both fail, last fails, three batches,
//                            total_batches
// §7  field correctness 4  — package_count, err populated, err clear, independent
// §8  dry_run           4  — ok, flag set, succeeded, not set
// §9  debug_print       3  — null, empty, populated
// ────────────────────────
// total                46 tests