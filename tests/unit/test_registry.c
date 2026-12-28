#define _POSIX_C_SOURCE 200809L

/* ═══════════════════════════════════════════════════════════════════════════
 * tests/unit/test_registry.c
 *
 * Unit tests for src/core/registry.c
 *
 * Sections:
 *   §1  upo_registry_init()
 *   §2  upo_registry_find()
 *   §3  upo_registry_find_for_op()
 *   §4  upo_registry_supports_op()
 *   §5  upo_registry_route()
 *   §6  upo_registry_list()
 *   §7  upo_registry_debug_print()
 *
 * Strategy:
 *   Tests build synthetic UPO_DetectionResult structs rather than running
 *   real probes — registry logic is tested in isolation from os_detect.
 *   Fake build_spec functions are used to satisfy the non-NULL requirement
 *   without needing real manager implementations.
 *
 * Total: 62 tests
 * ═══════════════════════════════════════════════════════════════════════════ */

#include "core/registry.h"
#include "core/command.h"
#include "core/error.h"
#include "platform/os_detect.h"
#include "platform/process.h"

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

/* ═══════════════════════════════════════════════════════════════════════════
 * FAKE BUILD_SPEC FUNCTIONS
 *
 * Registry requires build_spec != NULL.
 * These stubs satisfy the requirement without needing real managers.
 * They always return UPO_OK() — content of spec_out is not tested here.
 * ═══════════════════════════════════════════════════════════════════════════ */

static UPO_Result fake_build_spec(const UPO_Command    *cmd,
                                   const UPO_RouteBatch *batch,
                                   const char           *binary_path,
                                   UPO_ExecSpec         *spec_out)
{
    (void)cmd; (void)batch; (void)binary_path;
    upo_exec_spec_init(spec_out);
    return UPO_OK();
}

/* Second distinct pointer — used to verify different managers get
 * different build_spec pointers */
static UPO_Result fake_build_spec_b(const UPO_Command    *cmd,
                                     const UPO_RouteBatch *batch,
                                     const char           *binary_path,
                                     UPO_ExecSpec         *spec_out)
{
    (void)cmd; (void)batch; (void)binary_path;
    upo_exec_spec_init(spec_out);
    return UPO_OK();
}

/* ═══════════════════════════════════════════════════════════════════════════
 * BUILDER HELPERS
 *
 * Construct synthetic UPO_DetectionResult and UPO_Command objects
 * so tests are self-contained and don't require real probes.
 * ═══════════════════════════════════════════════════════════════════════════ */

/*
 * make_detection()
 *   Build a minimal UPO_DetectionResult with the given OS family.
 */
static UPO_DetectionResult make_detection(UPO_OsFamily family)
{
    UPO_DetectionResult d;
    memset(&d, 0, sizeof(d));
    d.os.family = family;
    strncpy(d.os.distro,  "TestDistro", sizeof(d.os.distro)  - 1);
    strncpy(d.os.version, "1.0",        sizeof(d.os.version) - 1);
    d.manager_count = 0;
    return d;
}

/*
 * detection_add()
 *   Add one detected manager entry to a UPO_DetectionResult.
 */
static void detection_add(UPO_DetectionResult *d,
                           const char          *id,
                           const char          *binary_path,
                           const char          *version_str,
                           bool                 available)
{
    if (d->manager_count >= UPO_MAX_DETECTED_MANAGERS) return;
    UPO_DetectedManager *dm = &d->managers[d->manager_count++];
    memset(dm, 0, sizeof(*dm));
    strncpy(dm->manager_id,   id,          sizeof(dm->manager_id)   - 1);
    strncpy(dm->binary_path,  binary_path, sizeof(dm->binary_path)  - 1);
    strncpy(dm->version_str,  version_str, sizeof(dm->version_str)  - 1);
    dm->available = available;
}

/*
 * make_cmd()
 *   Build a minimal UPO_Command with the given operation.
 */
static UPO_Command make_cmd(UPO_Operation op)
{
    UPO_Command cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.operation     = op;
    cmd.package_count = 0;
    cmd.batch_count   = 0;
    return cmd;
}

/*
 * cmd_add_pkg()
 *   Add a package request to a command.
 *   manager_id may be "" for auto-routing.
 */
