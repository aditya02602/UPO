/*
 * upo — Universal Package Orchestrator
 *
 * file    : tests/unit/test_path.c
 * purpose : Unit tests for src/platform/unix/path_unix.c
 * depends : platform/path.h, core/error.h
 *
 * Test sections:
 *   §1  upo_path_parse()
 *   §2  upo_path_is_executable()
 *   §3  upo_path_find_binary()
 *   §4  upo_path_resolve_binary()
 *   §5  upo_path_list_debug_print()
 */

#define _POSIX_C_SOURCE 200809L
#include <limits.h>
#include "platform/path.h"
#include "core/error.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <errno.h>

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

#define ASSERT_STR(got, want)  do {                                     \
    if (strcmp((got), (want)) != 0) {                                   \
        printf("FAIL\n");                                               \
        fprintf(stderr,                                                 \
                "  [FAIL] %s\n"                                         \
                "         expected \"%s\"\n"                            \
                "         got     \"%s\"\n"                             \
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
 * tmp_make — create a unique temp file using mkstemp().
 * Returns fd — caller must close() and unlink() when done.
 */
static int tmp_make(char *buf, size_t len)
{
    snprintf(buf, len, "/tmp/upo_path_test_XXXXXX");
    return mkstemp(buf);
}

/*
 * tmp_make_dir — create a unique temp directory using mkdtemp().
 * Returns 0 on success, -1 on failure.
 */
static int tmp_make_dir(char *buf, size_t len)
{
    snprintf(buf, len, "/tmp/upo_path_dir_XXXXXX");
    return mkdtemp(buf) ? 0 : -1;
}

/*
 * make_executable — create a file at path and chmod +x it.
 * Returns true on success.
 */
static bool make_executable(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0755);
    if (fd < 0) return false;

    /* write a minimal valid shell script */
    if (write(fd, "#!/bin/sh\nexit 0\n", 17) != 17) {
        close(fd);
        return false;
    }

    close(fd);
    return chmod(path, 0755) == 0;
}

/*
 * make_nonexecutable — create a file at path with no execute bit.
 */
static bool make_nonexecutable(const char *path)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return false;
    close(fd);
    return chmod(path, 0644) == 0;
}

/*
 * suppress_stderr / restore_stderr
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
 * §1 — upo_path_parse()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(parse_null_list_out_fails)
{
    ASSERT_ERR(upo_path_parse("/usr/bin", NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(parse_null_path_env_returns_empty)
{
    UPO_PathList list;
    ASSERT_OK(upo_path_parse(NULL, &list));
    ASSERT_INT(list.count, 0);
}

TEST(parse_empty_string_returns_empty)
{
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("", &list));
    ASSERT_INT(list.count, 0);
}

TEST(parse_single_entry)
{
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("/usr/bin", &list));
    ASSERT_INT(list.count, 1);
    ASSERT_STR(list.dirs[0], "/usr/bin");
}

TEST(parse_two_entries)
{
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("/usr/bin:/bin", &list));
    ASSERT_INT(list.count, 2);
    ASSERT_STR(list.dirs[0], "/usr/bin");
    ASSERT_STR(list.dirs[1], "/bin");
}

TEST(parse_three_entries)
{
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("/usr/bin:/usr/local/bin:/bin", &list));
    ASSERT_INT(list.count, 3);
    ASSERT_STR(list.dirs[0], "/usr/bin");
    ASSERT_STR(list.dirs[1], "/usr/local/bin");
    ASSERT_STR(list.dirs[2], "/bin");
}

TEST(parse_preserves_order)
{
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("/a:/b:/c:/d", &list));
    ASSERT_INT(list.count, 4);
    ASSERT_STR(list.dirs[0], "/a");
    ASSERT_STR(list.dirs[1], "/b");
    ASSERT_STR(list.dirs[2], "/c");
    ASSERT_STR(list.dirs[3], "/d");
}

TEST(parse_empty_component_inserts_dot)
{
    /*
     * POSIX: empty component in PATH means current directory ".".
     * "/usr/bin::/bin" → ["/usr/bin", ".", "/bin"]
     */
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("/usr/bin::/bin", &list));
    ASSERT_INT(list.count, 3);
    ASSERT_STR(list.dirs[0], "/usr/bin");
    ASSERT_STR(list.dirs[1], ".");
    ASSERT_STR(list.dirs[2], "/bin");
}

