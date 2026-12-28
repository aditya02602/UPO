#define _POSIX_C_SOURCE 200809L

/* ═══════════════════════════════════════════════════════════════════════════
 * tests/unit/test_os_detect.c
 *
 * Tests for src/platform/unix/os_detect_unix.c
 *
 * Groups:
 *   A  upo_os_family_str         — pure logic, no I/O
 *   B  upo_os_detect             — real uname + /etc/os-release (portable)
 *   C  upo_manager_probe         — null guards
 *   D  upo_manager_probe         — real binary (/usr/bin/true), abs path check
 *   E  upo_manager_probe         — nonexistent binary
 *   F  upo_manager_probe         — wrong expected exit code
 *   G  upo_manager_probe         — version string capture (apt --version)
 *   H  upo_managers_detect       — null guard
 *   I  upo_managers_detect       — live run, portable assertions
 *   J  upo_detection_result_debug_print — null safety
 *   K  struct field NUL-termination bounds
 *   L  probe timeout
 *
 * Total: 34 tests
 * ═══════════════════════════════════════════════════════════════════════════ */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#include "platform/os_detect.h"
#include "core/error.h"

/* ═══════════════════════════════════════════════════════════════════════════
 * TEST HARNESS  (consistent with test_error.c / test_command.c pattern)
 * ═══════════════════════════════════════════════════════════════════════════ */

static int tests_run    = 0;
static int tests_passed = 0;
static int tests_failed = 0;