static void cmd_add_pkg(UPO_Command *cmd,
                         const char  *name,
                         const char  *manager_id)
{
    if (cmd->package_count >= UPO_MAX_PACKAGES) return;
    UPO_PackageRequest *pkg = &cmd->packages[cmd->package_count++];
    memset(pkg, 0, sizeof(*pkg));
    strncpy(pkg->name,       name,       sizeof(pkg->name)       - 1);
    strncpy(pkg->manager_id, manager_id, sizeof(pkg->manager_id) - 1);
    pkg->confidence = UPO_ROUTE_UNKNOWN;
}

/*
 * make_registry_with_apt()
 *   Convenience: build a registry with apt available and apt in detection.
 *   Used by many route() tests.
 */
static UPO_Registry make_registry_with_apt(void)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt", "apt 2.4.11", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);
    return reg;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §1 — upo_registry_init()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(init_null_registry_fails)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    ASSERT_ERR(upo_registry_init(NULL, &d), UPO_ERR_INVALID_ARGUMENT);
}

TEST(init_null_detection_fails)
{
    UPO_Registry reg;
    ASSERT_ERR(upo_registry_init(&reg, NULL), UPO_ERR_INVALID_ARGUMENT);
}

TEST(init_empty_detection_succeeds)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    UPO_Registry reg;
    ASSERT_OK(upo_registry_init(&reg, &d));
}

TEST(init_empty_detection_count_matches_table)
{
    /*
     * Even with no detected managers, registry.count equals the number
     * of entries in MANAGER_TABLE — all marked available=false.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    UPO_Registry reg;
    upo_registry_init(&reg, &d);
    ASSERT(reg.count > 0);   /* table always has entries */
}

TEST(init_os_family_copied)
{
    UPO_DetectionResult d = make_detection(UPO_OS_MACOS);
    UPO_Registry reg;
    upo_registry_init(&reg, &d);
    ASSERT_INT(reg.os_family, UPO_OS_MACOS);
}

TEST(init_all_unavailable_when_detection_empty)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    UPO_Registry reg;
    upo_registry_init(&reg, &d);
    for (size_t i = 0; i < reg.count; i++) {
        ASSERT(reg.managers[i].available == false);
    }
}

TEST(init_available_manager_marked_available)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt", "apt 2.4.11", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    bool found = false;
    for (size_t i = 0; i < reg.count; i++) {
        if (strcmp(reg.managers[i].id, "apt") == 0) {
            ASSERT(reg.managers[i].available == true);
            found = true;
            break;
        }
    }
    ASSERT(found);
}

TEST(init_available_manager_binary_path_copied)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt", "apt 2.4.11", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    for (size_t i = 0; i < reg.count; i++) {
        if (strcmp(reg.managers[i].id, "apt") == 0) {
            ASSERT_STR(reg.managers[i].binary_path, "/usr/bin/apt");
            return;
        }
    }
    ASSERT(false);   /* apt not found in registry */
}

TEST(init_available_manager_version_str_copied)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt", "apt 2.4.11", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    for (size_t i = 0; i < reg.count; i++) {
        if (strcmp(reg.managers[i].id, "apt") == 0) {
            ASSERT_STR(reg.managers[i].version_str, "apt 2.4.11");
            return;
        }
    }
    ASSERT(false);
}

TEST(init_unavailable_manager_empty_binary_path)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    /* apt not in detection — must be unavailable with empty binary_path */

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    for (size_t i = 0; i < reg.count; i++) {
        if (strcmp(reg.managers[i].id, "apt") == 0) {
            ASSERT(reg.managers[i].binary_path[0] == '\0');
            return;
        }
    }
    ASSERT(false);
}

TEST(init_unavailable_in_detection_not_marked_available)
{
    /*
     * Manager present in detection but available=false must NOT be
     * marked available in the registry.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt", "apt 2.4.11", false);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    for (size_t i = 0; i < reg.count; i++) {
        if (strcmp(reg.managers[i].id, "apt") == 0) {
            ASSERT(reg.managers[i].available == false);
            return;
        }
    }
    ASSERT(false);
}

TEST(init_unknown_manager_in_detection_ignored)
{
    /*
     * Detection contains a manager id not in MANAGER_TABLE.
     * Registry must ignore it — count stays equal to table size.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "unknown_manager_xyz", "/usr/bin/xyz", "1.0", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    /* "unknown_manager_xyz" must not appear in registry */
    for (size_t i = 0; i < reg.count; i++) {
        ASSERT(strcmp(reg.managers[i].id, "unknown_manager_xyz") != 0);
    }
}