TEST(parse_leading_colon_inserts_dot)
{
    /*
     * ":/bin" → [".", "/bin"]
     */
    UPO_PathList list;
    ASSERT_OK(upo_path_parse(":/bin", &list));
    ASSERT_INT(list.count, 2);
    ASSERT_STR(list.dirs[0], ".");
    ASSERT_STR(list.dirs[1], "/bin");
}

TEST(parse_trailing_colon_inserts_dot)
{
    /*
     * "/bin:" → ["/bin", "."]
     */
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("/bin:", &list));
    ASSERT_INT(list.count, 2);
    ASSERT_STR(list.dirs[0], "/bin");
    ASSERT_STR(list.dirs[1], ".");
}

TEST(parse_multiple_consecutive_colons)
{
    /*
     * "/a:::/b" → ["/a", ".", ".", "/b"]
     */
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("/a:::/b", &list));
    ASSERT_INT(list.count, 4);
    ASSERT_STR(list.dirs[0], "/a");
    ASSERT_STR(list.dirs[1], ".");
    ASSERT_STR(list.dirs[2], ".");
    ASSERT_STR(list.dirs[3], "/b");
}

TEST(parse_duplicates_kept)
{
    /*
     * Duplicate directories are kept — dedup is caller's responsibility.
     */
    UPO_PathList list;
    ASSERT_OK(upo_path_parse("/usr/bin:/usr/bin", &list));
    ASSERT_INT(list.count, 2);
    ASSERT_STR(list.dirs[0], "/usr/bin");
    ASSERT_STR(list.dirs[1], "/usr/bin");
}

TEST(parse_single_colon_only)
{
    /*
     * ":" → [".", "."]
     */
    UPO_PathList list;
    ASSERT_OK(upo_path_parse(":", &list));
    ASSERT_INT(list.count, 2);
    ASSERT_STR(list.dirs[0], ".");
    ASSERT_STR(list.dirs[1], ".");
}

TEST(parse_real_path_env)
{
    /*
     * Parse the actual PATH from the environment.
     * Must succeed and produce at least one entry on any Unix system.
     */
    const char *path_env = getenv("PATH");
    if (!path_env) return;   /* skip if no PATH set */

    UPO_PathList list;
    ASSERT_OK(upo_path_parse(path_env, &list));
    ASSERT(list.count > 0);
}