#define ASSERT(cond)                                                        \
    do {                                                                    \
        tests_run++;                                                        \
        if (cond) {                                                         \
            tests_passed++;                                                 \
        } else {                                                            \
            tests_failed++;                                                 \
            fprintf(stderr, "  FAIL  %s:%d  (%s)\n",                       \
                    __FILE__, __LINE__, #cond);                             \
        }                                                                   \
    } while (0)

#define ASSERT_OK(r)                                                        \
    do {                                                                    \
        tests_run++;                                                        \
        if ((r).ok) {                                                       \
            tests_passed++;                                                 \
        } else {                                                            \
            tests_failed++;                                                 \
            fprintf(stderr, "  FAIL  %s:%d  expected UPO_OK, got err=%d "  \
                    "msg=\"%s\"\n",                                         \
                    __FILE__, __LINE__,                                     \
                    (r).err.code, (r).err.message);                        \
        }                                                                   \
    } while (0)

#define ASSERT_FAIL(r)                                                      \
    do {                                                                    \
        tests_run++;                                                        \
        if (!(r).ok) {                                                      \
            tests_passed++;                                                 \
        } else {                                                            \
            tests_failed++;                                                 \
            fprintf(stderr, "  FAIL  %s:%d  expected UPO_FAIL, got OK\n",  \
                    __FILE__, __LINE__);                                    \
        }                                                                   \
    } while (0)

#define ASSERT_ERR(r, code)                                                 \
    do {                                                                    \
        tests_run++;                                                        \
        if (!(r).ok && (r).err.code == (code)) {                           \
            tests_passed++;                                                 \
        } else {                                                            \
            tests_failed++;                                                 \
            fprintf(stderr, "  FAIL  %s:%d  expected err=%d got err=%d\n", \
                    __FILE__, __LINE__, (code), (r).err.code);              \
        }                                                                   \
    } while (0)

#define TEST(name)   static void test_##name(void)
#define RUN(name)    do { printf("  " #name "\n"); test_##name(); } while(0)

/* ═══════════════════════════════════════════════════════════════════════════
 * HELPER — build a minimal UPO_ManagerProbe for a named binary
 * ═══════════════════════════════════════════════════════════════════════════ */

static UPO_ManagerProbe make_probe(const char *manager_id,
                                   const char *binary_name,
                                   const char *version_flag,
                                   int         expected_exit,
                                   uint32_t    timeout_ms)
{
    UPO_ManagerProbe p;
    memset(&p, 0, sizeof(p));
    strncpy(p.manager_id,   manager_id,   sizeof(p.manager_id)   - 1);
    p.manager_id  [sizeof(p.manager_id)   - 1] = '\0';
    strncpy(p.binary_name,  binary_name,  sizeof(p.binary_name)  - 1);
    p.binary_name [sizeof(p.binary_name)  - 1] = '\0';
    strncpy(p.version_flag, version_flag, sizeof(p.version_flag) - 1);
    p.version_flag[sizeof(p.version_flag) - 1] = '\0';
    p.expected_exit_code = expected_exit;
    p.probe_timeout_ms   = timeout_ms;
    p.applicable_os      = UPO_OS_ALL;
    return p;
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP A — upo_os_family_str
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(A1_family_str_linux) {
    ASSERT(strcmp(upo_os_family_str(UPO_OS_LINUX), "linux") == 0);
}

TEST(A2_family_str_macos) {
    ASSERT(strcmp(upo_os_family_str(UPO_OS_MACOS), "macos") == 0);
}

TEST(A3_family_str_windows) {
    ASSERT(strcmp(upo_os_family_str(UPO_OS_WINDOWS), "windows") == 0);
}

TEST(A4_family_str_bsd) {
    ASSERT(strcmp(upo_os_family_str(UPO_OS_BSD), "bsd") == 0);
}

TEST(A5_family_str_unknown) {
    ASSERT(strcmp(upo_os_family_str(UPO_OS_UNKNOWN), "unknown") == 0);
}

TEST(A6_family_str_out_of_range_never_null) {
    /*
     * Cast an out-of-range value.  The function must return a non-NULL
     * string — the default: branch covers this.
     */
    const char *s = upo_os_family_str((UPO_OsFamily)99);
    ASSERT(s != NULL);
    ASSERT(strcmp(s, "unknown") == 0);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP B — upo_os_detect
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(B1_os_detect_null_arg) {
    UPO_Result r = upo_os_detect(NULL);
    ASSERT_FAIL(r);
    ASSERT(r.err.code == UPO_ERR_INVALID_ARGUMENT);
}

TEST(B2_os_detect_succeeds) {
    UPO_OsInfo info;
    memset(&info, 0, sizeof(info));
    UPO_Result r = upo_os_detect(&info);
    ASSERT_OK(r);
}

TEST(B3_os_detect_family_is_linux) {
    UPO_OsInfo info;
    memset(&info, 0, sizeof(info));
    upo_os_detect(&info);
    /* This test runs on Ubuntu — family must be Linux */
    ASSERT(info.family == UPO_OS_LINUX);
}

TEST(B4_os_detect_distro_non_empty) {
    UPO_OsInfo info;
    memset(&info, 0, sizeof(info));
    upo_os_detect(&info);
    ASSERT(info.distro[0] != '\0');
}

TEST(B5_os_detect_version_non_empty) {
    UPO_OsInfo info;
    memset(&info, 0, sizeof(info));
    upo_os_detect(&info);
    ASSERT(info.version[0] != '\0');
}

TEST(B6_os_detect_distro_no_embedded_newline) {
    /*
     * Whatever distro this runs on, the distro string must not contain
     * a newline — that would mean strip_quotes_inplace() failed to clean
     * the value read from /etc/os-release.
     */
    UPO_OsInfo info;
    memset(&info, 0, sizeof(info));
    upo_os_detect(&info);
    ASSERT(strchr(info.distro, '\n') == NULL);
    ASSERT(strchr(info.distro, '\r') == NULL);
}

TEST(B7_os_detect_version_no_embedded_newline) {
    /*
     * Same guarantee for the version string — no raw newlines from fgets.
     */
    UPO_OsInfo info;
    memset(&info, 0, sizeof(info));
    upo_os_detect(&info);
    ASSERT(strchr(info.version, '\n') == NULL);
    ASSERT(strchr(info.version, '\r') == NULL);
}

TEST(B8_os_detect_distro_no_surrounding_quotes) {
    /*
     * /etc/os-release values are quoted: NAME="Ubuntu"
     * After parsing, quotes must be stripped — distro must not start or
     * end with a double-quote character.
     */
    UPO_OsInfo info;
    memset(&info, 0, sizeof(info));
    upo_os_detect(&info);
    size_t len = strlen(info.distro);
    ASSERT(len == 0 || info.distro[0]     != '"');
    ASSERT(len == 0 || info.distro[len-1] != '"');
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP C — upo_manager_probe null guards
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(C1_probe_null_probe_arg) {
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    UPO_Result r = upo_manager_probe(NULL, &dm);
    ASSERT_FAIL(r);
    ASSERT(r.err.code == UPO_ERR_INVALID_ARGUMENT);
}

TEST(C2_probe_null_result_arg) {
    UPO_ManagerProbe p = make_probe("apt", "apt", "--version", 0, 3000);
    UPO_Result r = upo_manager_probe(&p, NULL);
    ASSERT_FAIL(r);
    ASSERT(r.err.code == UPO_ERR_INVALID_ARGUMENT);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP D — upo_manager_probe with real binary (/usr/bin/true)
 *
 * /usr/bin/true exits 0 unconditionally — perfect controllable probe target.
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(D1_probe_true_available) {
    /*
     * /usr/bin/true exits 0 with no arguments — POSIX-safe.
     * Using "" as the version flag means argv = {"true", "", NULL}
     * which is harmless: true ignores all arguments.
     */
    UPO_ManagerProbe p = make_probe("test-true", "true", "", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    UPO_Result r = upo_manager_probe(&p, &dm);
    ASSERT_OK(r);
    ASSERT(dm.available == true);
}

TEST(D2_probe_true_binary_path_non_empty) {
    UPO_ManagerProbe p = make_probe("test-true", "true", "", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    upo_manager_probe(&p, &dm);
    ASSERT(dm.binary_path[0] != '\0');
}

TEST(D3_probe_manager_id_copied) {
    UPO_ManagerProbe p = make_probe("my-manager", "true", "", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    upo_manager_probe(&p, &dm);
    ASSERT(strcmp(dm.manager_id, "my-manager") == 0);
}

TEST(D4_probe_binary_path_is_absolute) {
    /*
     * upo_path_resolve_binary() returns an absolute path.
     * binary_path must start with '/' on all Unix systems.
     */
    UPO_ManagerProbe p = make_probe("test-true", "true", "", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    upo_manager_probe(&p, &dm);
    ASSERT(dm.available == true);
    ASSERT(dm.binary_path[0] == '/');
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP E — upo_manager_probe nonexistent binary
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(E1_probe_nonexistent_binary_ok_not_available) {
    UPO_ManagerProbe p = make_probe("ghost", "upo_no_such_binary_xyz",
                                    "--version", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    UPO_Result r = upo_manager_probe(&p, &dm);
    /*
     * Missing binary is NOT an infrastructure error — must return UPO_OK
     * with available == false.
     */
    ASSERT_OK(r);
    ASSERT(dm.available == false);
}

TEST(E2_probe_nonexistent_manager_id_still_set) {
    UPO_ManagerProbe p = make_probe("ghost", "upo_no_such_binary_xyz",
                                    "--version", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    upo_manager_probe(&p, &dm);
    ASSERT(strcmp(dm.manager_id, "ghost") == 0);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP F — upo_manager_probe wrong expected exit code
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(F1_probe_true_wrong_expected_exit) {
    /*
     * /usr/bin/true exits 0, but we tell the probe to expect 99.
     * available must be false — exit code mismatch.
     * No version flag needed: true ignores all args.
     */
    UPO_ManagerProbe p = make_probe("test-true", "true", "", 99, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    UPO_Result r = upo_manager_probe(&p, &dm);
    ASSERT_OK(r);
    ASSERT(dm.available == false);
}

TEST(F2_probe_false_exits_1_not_available) {
    /*
     * /usr/bin/false exits 1. Expecting 0 → available must be false.
     */
    UPO_ManagerProbe p = make_probe("test-false", "false", "--version", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    UPO_Result r = upo_manager_probe(&p, &dm);
    ASSERT_OK(r);
    ASSERT(dm.available == false);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP G — upo_manager_probe version string capture
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(G1_probe_echo_version_str_captured) {
    /*
     * Strategy: use /usr/bin/apt --version.
     * apt is guaranteed on Ubuntu and exits 0, printing a version line.
     * We check that version_str is non-empty.
     */
    UPO_ManagerProbe p = make_probe("apt", "apt", "--version", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    UPO_Result r = upo_manager_probe(&p, &dm);
    ASSERT_OK(r);
    ASSERT(dm.available == true);
    ASSERT(dm.version_str[0] != '\0');
}

TEST(G2_probe_version_str_nul_terminated) {
    UPO_ManagerProbe p = make_probe("apt", "apt", "--version", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    upo_manager_probe(&p, &dm);
    /* last byte of version_str must always be NUL */
    ASSERT(dm.version_str[UPO_MAX_VERSION_LEN - 1] == '\0');
}

TEST(G3_probe_version_str_contains_apt) {
    /*
     * apt --version prints something like "apt 2.4.11 ..."
     * version_str first line should contain "apt".
     */
    UPO_ManagerProbe p = make_probe("apt", "apt", "--version", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    upo_manager_probe(&p, &dm);
    ASSERT(dm.available == true);
    ASSERT(strstr(dm.version_str, "apt") != NULL);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP H — upo_managers_detect null guard
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(H1_managers_detect_null_arg) {
    UPO_Result r = upo_managers_detect(NULL);
    ASSERT_FAIL(r);
    ASSERT(r.err.code == UPO_ERR_INVALID_ARGUMENT);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP I — upo_managers_detect live run on Ubuntu
 * ═══════════════════════════════════════════════════════════════════════════ */

/*
 * Run detection once and reuse the result across all I-group tests
 * to avoid spawning 7+ probes redundantly.
 */
static UPO_DetectionResult g_detect_result;
static bool                g_detect_done = false;

static const UPO_DetectionResult *get_detection(void) {
    if (!g_detect_done) {
        memset(&g_detect_result, 0, sizeof(g_detect_result));
        upo_managers_detect(&g_detect_result);
        g_detect_done = true;
    }
    return &g_detect_result;
}

TEST(I1_managers_detect_returns_ok) {
    UPO_DetectionResult result;
    memset(&result, 0, sizeof(result));
    UPO_Result r = upo_managers_detect(&result);
    ASSERT_OK(r);
}

TEST(I2_managers_detect_count_positive) {
    const UPO_DetectionResult *r = get_detection();
    /* Ubuntu always has at least apt — count must be > 0 */
    ASSERT(r->manager_count > 0);
}

TEST(I3_managers_detect_os_family_linux) {
    const UPO_DetectionResult *r = get_detection();
    ASSERT(r->os.family == UPO_OS_LINUX);
}

TEST(I4_managers_detect_os_distro_non_empty) {
    const UPO_DetectionResult *r = get_detection();
    ASSERT(r->os.distro[0] != '\0');
}

TEST(I5_managers_detect_os_version_non_empty) {
    const UPO_DetectionResult *r = get_detection();
    ASSERT(r->os.version[0] != '\0');
}

TEST(I6_available_managers_have_binary_path) {
    const UPO_DetectionResult *r = get_detection();
    bool all_ok = true;
    for (size_t i = 0; i < r->manager_count; i++) {
        if (r->managers[i].available && r->managers[i].binary_path[0] == '\0') {
            fprintf(stderr,
                    "    manager[%zu] id=%s: available=true but binary_path empty\n",
                    i, r->managers[i].manager_id);
            all_ok = false;
        }
    }
    ASSERT(all_ok);
}

TEST(I7_all_managers_have_non_empty_id) {
    const UPO_DetectionResult *r = get_detection();
    bool all_ok = true;
    for (size_t i = 0; i < r->manager_count; i++) {
        if (r->managers[i].manager_id[0] == '\0') {
            fprintf(stderr, "    manager[%zu]: empty manager_id\n", i);
            all_ok = false;
        }
    }
    ASSERT(all_ok);
}

TEST(I8_available_managers_have_version_str) {
    const UPO_DetectionResult *r = get_detection();
    bool all_ok = true;
    for (size_t i = 0; i < r->manager_count; i++) {
        if (r->managers[i].available && r->managers[i].version_str[0] == '\0') {
            fprintf(stderr,
                    "    manager[%zu] id=%s: available=true but version_str empty\n",
                    i, r->managers[i].manager_id);
            all_ok = false;
        }
    }
    ASSERT(all_ok);
}

TEST(I9_at_least_one_manager_available) {
    const UPO_DetectionResult *r = get_detection();
    bool found_available = false;
    for (size_t i = 0; i < r->manager_count; i++) {
        if (r->managers[i].available) {
            found_available = true;
            break;
        }
    }
    /*
     * On any real Unix system at least one manager from the probe table
     * must be present (apt, dnf, pacman, pip3, npm, cargo, brew...).
     * This does NOT hard-code which manager — portable across all distros.
     */
    ASSERT(found_available);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP L — probe timeout
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(L1_probe_timeout_marks_unavailable) {
    /*
     * sleep 5 will still be running after our 200ms timeout.
     * The probe must return UPO_OK with available=false — timeout is not
     * a UPO infrastructure error, it just means the manager didn't respond.
     *
     * We expect exit code 0, but the process will be killed before it
     * exits, so available must be false.
     */
    UPO_ManagerProbe p = make_probe("test-sleep", "sleep", "5", 0, 200);
    UPO_DetectedManager dm;
    memset(&dm, 0, sizeof(dm));
    UPO_Result r = upo_manager_probe(&p, &dm);
    ASSERT_OK(r);
    ASSERT(dm.available == false);
}

TEST(J1_debug_print_null_no_crash) {
    /*
     * Must not crash.  No output assertion — just confirm it returns.
     * The function is void; we just call it and reach the ASSERT.
     */
    upo_detection_result_debug_print(NULL);
    ASSERT(true);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * GROUP K — NUL-termination and field bounds
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(K1_manager_id_nul_terminated) {
    /*
     * Fill manager_id with 31 non-NUL chars (max is UPO_MAX_MANAGER_ID_LEN=32
     * including NUL). The implementation must hard-terminate at [size-1].
     */
    char long_id[UPO_MAX_MANAGER_ID_LEN];
    memset(long_id, 'x', sizeof(long_id) - 1);
    long_id[sizeof(long_id) - 1] = '\0';

    UPO_ManagerProbe p = make_probe(long_id, "true", "--version", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0xFF, sizeof(dm));  /* poison — detect any unwritten bytes   */
    upo_manager_probe(&p, &dm);

    ASSERT(dm.manager_id[UPO_MAX_MANAGER_ID_LEN - 1] == '\0');
}

TEST(K2_binary_path_nul_terminated) {
    UPO_ManagerProbe p = make_probe("apt", "apt", "--version", 0, 3000);
    UPO_DetectedManager dm;
    memset(&dm, 0xFF, sizeof(dm));  /* poison */
    upo_manager_probe(&p, &dm);

    ASSERT(dm.binary_path[UPO_MAX_BINARY_PATH_LEN - 1] == '\0');
}

TEST(K3_version_str_nul_terminated_after_detect) {
    const UPO_DetectionResult *r = get_detection();
    bool all_ok = true;
    for (size_t i = 0; i < r->manager_count; i++) {
        if (r->managers[i].version_str[UPO_MAX_VERSION_LEN - 1] != '\0') {
            fprintf(stderr,
                    "    manager[%zu] id=%s: version_str not NUL-terminated\n",
                    i, r->managers[i].manager_id);
            all_ok = false;
        }
    }
    ASSERT(all_ok);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * MAIN
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void) {
    printf("═══════════════════════════════════════════════════════\n");
    printf(" test_os_detect\n");
    printf("═══════════════════════════════════════════════════════\n");

    printf("\n[A] upo_os_family_str\n");
    RUN(A1_family_str_linux);
    RUN(A2_family_str_macos);
    RUN(A3_family_str_windows);
    RUN(A4_family_str_bsd);
    RUN(A5_family_str_unknown);
    RUN(A6_family_str_out_of_range_never_null);

    printf("\n[B] upo_os_detect\n");
    RUN(B1_os_detect_null_arg);
    RUN(B2_os_detect_succeeds);
    RUN(B3_os_detect_family_is_linux);
    RUN(B4_os_detect_distro_non_empty);
    RUN(B5_os_detect_version_non_empty);
    RUN(B6_os_detect_distro_no_embedded_newline);
    RUN(B7_os_detect_version_no_embedded_newline);
    RUN(B8_os_detect_distro_no_surrounding_quotes);

    printf("\n[C] upo_manager_probe — null guards\n");
    RUN(C1_probe_null_probe_arg);
    RUN(C2_probe_null_result_arg);

    printf("\n[D] upo_manager_probe — real binary\n");
    RUN(D1_probe_true_available);
    RUN(D2_probe_true_binary_path_non_empty);
    RUN(D3_probe_manager_id_copied);
    RUN(D4_probe_binary_path_is_absolute);

    printf("\n[E] upo_manager_probe — nonexistent binary\n");
    RUN(E1_probe_nonexistent_binary_ok_not_available);
    RUN(E2_probe_nonexistent_manager_id_still_set);

    printf("\n[F] upo_manager_probe — wrong exit code\n");
    RUN(F1_probe_true_wrong_expected_exit);
    RUN(F2_probe_false_exits_1_not_available);

    printf("\n[G] upo_manager_probe — version string capture\n");
    RUN(G1_probe_echo_version_str_captured);
    RUN(G2_probe_version_str_nul_terminated);
    RUN(G3_probe_version_str_contains_apt);

    printf("\n[H] upo_managers_detect — null guard\n");
    RUN(H1_managers_detect_null_arg);

    printf("\n[I] upo_managers_detect — live run (portable)\n");
    RUN(I1_managers_detect_returns_ok);
    RUN(I2_managers_detect_count_positive);
    RUN(I3_managers_detect_os_family_linux);
    RUN(I4_managers_detect_os_distro_non_empty);
    RUN(I5_managers_detect_os_version_non_empty);
    RUN(I6_available_managers_have_binary_path);
    RUN(I7_all_managers_have_non_empty_id);
    RUN(I8_available_managers_have_version_str);
    RUN(I9_at_least_one_manager_available);

    printf("\n[J] upo_detection_result_debug_print\n");
    RUN(J1_debug_print_null_no_crash);

    printf("\n[K] NUL-termination bounds\n");
    RUN(K1_manager_id_nul_terminated);
    RUN(K2_binary_path_nul_terminated);
    RUN(K3_version_str_nul_terminated_after_detect);

    printf("\n[L] probe timeout\n");
    RUN(L1_probe_timeout_marks_unavailable);

    printf("\n═══════════════════════════════════════════════════════\n");
    printf(" Results: %d/%d passed", tests_passed, tests_run);
    if (tests_failed > 0)
        printf("  (%d FAILED)", tests_failed);
    printf("\n═══════════════════════════════════════════════════════\n");

    return (tests_failed == 0) ? 0 : 1;
}