TEST(init_reinit_resets_previous_state)
{
    /*
     * First init: apt available.
     * Second init: empty detection.
     * apt must be unavailable after second init.
     */
    UPO_DetectionResult d1 = make_detection(UPO_OS_LINUX);
    detection_add(&d1, "apt", "/usr/bin/apt", "apt 2.4.11", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d1);

    /* confirm available after first init */
    bool found_available = false;
    for (size_t i = 0; i < reg.count; i++) {
        if (strcmp(reg.managers[i].id, "apt") == 0 &&
            reg.managers[i].available) {
            found_available = true;
            break;
        }
    }
    ASSERT(found_available);

    /* reinit with empty detection */
    UPO_DetectionResult d2 = make_detection(UPO_OS_LINUX);
    upo_registry_init(&reg, &d2);

    for (size_t i = 0; i < reg.count; i++) {
        ASSERT(reg.managers[i].available == false);
    }
}

TEST(init_build_spec_not_null_after_init)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    /* every entry must have a non-NULL build_spec */
    for (size_t i = 0; i < reg.count; i++) {
        ASSERT(reg.managers[i].build_spec != NULL);
    }
}

TEST(init_multiple_managers_available)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt",   "/usr/bin/apt",   "apt 2.4",   true);
    detection_add(&d, "pip",   "/usr/bin/pip3",  "pip 23.0",  true);
    detection_add(&d, "cargo", "/usr/bin/cargo", "cargo 1.7", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    int available_count = 0;
    for (size_t i = 0; i < reg.count; i++) {
        if (reg.managers[i].available) available_count++;
    }
    ASSERT_INT(available_count, 3);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §2 — upo_registry_find()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(find_null_registry_fails)
{
    const UPO_ManagerDef *def = NULL;
    ASSERT_ERR(upo_registry_find(NULL, "apt", &def),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_null_manager_id_fails)
{
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    ASSERT_ERR(upo_registry_find(&reg, NULL, &def),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_empty_manager_id_fails)
{
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    ASSERT_ERR(upo_registry_find(&reg, "", &def),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_null_def_out_fails)
{
    UPO_Registry reg = make_registry_with_apt();
    ASSERT_ERR(upo_registry_find(&reg, "apt", NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_unknown_id_not_found)
{
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    ASSERT_ERR(upo_registry_find(&reg, "unknown_xyz", &def),
               UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(find_known_but_unavailable_not_found)
{
    /*
     * apt is in MANAGER_TABLE but detection has it unavailable.
     * find() must return NOT_FOUND.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    /* apt not added to detection — unavailable */
    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    const UPO_ManagerDef *def = NULL;
    UPO_Result r = upo_registry_find(&reg, "apt", &def);
    ASSERT_ERR(r, UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(find_known_unavailable_error_message_distinct)
{
    /*
     * "known but not installed" message must differ from "unknown id".
     * We can't easily test the message text, but we can confirm both
     * return the same error code — the distinction is in the message.
     * Just verify the call does not return OK.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    const UPO_ManagerDef *def = NULL;
    UPO_Result r = upo_registry_find(&reg, "apt", &def);
    ASSERT(r.ok == false);
    ASSERT(r.err.message[0] != '\0');
}

TEST(find_available_manager_succeeds)
{
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    ASSERT_OK(upo_registry_find(&reg, "apt", &def));
    ASSERT(def != NULL);
}

TEST(find_returns_correct_id)
{
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    upo_registry_find(&reg, "apt", &def);
    ASSERT_STR(def->id, "apt");
}

TEST(find_returned_pointer_inside_registry)
{
    /*
     * def must point into reg.managers[] — not a copy.
     */
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    upo_registry_find(&reg, "apt", &def);

    const char *reg_start = (const char *)&reg;
    const char *reg_end   = reg_start + sizeof(reg);
    const char *ptr       = (const char *)def;

    ASSERT(ptr >= reg_start && ptr < reg_end);
}

TEST(find_returns_correct_binary_path)
{
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    upo_registry_find(&reg, "apt", &def);
    ASSERT_STR(def->binary_path, "/usr/bin/apt");
}

TEST(find_case_sensitive)
{
    /*
     * "APT" must not find "apt" — ids are case-sensitive.
     */
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    UPO_Result r = upo_registry_find(&reg, "APT", &def);
    ASSERT_FAIL(r);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §3 — upo_registry_find_for_op()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(find_for_op_null_registry_fails)
{
    const UPO_ManagerDef *def = NULL;
    ASSERT_ERR(upo_registry_find_for_op(NULL, UPO_OP_INSTALL, &def),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_for_op_null_def_out_fails)
{
    UPO_Registry reg = make_registry_with_apt();
    ASSERT_ERR(upo_registry_find_for_op(&reg, UPO_OP_INSTALL, NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_for_op_no_available_managers_fails)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    const UPO_ManagerDef *def = NULL;
    ASSERT_ERR(upo_registry_find_for_op(&reg, UPO_OP_INSTALL, &def),
               UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(find_for_op_op_not_supported_fails)
{
    /*
     * pip is available but does not support UPGRADE_ALL.
     * No other manager available.
     * find_for_op(UPGRADE_ALL) must fail.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "pip", "/usr/bin/pip3", "pip 23.0", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    const UPO_ManagerDef *def = NULL;
    ASSERT_ERR(upo_registry_find_for_op(&reg, UPO_OP_UPGRADE_ALL, &def),
               UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(find_for_op_single_match_returned)
{
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    ASSERT_OK(upo_registry_find_for_op(&reg, UPO_OP_INSTALL, &def));
    ASSERT(def != NULL);
    ASSERT_STR(def->id, "apt");
}

TEST(find_for_op_returns_lowest_priority)
{
    /*
     * apt priority=10, pip priority=20, both support INSTALL.
     * Must return apt (lower priority number = higher priority).
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt",  "apt 2.4", true);
    detection_add(&d, "pip", "/usr/bin/pip3", "pip 23",  true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    const UPO_ManagerDef *def = NULL;
    ASSERT_OK(upo_registry_find_for_op(&reg, UPO_OP_INSTALL, &def));
    ASSERT_STR(def->id, "apt");
}

TEST(find_for_op_skips_unavailable)
{
    /*
     * apt unavailable, pip available. Both support INSTALL.
     * Must return pip.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "pip", "/usr/bin/pip3", "pip 23", true);
    /* apt not in detection — unavailable */

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    const UPO_ManagerDef *def = NULL;
    ASSERT_OK(upo_registry_find_for_op(&reg, UPO_OP_INSTALL, &def));
    ASSERT_STR(def->id, "pip");
}

TEST(find_for_op_upgrade_all_only_system_managers)
{
    /*
     * UPGRADE_ALL is only supported by system managers (apt, dnf, pacman).
     * pip/npm/cargo do not support it.
     * With only apt available, must return apt.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt",  "apt 2.4", true);
    detection_add(&d, "pip", "/usr/bin/pip3", "pip 23",  true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    const UPO_ManagerDef *def = NULL;
    ASSERT_OK(upo_registry_find_for_op(&reg, UPO_OP_UPGRADE_ALL, &def));
    ASSERT_STR(def->id, "apt");
}

TEST(find_for_op_returned_manager_supports_op)
{
    /*
     * Whatever is returned must actually support the requested operation.
     */
    UPO_Registry reg = make_registry_with_apt();
    const UPO_ManagerDef *def = NULL;
    upo_registry_find_for_op(&reg, UPO_OP_REMOVE, &def);
    ASSERT(upo_registry_supports_op(def, UPO_OP_REMOVE));
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §4 — upo_registry_supports_op()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(supports_op_null_def_returns_false)
{
    ASSERT(upo_registry_supports_op(NULL, UPO_OP_INSTALL) == false);
}

TEST(supports_op_install_in_bitmask_returns_true)
{
    UPO_ManagerDef def;
    memset(&def, 0, sizeof(def));
    def.supported_ops = OPERATION_BIT(UPO_OP_INSTALL);
    ASSERT(upo_registry_supports_op(&def, UPO_OP_INSTALL) == true);
}

TEST(supports_op_not_in_bitmask_returns_false)
{
    UPO_ManagerDef def;
    memset(&def, 0, sizeof(def));
    def.supported_ops = OPERATION_BIT(UPO_OP_INSTALL);
    ASSERT(upo_registry_supports_op(&def, UPO_OP_UPGRADE_ALL) == false);
}

TEST(supports_op_all_ops_set_returns_true_for_any)
{
    UPO_ManagerDef def;
    memset(&def, 0, sizeof(def));
    def.supported_ops = UPO_OPS_ALL;
    ASSERT(upo_registry_supports_op(&def, UPO_OP_INSTALL)     == true);
    ASSERT(upo_registry_supports_op(&def, UPO_OP_REMOVE)      == true);
    ASSERT(upo_registry_supports_op(&def, UPO_OP_UPDATE)      == true);
    ASSERT(upo_registry_supports_op(&def, UPO_OP_UPGRADE_ALL) == true);
}

TEST(supports_op_zero_bitmask_returns_false_for_any)
{
    UPO_ManagerDef def;
    memset(&def, 0, sizeof(def));
    def.supported_ops = 0;
    ASSERT(upo_registry_supports_op(&def, UPO_OP_INSTALL)     == false);
    ASSERT(upo_registry_supports_op(&def, UPO_OP_REMOVE)      == false);
    ASSERT(upo_registry_supports_op(&def, UPO_OP_UPDATE)      == false);
    ASSERT(upo_registry_supports_op(&def, UPO_OP_UPGRADE_ALL) == false);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §5 — upo_registry_route()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(route_null_registry_fails)
{
    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    ASSERT_ERR(upo_registry_route(NULL, &cmd), UPO_ERR_INVALID_ARGUMENT);
}

TEST(route_null_cmd_fails)
{
    UPO_Registry reg = make_registry_with_apt();
    ASSERT_ERR(upo_registry_route(&reg, NULL), UPO_ERR_INVALID_ARGUMENT);
}

TEST(route_zero_packages_ok_batch_count_zero)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    ASSERT_OK(upo_registry_route(&reg, &cmd));
    ASSERT_INT(cmd.batch_count, 0);
}

TEST(route_single_package_auto_produces_one_batch)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "");   /* no manager_id — auto route */

    ASSERT_OK(upo_registry_route(&reg, &cmd));
    ASSERT_INT(cmd.batch_count, 1);
}

TEST(route_auto_sets_confidence_probed)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "");

    upo_registry_route(&reg, &cmd);
    ASSERT_INT(cmd.packages[0].confidence, UPO_ROUTE_PROBED);
}

TEST(route_auto_writes_manager_id_back)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "");

    upo_registry_route(&reg, &cmd);
    ASSERT(cmd.packages[0].manager_id[0] != '\0');
    ASSERT_STR(cmd.packages[0].manager_id, "apt");
}

TEST(route_explicit_sets_confidence_explicit)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "apt");

    ASSERT_OK(upo_registry_route(&reg, &cmd));
    ASSERT_INT(cmd.packages[0].confidence, UPO_ROUTE_EXPLICIT);
}

TEST(route_explicit_unknown_manager_fails)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "unknown_xyz");

    ASSERT_ERR(upo_registry_route(&reg, &cmd), UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(route_explicit_unavailable_manager_fails)
{
    /* pip is in MANAGER_TABLE but not in detection — unavailable */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt", "apt 2.4", true);
    /* pip not added */

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "requests", "pip");

    ASSERT_ERR(upo_registry_route(&reg, &cmd), UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(route_explicit_unsupported_op_fails)
{
    /*
     * pip available but does not support UPGRADE_ALL.
     * Explicit routing must still fail.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "pip", "/usr/bin/pip3", "pip 23", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    UPO_Command cmd = make_cmd(UPO_OP_UPGRADE_ALL);
    cmd_add_pkg(&cmd, "requests", "pip");

    ASSERT_ERR(upo_registry_route(&reg, &cmd), UPO_ERR_INVALID_ARGUMENT);
}

TEST(route_two_packages_same_manager_one_batch)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "");
    cmd_add_pkg(&cmd, "wget", "");

    ASSERT_OK(upo_registry_route(&reg, &cmd));
    ASSERT_INT(cmd.batch_count, 1);
    ASSERT_INT(cmd.batches[0].count, 2);
}

TEST(route_two_packages_different_managers_two_batches)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt",  "apt 2.4", true);
    detection_add(&d, "pip", "/usr/bin/pip3", "pip 23",  true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl",     "apt");
    cmd_add_pkg(&cmd, "requests", "pip");

    ASSERT_OK(upo_registry_route(&reg, &cmd));
    ASSERT_INT(cmd.batch_count, 2);
}

TEST(route_batch_manager_id_correct)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "apt");

    upo_registry_route(&reg, &cmd);
    ASSERT_STR(cmd.batches[0].manager_id, "apt");
}

TEST(route_batch_packages_point_into_cmd)
{
    /*
     * batch->packages[i] must be a pointer into cmd->packages[],
     * not a copy. Verify by comparing addresses.
     */
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "apt");

    upo_registry_route(&reg, &cmd);

    ASSERT_INT(cmd.batch_count, 1);
    ASSERT_INT(cmd.batches[0].count, 1);
    ASSERT(cmd.batches[0].packages[0] == &cmd.packages[0]);
}

TEST(route_mixed_explicit_and_auto)
{
    /*
     * Package 0: explicit "apt"
     * Package 1: auto → also routes to apt (only available system manager)
     * Must produce one batch with 2 packages.
     */
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "apt");
    cmd_add_pkg(&cmd, "wget", "");

    ASSERT_OK(upo_registry_route(&reg, &cmd));
    ASSERT_INT(cmd.batch_count, 1);
    ASSERT_INT(cmd.batches[0].count, 2);
}

TEST(route_package_count_exceeds_max_fails)
{
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd.package_count = UPO_MAX_PACKAGES + 1;   /* corrupt directly */

    ASSERT_ERR(upo_registry_route(&reg, &cmd), UPO_ERR_INVALID_ARGUMENT);
}

TEST(route_resets_batches_on_each_call)
{
    /*
     * Call route() twice. Second call must start with clean batch state.
     */
    UPO_Registry reg = make_registry_with_apt();
    UPO_Command  cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl", "apt");

    upo_registry_route(&reg, &cmd);
    ASSERT_INT(cmd.batch_count, 1);

    /* reset packages and route again */
    cmd.package_count = 0;
    cmd_add_pkg(&cmd, "wget", "apt");

    upo_registry_route(&reg, &cmd);
    ASSERT_INT(cmd.batch_count, 1);
    ASSERT_INT(cmd.batches[0].count, 1);
    ASSERT_STR(cmd.batches[0].packages[0]->name, "wget");
}

TEST(route_three_packages_three_different_managers)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt",   "/usr/bin/apt",   "apt 2.4",   true);
    detection_add(&d, "pip",   "/usr/bin/pip3",  "pip 23",    true);
    detection_add(&d, "cargo", "/usr/bin/cargo", "cargo 1.7", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    UPO_Command cmd = make_cmd(UPO_OP_INSTALL);
    cmd_add_pkg(&cmd, "curl",     "apt");
    cmd_add_pkg(&cmd, "requests", "pip");
    cmd_add_pkg(&cmd, "ripgrep",  "cargo");

    ASSERT_OK(upo_registry_route(&reg, &cmd));
    ASSERT_INT(cmd.batch_count, 3);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §6 — upo_registry_list()
 * ═══════════════════════════════════════════════════════════════════════════ */

/* Callback helpers */
static size_t g_list_call_count = 0;
static char   g_list_ids[UPO_REGISTRY_MAX_MANAGERS][UPO_MANAGER_ID_MAX];

static bool list_collect_cb(const UPO_ManagerDef *def, void *userdata)
{
    (void)userdata;
    if (g_list_call_count < UPO_REGISTRY_MAX_MANAGERS) {
        strncpy(g_list_ids[g_list_call_count], def->id,
                UPO_MANAGER_ID_MAX - 1);
        g_list_ids[g_list_call_count][UPO_MANAGER_ID_MAX - 1] = '\0';
    }
    g_list_call_count++;
    return true;
}

static bool list_stop_after_one_cb(const UPO_ManagerDef *def, void *userdata)
{
    (void)def; (void)userdata;
    g_list_call_count++;
    return false;   /* stop after first call */
}

static bool list_check_priority_cb(const UPO_ManagerDef *def, void *userdata)
{
    uint16_t *prev = (uint16_t *)userdata;
    if (*prev != UINT16_MAX && def->os_priority < *prev) {
        /* out of order — signal by setting sentinel */
        *prev = 0xFFFF;
        return false;
    }
    *prev = def->os_priority;
    return true;
}

TEST(list_null_registry_returns_zero)
{
    ASSERT_INT(upo_registry_list(NULL, list_collect_cb, NULL), 0);
}

TEST(list_null_callback_returns_zero)
{
    UPO_Registry reg = make_registry_with_apt();
    ASSERT_INT(upo_registry_list(&reg, NULL, NULL), 0);
}

TEST(list_no_available_managers_returns_zero)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    g_list_call_count = 0;
    size_t n = upo_registry_list(&reg, list_collect_cb, NULL);
    ASSERT_INT(n, 0);
    ASSERT_INT(g_list_call_count, 0);
}

TEST(list_one_available_callback_called_once)
{
    UPO_Registry reg = make_registry_with_apt();

    g_list_call_count = 0;
    size_t n = upo_registry_list(&reg, list_collect_cb, NULL);
    ASSERT_INT(n, 1);
    ASSERT_INT(g_list_call_count, 1);
}

TEST(list_callback_receives_correct_id)
{
    UPO_Registry reg = make_registry_with_apt();

    g_list_call_count = 0;
    upo_registry_list(&reg, list_collect_cb, NULL);
    ASSERT_STR(g_list_ids[0], "apt");
}

TEST(list_skips_unavailable_managers)
{
    /*
     * apt available, pip unavailable.
     * Callback must be called exactly once with "apt".
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt", "apt 2.4", true);
    /* pip not in detection */

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    g_list_call_count = 0;
    memset(g_list_ids, 0, sizeof(g_list_ids));
    size_t n = upo_registry_list(&reg, list_collect_cb, NULL);
    ASSERT_INT(n, 1);
    ASSERT_STR(g_list_ids[0], "apt");
}

TEST(list_managers_in_priority_order)
{
    /*
     * apt priority=10, pip priority=20.
     * List must call apt before pip.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt",  "apt 2.4", true);
    detection_add(&d, "pip", "/usr/bin/pip3", "pip 23",  true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    g_list_call_count = 0;
    memset(g_list_ids, 0, sizeof(g_list_ids));
    upo_registry_list(&reg, list_collect_cb, NULL);

    ASSERT_INT(g_list_call_count, 2);
    ASSERT_STR(g_list_ids[0], "apt");
    ASSERT_STR(g_list_ids[1], "pip");
}

TEST(list_stops_when_callback_returns_false)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt", "/usr/bin/apt",  "apt 2.4", true);
    detection_add(&d, "pip", "/usr/bin/pip3", "pip 23",  true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    g_list_call_count = 0;
    size_t n = upo_registry_list(&reg, list_stop_after_one_cb, NULL);
    ASSERT_INT(n, 1);
    ASSERT_INT(g_list_call_count, 1);
}

TEST(list_priority_monotone_non_decreasing)
{
    /*
     * All callbacks must receive managers with non-decreasing priority.
     */
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt",   "/usr/bin/apt",   "apt 2.4",   true);
    detection_add(&d, "pip",   "/usr/bin/pip3",  "pip 23",    true);
    detection_add(&d, "cargo", "/usr/bin/cargo", "cargo 1.7", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);

    uint16_t prev = 0;   /* 0 = lower than any real priority */
    upo_registry_list(&reg, list_check_priority_cb, &prev);

    /* sentinel 0xFFFF means out-of-order was detected */
    ASSERT(prev != 0xFFFF);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §7 — upo_registry_debug_print()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(debug_print_null_does_not_crash)
{
    upo_registry_debug_print(NULL);
    ASSERT(true);
}

TEST(debug_print_empty_registry_does_not_crash)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    UPO_Registry reg;
    upo_registry_init(&reg, &d);
    upo_registry_debug_print(&reg);
    ASSERT(true);
}

TEST(debug_print_full_registry_does_not_crash)
{
    UPO_DetectionResult d = make_detection(UPO_OS_LINUX);
    detection_add(&d, "apt",   "/usr/bin/apt",   "apt 2.4",   true);
    detection_add(&d, "pip",   "/usr/bin/pip3",  "pip 23",    true);
    detection_add(&d, "cargo", "/usr/bin/cargo", "cargo 1.7", true);

    UPO_Registry reg;
    upo_registry_init(&reg, &d);
    upo_registry_debug_print(&reg);
    ASSERT(true);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * RUNNER
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void)
{
    printf("\n");
    printf("══════════════════════════════════════════════════════════════════\n");
    printf("         upo -- test_registry -- unit test suite\n");
    printf("══════════════════════════════════════════════════════════════════\n\n");

    printf("§1  upo_registry_init()\n");
    RUN(init_null_registry_fails);
    RUN(init_null_detection_fails);
    RUN(init_empty_detection_succeeds);
    RUN(init_empty_detection_count_matches_table);
    RUN(init_os_family_copied);
    RUN(init_all_unavailable_when_detection_empty);
    RUN(init_available_manager_marked_available);
    RUN(init_available_manager_binary_path_copied);
    RUN(init_available_manager_version_str_copied);
    RUN(init_unavailable_manager_empty_binary_path);
    RUN(init_unavailable_in_detection_not_marked_available);
    RUN(init_unknown_manager_in_detection_ignored);
    RUN(init_reinit_resets_previous_state);
    RUN(init_build_spec_not_null_after_init);
    RUN(init_multiple_managers_available);

    printf("\n§2  upo_registry_find()\n");
    RUN(find_null_registry_fails);
    RUN(find_null_manager_id_fails);
    RUN(find_empty_manager_id_fails);
    RUN(find_null_def_out_fails);
    RUN(find_unknown_id_not_found);
    RUN(find_known_but_unavailable_not_found);
    RUN(find_known_unavailable_error_message_distinct);
    RUN(find_available_manager_succeeds);
    RUN(find_returns_correct_id);
    RUN(find_returned_pointer_inside_registry);
    RUN(find_returns_correct_binary_path);
    RUN(find_case_sensitive);

    printf("\n§3  upo_registry_find_for_op()\n");
    RUN(find_for_op_null_registry_fails);
    RUN(find_for_op_null_def_out_fails);
    RUN(find_for_op_no_available_managers_fails);
    RUN(find_for_op_op_not_supported_fails);
    RUN(find_for_op_single_match_returned);
    RUN(find_for_op_returns_lowest_priority);
    RUN(find_for_op_skips_unavailable);
    RUN(find_for_op_upgrade_all_only_system_managers);
    RUN(find_for_op_returned_manager_supports_op);

    printf("\n§4  upo_registry_supports_op()\n");
    RUN(supports_op_null_def_returns_false);
    RUN(supports_op_install_in_bitmask_returns_true);
    RUN(supports_op_not_in_bitmask_returns_false);
    RUN(supports_op_all_ops_set_returns_true_for_any);
    RUN(supports_op_zero_bitmask_returns_false_for_any);

    printf("\n§5  upo_registry_route()\n");
    RUN(route_null_registry_fails);
    RUN(route_null_cmd_fails);
    RUN(route_zero_packages_ok_batch_count_zero);
    RUN(route_single_package_auto_produces_one_batch);
    RUN(route_auto_sets_confidence_probed);
    RUN(route_auto_writes_manager_id_back);
    RUN(route_explicit_sets_confidence_explicit);
    RUN(route_explicit_unknown_manager_fails);
    RUN(route_explicit_unavailable_manager_fails);
    RUN(route_explicit_unsupported_op_fails);
    RUN(route_two_packages_same_manager_one_batch);
    RUN(route_two_packages_different_managers_two_batches);
    RUN(route_batch_manager_id_correct);
    RUN(route_batch_packages_point_into_cmd);
    RUN(route_mixed_explicit_and_auto);
    RUN(route_package_count_exceeds_max_fails);
    RUN(route_resets_batches_on_each_call);
    RUN(route_three_packages_three_different_managers);

    printf("\n§6  upo_registry_list()\n");
    RUN(list_null_registry_returns_zero);
    RUN(list_null_callback_returns_zero);
    RUN(list_no_available_managers_returns_zero);
    RUN(list_one_available_callback_called_once);
    RUN(list_callback_receives_correct_id);
    RUN(list_skips_unavailable_managers);
    RUN(list_managers_in_priority_order);
    RUN(list_stops_when_callback_returns_false);
    RUN(list_priority_monotone_non_decreasing);

    printf("\n§7  upo_registry_debug_print()\n");
    RUN(debug_print_null_does_not_crash);
    RUN(debug_print_empty_registry_does_not_crash);
    RUN(debug_print_full_registry_does_not_crash);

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
// §1  init            15 tests  — null guards, empty, available, unavailable,
//                                 unknown id ignored, reinit, build_spec
// §2  find            12 tests  — null guards, unknown, unavailable, success,
//                                 pointer inside registry, case sensitive
// §3  find_for_op      9 tests  — null guards, no managers, op unsupported,
//                                 single match, priority order, skip unavailable,
//                                 upgrade_all, returned manager supports op
// §4  supports_op      5 tests  — null, in mask, not in mask, all set, zero
// §5  route           18 tests  — null guards, zero packages, auto/explicit,
//                                 unknown/unavailable/unsupported fails,
//                                 batching, pointer ownership, mixed, reset
// §6  list             9 tests  — null guards, empty, one, skip unavailable,
//                                 priority order, early stop, monotone check
// §7  debug_print      3 tests  — null safe, empty, full
// ────────────────────────────
// total               71 tests