TEST(parse_zeroes_list_before_filling)
{
    /*
     * Verify parse zeroes out the list first — no stale data.
     */
    UPO_PathList list;
    memset(&list, 0xFF, sizeof(list));   /* poison */

    ASSERT_OK(upo_path_parse("/usr/bin", &list));
    ASSERT_INT(list.count, 1);
    ASSERT_STR(list.dirs[0], "/usr/bin");
    /* second slot must be clean */
    ASSERT(list.dirs[1][0] == '\0');
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §2 — upo_path_is_executable()
 * ═══════════════════════════════════════════════════════════════════════════ */
TEST(is_executable_fifo_returns_false)
{
    char path[PATH_MAX];

    snprintf(path, sizeof(path),
             "/tmp/upo_fifo_test_%d", getpid());

    mkfifo(path, 0644);

    ASSERT(upo_path_is_executable(path) == false);

    unlink(path);
}
TEST(is_executable_null_returns_false)
{
    ASSERT(upo_path_is_executable(NULL) == false);
}

TEST(is_executable_empty_string_returns_false)
{
    ASSERT(upo_path_is_executable("") == false);
}

TEST(is_executable_nonexistent_path_returns_false)
{
    ASSERT(upo_path_is_executable("/nonexistent/upo_test_binary") == false);
}

TEST(is_executable_directory_returns_false)
{
    /*
     * A directory is not a regular file — must return false
     * even though you can "execute" cd into it.
     */
    ASSERT(upo_path_is_executable("/tmp") == false);
}

TEST(is_executable_regular_file_with_exec_bit)
{
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    make_executable(path);

    ASSERT(upo_path_is_executable(path) == true);

    unlink(path);
}

TEST(is_executable_regular_file_without_exec_bit)
{
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    make_nonexecutable(path);

    ASSERT(upo_path_is_executable(path) == false);

    unlink(path);
}

TEST(is_executable_known_system_binary)
{
    /*
     * /bin/sh must always be executable on any Unix system.
     */
    ASSERT(upo_path_is_executable("/bin/sh") == true);
}

TEST(is_executable_after_chmod_remove)
{
    /*
     * Create executable, verify true.
     * Remove execute bit, verify false.
     */
    char path[256];
    int fd = tmp_make(path, sizeof(path));
    if (fd >= 0) close(fd);

    make_executable(path);
    ASSERT(upo_path_is_executable(path) == true);

    chmod(path, 0644);
    ASSERT(upo_path_is_executable(path) == false);

    unlink(path);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §3 — upo_path_find_binary()
 * ═══════════════════════════════════════════════════════════════════════════ */
TEST(find_binary_skips_path_entry_that_is_file)
{
    char file_path[PATH_MAX];
    char dir[PATH_MAX];
    char bin[PATH_MAX];

    tmp_make(file_path, sizeof(file_path));
    make_nonexecutable(file_path);

    tmp_make_dir(dir, sizeof(dir));

    snprintf(bin, sizeof(bin),
             "%s/upo_file_skip_bin", dir);

    make_executable(bin);

    char path_env[PATH_MAX * 2];

    snprintf(path_env, sizeof(path_env),
             "%s:%s", file_path, dir);

    UPO_PathList list;
    UPO_ResolvedBinary res;

    upo_path_parse(path_env, &list);

    ASSERT_OK(
        upo_path_find_binary("upo_file_skip_bin",
                             &list,
                             &res)
    );

    ASSERT(strstr(res.path, dir) != NULL);

    unlink(file_path);
    unlink(bin);
    rmdir(dir);
}
TEST(find_binary_null_name_fails)
{
    UPO_PathList      list;
    UPO_ResolvedBinary res;
    upo_path_parse("/usr/bin", &list);
    ASSERT_ERR(upo_path_find_binary(NULL, &list, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_binary_null_list_fails)
{
    UPO_ResolvedBinary res;
    ASSERT_ERR(upo_path_find_binary("sh", NULL, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_binary_null_resolved_out_fails)
{
    UPO_PathList list;
    upo_path_parse("/usr/bin", &list);
    ASSERT_ERR(upo_path_find_binary("sh", &list, NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_binary_empty_name_fails)
{
    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse("/usr/bin", &list);
    ASSERT_ERR(upo_path_find_binary("", &list, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_binary_name_with_slash_fails)
{
    /*
     * Names containing '/' are rejected — they are paths, not names.
     */
    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse("/usr/bin", &list);
    ASSERT_ERR(upo_path_find_binary("usr/bin/sh", &list, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_binary_name_with_newline_fails)
{
    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse("/usr/bin", &list);
    ASSERT_ERR(upo_path_find_binary("sh\n", &list, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_binary_empty_list_not_found)
{
    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse("", &list);   /* empty list */
    ASSERT_ERR(upo_path_find_binary("sh", &list, &res),
               UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(find_binary_not_in_list_not_found)
{
    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse("/tmp", &list);   /* /tmp has no sh */
    ASSERT_ERR(upo_path_find_binary("upo_nonexistent_binary_xyz",
                                     &list, &res),
               UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(find_binary_found_in_list)
{
    /*
     * Create a temp dir with a fake executable named "upo_fake_bin".
     * Parse it as PATH — find_binary must find it.
     */
    char dir[256], bin[512];
    tmp_make_dir(dir, sizeof(dir));
    snprintf(bin, sizeof(bin), "%s/upo_fake_bin", dir);
    make_executable(bin);

    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse(dir, &list);

    ASSERT_OK(upo_path_find_binary("upo_fake_bin", &list, &res));
    ASSERT(res.executable == true);
    ASSERT(strstr(res.path, "upo_fake_bin") != NULL);

    unlink(bin);
    rmdir(dir);
}

TEST(find_binary_path_is_absolute)
{
    /*
     * Resolved path must always be absolute — never bare name.
     */
    char dir[256], bin[512];
    tmp_make_dir(dir, sizeof(dir));
    snprintf(bin, sizeof(bin), "%s/upo_fake_bin2", dir);
    make_executable(bin);

    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse(dir, &list);

    ASSERT_OK(upo_path_find_binary("upo_fake_bin2", &list, &res));
    ASSERT(res.path[0] == '/');   /* must start with '/' */

    unlink(bin);
    rmdir(dir);
}

TEST(find_binary_returns_first_match)
{
    /*
     * Two directories both contain the binary.
     * Must return the first one (search order preserved).
     */
    char dir1[256], dir2[256];
    char bin1[512], bin2[512];

    tmp_make_dir(dir1, sizeof(dir1));
    tmp_make_dir(dir2, sizeof(dir2));

    snprintf(bin1, sizeof(bin1), "%s/upo_multi_bin", dir1);
    snprintf(bin2, sizeof(bin2), "%s/upo_multi_bin", dir2);

    make_executable(bin1);
    make_executable(bin2);

    char path_env[1024];
    snprintf(path_env, sizeof(path_env), "%s:%s", dir1, dir2);

    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse(path_env, &list);

    ASSERT_OK(upo_path_find_binary("upo_multi_bin", &list, &res));

    /* must resolve to dir1, not dir2 */
    ASSERT(strstr(res.path, dir1) != NULL);

    unlink(bin1);
    unlink(bin2);
    rmdir(dir1);
    rmdir(dir2);
}

TEST(find_binary_skips_nonexecutable)
{
    /*
     * dir1 has non-executable file, dir2 has executable.
     * Must skip dir1 and find it in dir2.
     */
    char dir1[256], dir2[256];
    char bin1[512], bin2[512];

    tmp_make_dir(dir1, sizeof(dir1));
    tmp_make_dir(dir2, sizeof(dir2));

    snprintf(bin1, sizeof(bin1), "%s/upo_skip_bin", dir1);
    snprintf(bin2, sizeof(bin2), "%s/upo_skip_bin", dir2);

    make_nonexecutable(bin1);   /* not executable */
    make_executable(bin2);      /* executable */

    char path_env[1024];
    snprintf(path_env, sizeof(path_env), "%s:%s", dir1, dir2);

    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse(path_env, &list);

    ASSERT_OK(upo_path_find_binary("upo_skip_bin", &list, &res));
    ASSERT(strstr(res.path, dir2) != NULL);

    unlink(bin1);
    unlink(bin2);
    rmdir(dir1);
    rmdir(dir2);
}

TEST(find_binary_skips_nonexistent_dirs)
{
    /*
     * PATH contains a nonexistent directory then a valid one.
     * Must skip the bad entry and find the binary in the valid one.
     */
    char dir[256], bin[512];
    tmp_make_dir(dir, sizeof(dir));
    snprintf(bin, sizeof(bin), "%s/upo_skip2_bin", dir);
    make_executable(bin);

    char path_env[1024];
    snprintf(path_env, sizeof(path_env),
             "/nonexistent_upo_dir_xyz:%s", dir);

    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse(path_env, &list);

    ASSERT_OK(upo_path_find_binary("upo_skip2_bin", &list, &res));
    ASSERT(strstr(res.path, dir) != NULL);

    unlink(bin);
    rmdir(dir);
}

TEST(find_binary_clangpp_style_name_accepted)
{
    /*
     * Names like "clang++" contain '+' which is a valid Unix filename char.
     * Must not be rejected by validation.
     * We test validation only — no actual clang++ needed.
     */
    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse("/tmp", &list);

    /* Will return NOT_FOUND (no clang++ in /tmp) but not INVALID_ARGUMENT */
    UPO_Result r = upo_path_find_binary("clang++", &list, &res);
    ASSERT(r.err.code != UPO_ERR_INVALID_ARGUMENT);
}

TEST(find_binary_dotted_name_accepted)
{
    /*
     * Names like "python3.11" contain '.' — must be accepted.
     */
    UPO_PathList       list;
    UPO_ResolvedBinary res;
    upo_path_parse("/tmp", &list);

    UPO_Result r = upo_path_find_binary("python3.11", &list, &res);
    ASSERT(r.err.code != UPO_ERR_INVALID_ARGUMENT);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §4 — upo_path_resolve_binary()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(resolve_binary_null_name_fails)
{
    UPO_ResolvedBinary res;
    ASSERT_ERR(upo_path_resolve_binary(NULL, &res),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(resolve_binary_null_resolved_out_fails)
{
    ASSERT_ERR(upo_path_resolve_binary("sh", NULL),
               UPO_ERR_INVALID_ARGUMENT);
}

TEST(resolve_binary_finds_sh)
{
    /*
     * /bin/sh must be findable on any Unix system.
     */
    UPO_ResolvedBinary res;
    ASSERT_OK(upo_path_resolve_binary("sh", &res));
    ASSERT(res.executable == true);
    ASSERT(res.path[0]    == '/');
    ASSERT(strstr(res.path, "sh") != NULL);
}

TEST(resolve_binary_nonexistent_not_found)
{
    UPO_ResolvedBinary res;
    ASSERT_ERR(upo_path_resolve_binary("upo_nonexistent_xyz_binary", &res),
               UPO_ERR_MANAGER_NOT_FOUND);
}

TEST(resolve_binary_result_path_is_absolute)
{
    UPO_ResolvedBinary res;
    UPO_Result r = upo_path_resolve_binary("sh", &res);
    if (!r.ok) return;   /* skip if sh not found — unexpected */
    ASSERT(res.path[0] == '/');
}

TEST(resolve_binary_executable_flag_true_on_success)
{
    UPO_ResolvedBinary res;
    UPO_Result r = upo_path_resolve_binary("sh", &res);
    if (!r.ok) return;
    ASSERT(res.executable == true);
}

TEST(resolve_binary_sequential_calls_independent)
{
    /*
     * Two sequential calls must not share state.
     */
    UPO_ResolvedBinary res1, res2;

    UPO_Result r1 = upo_path_resolve_binary("sh", &res1);
    UPO_Result r2 = upo_path_resolve_binary("sh", &res2);

    if (!r1.ok || !r2.ok) return;

    ASSERT_STR(res1.path, res2.path);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * §5 — upo_path_list_debug_print()
 * ═══════════════════════════════════════════════════════════════════════════ */

TEST(debug_print_null_does_not_crash)
{
    int saved = suppress_stderr();
    upo_path_list_debug_print(NULL);
    restore_stderr(saved);
}

TEST(debug_print_empty_list_does_not_crash)
{
    UPO_PathList list;
    upo_path_parse("", &list);

    int saved = suppress_stderr();
    upo_path_list_debug_print(&list);
    restore_stderr(saved);
}

TEST(debug_print_single_entry_does_not_crash)
{
    UPO_PathList list;
    upo_path_parse("/usr/bin", &list);

    int saved = suppress_stderr();
    upo_path_list_debug_print(&list);
    restore_stderr(saved);
}

TEST(debug_print_multiple_entries_does_not_crash)
{
    UPO_PathList list;
    upo_path_parse("/usr/bin:/bin:/usr/local/bin", &list);

    int saved = suppress_stderr();
    upo_path_list_debug_print(&list);
    restore_stderr(saved);
}

TEST(debug_print_real_path_does_not_crash)
{
    UPO_PathList list;
    upo_path_parse(getenv("PATH"), &list);

    int saved = suppress_stderr();
    upo_path_list_debug_print(&list);
    restore_stderr(saved);
}

/* ═══════════════════════════════════════════════════════════════════════════
 * Runner
 * ═══════════════════════════════════════════════════════════════════════════ */

int main(void)
{
    printf("\n");
    printf("==================================================================\n");
    printf("         upo -- test_path -- unit test suite\n");
    printf("==================================================================\n\n");

    printf("§1  upo_path_parse()\n");
    RUN(parse_null_list_out_fails);
    RUN(parse_null_path_env_returns_empty);
    RUN(parse_empty_string_returns_empty);
    RUN(parse_single_entry);
    RUN(parse_two_entries);
    RUN(parse_three_entries);
    RUN(parse_preserves_order);
    RUN(parse_empty_component_inserts_dot);
    RUN(parse_leading_colon_inserts_dot);
    RUN(parse_trailing_colon_inserts_dot);
    RUN(parse_multiple_consecutive_colons);
    RUN(parse_duplicates_kept);
    RUN(parse_single_colon_only);
    RUN(parse_real_path_env);
    RUN(parse_zeroes_list_before_filling);

    printf("\n§2  upo_path_is_executable()\n");
    RUN(is_executable_null_returns_false);
    RUN(is_executable_empty_string_returns_false);
    RUN(is_executable_nonexistent_path_returns_false);
    RUN(is_executable_directory_returns_false);
    RUN(is_executable_regular_file_with_exec_bit);
    RUN(is_executable_regular_file_without_exec_bit);
    RUN(is_executable_known_system_binary);
    RUN(is_executable_after_chmod_remove);
    RUN(is_executable_fifo_returns_false);

    printf("\n§3  upo_path_find_binary()\n");
    RUN(find_binary_null_name_fails);
    RUN(find_binary_null_list_fails);
    RUN(find_binary_null_resolved_out_fails);
    RUN(find_binary_empty_name_fails);
    RUN(find_binary_name_with_slash_fails);
    RUN(find_binary_name_with_newline_fails);
    RUN(find_binary_empty_list_not_found);
    RUN(find_binary_not_in_list_not_found);
    RUN(find_binary_found_in_list);
    RUN(find_binary_path_is_absolute);
    RUN(find_binary_returns_first_match);
    RUN(find_binary_skips_nonexecutable);
    RUN(find_binary_skips_nonexistent_dirs);
    RUN(find_binary_clangpp_style_name_accepted);
    RUN(find_binary_dotted_name_accepted);
    RUN(find_binary_skips_path_entry_that_is_file);

    printf("\n§4  upo_path_resolve_binary()\n");
    RUN(resolve_binary_null_name_fails);
    RUN(resolve_binary_null_resolved_out_fails);
    RUN(resolve_binary_finds_sh);
    RUN(resolve_binary_nonexistent_not_found);
    RUN(resolve_binary_result_path_is_absolute);
    RUN(resolve_binary_executable_flag_true_on_success);
    RUN(resolve_binary_sequential_calls_independent);

    printf("\n§5  upo_path_list_debug_print()\n");
    RUN(debug_print_null_does_not_crash);
    RUN(debug_print_empty_list_does_not_crash);
    RUN(debug_print_single_entry_does_not_crash);
    RUN(debug_print_multiple_entries_does_not_crash);
    RUN(debug_print_real_path_does_not_crash);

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

// ## Coverage summary
// ```
// §1  parse           15 tests  — null, empty, single, multi, colons, POSIX dot
// §2  is_executable    9 tests  — null, empty, nonexistent, dir, exec bit, chmod
// §3  find_binary     16 tests  — null guards, validation, found, order, skip
// §4  resolve_binary   7 tests  — null, sh, not found, absolute, flag, sequential
// §5  debug_print      5 tests  — null safe, empty, single, multi, real PATH
// ─────────────────────────────
// total               52 tests