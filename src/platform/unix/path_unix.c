/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/platform/unix/path_unix.c
 * purpose : Unix implementation of PATH scanning and binary resolution
 *
 * Implements:
 *   upo_path_parse()
 *   upo_path_find_binary()
 *   upo_path_is_executable()
 *   upo_path_resolve_binary()
 *   upo_path_list_debug_print()
 *
 * Platform: POSIX systems (Linux, macOS, BSD)
 *
 * Design goals:
 *
 *   Security
 *     • Binary names validated before filesystem access
 *     • Only regular files accepted
 *
 *   Reliability
 *     • All syscall results checked
 *     • PATH parsing resilient to malformed entries
 *
 *   Portability
 *     • Strict POSIX API usage
 *
 */

#define _POSIX_C_SOURCE 200809L

#include "platform/path.h"
#include "core/error.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>

#include <unistd.h>
#include <sys/stat.h>


/* ────────────────────────────────────────────────────────────── */
/* PATH separator                                                */
/* ────────────────────────────────────────────────────────────── */

#define UPO_PATH_SEPARATOR ':'


/*
 * Maximum candidate path size.
 *
 * dir + "/" + binary_name + null
 */

#define UPO_CANDIDATE_LEN (UPO_MAX_PATH_LEN + UPO_MAX_BINARY_NAME + 2)


/* ────────────────────────────────────────────────────────────── */
/* Binary name validation                                        */
/* ────────────────────────────────────────────────────────────── */

static bool binary_name_is_valid(const char *name)
{
    if (!name || name[0] == '\0')
        return false;

    size_t len = 0;

    for (const char *p = name; *p; p++) {

        len++;

        if (len > UPO_MAX_BINARY_NAME)
            return false;

        if (*p == '/')
            return false;

        if (*p == '\n' || *p == '\r')
            return false;
    }

    return true;
}


/* ────────────────────────────────────────────────────────────── */
/* Directory validation helper                                   */
/* ────────────────────────────────────────────────────────────── */

static bool is_valid_dir(const char *path)
{
    if (!path || path[0] == '\0')
        return false;

    struct stat st;

    if (stat(path, &st) != 0)
        return false;

    return S_ISDIR(st.st_mode);
}


/* ────────────────────────────────────────────────────────────── */
/* Executable validation                                         */
/* ────────────────────────────────────────────────────────────── */

bool upo_path_is_executable(const char *path)
{
    if (!path || path[0] == '\0')
        return false;

    struct stat st;

    if (stat(path, &st) != 0)
        return false;

    /*
     * Only accept regular files.
     */

    if (!S_ISREG(st.st_mode))
        return false;

    return access(path, X_OK) == 0;
}


/* ────────────────────────────────────────────────────────────── */
/* PATH parsing                                                   */
/* ────────────────────────────────────────────────────────────── */

UPO_Result upo_path_parse(const char *path_env, UPO_PathList *list_out)
{
    if (!list_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null path list");

    memset(list_out, 0, sizeof(UPO_PathList));

    if (!path_env || path_env[0] == '\0')
        return UPO_OK();

    const char *start = path_env;

    while (list_out->count < UPO_MAX_PATH_DIRS) {

        const char *end = start;

        while (*end && *end != UPO_PATH_SEPARATOR)
            end++;

        size_t len = (size_t)(end - start);

        if (len == 0) {

            /*
             * POSIX behaviour:
             * empty PATH component represents current directory.
             */

            strncpy(
                list_out->dirs[list_out->count],
                ".",
                UPO_MAX_PATH_LEN - 1
            );

            list_out->dirs[list_out->count][UPO_MAX_PATH_LEN - 1] = '\0';

            list_out->count++;

        } else if (len < UPO_MAX_PATH_LEN) {

            memcpy(
                list_out->dirs[list_out->count],
                start,
                len
            );

            list_out->dirs[list_out->count][len] = '\0';

            list_out->count++;

        } else {

            fprintf(
                stderr,
                "[upo path] skipping PATH entry exceeding %d characters\n",
                UPO_MAX_PATH_LEN
            );
        }

        if (*end == '\0')
            break;

        start = end + 1;
    }

    return UPO_OK();
}


/* ────────────────────────────────────────────────────────────── */
/* Binary lookup                                                  */
/* ────────────────────────────────────────────────────────────── */

UPO_Result upo_path_find_binary(const char *name,
                                const UPO_PathList *list,
                                UPO_ResolvedBinary *resolved_out)
{
    if (!name || !list || !resolved_out)
        return UPO_FAIL(
            UPO_ERR_INVALID_ARGUMENT,
            "invalid arguments to upo_path_find_binary"
        );

    if (!binary_name_is_valid(name))
        return UPO_FAIL(
            UPO_ERR_INVALID_ARGUMENT,
            "invalid binary name"
        );

    char candidate[UPO_CANDIDATE_LEN];

    for (size_t i = 0; i < list->count; i++) {

        if (!is_valid_dir(list->dirs[i]))
            continue;

        int written = snprintf(
            candidate,
            sizeof(candidate),
            "%s/%s",
            list->dirs[i],
            name
        );

        if (written < 0 || (size_t)written >= sizeof(candidate))
            continue;

        if (upo_path_is_executable(candidate)) {

            size_t clen = (size_t)written;

            if (clen >= sizeof(resolved_out->path))
                continue;

            memcpy(resolved_out->path, candidate, clen);
            resolved_out->path[clen] = '\0';

            resolved_out->executable = true;

            return UPO_OK();
        }
    }

    return UPO_FAIL(
        UPO_ERR_MANAGER_NOT_FOUND,
        "binary not found in PATH"
    );
}


/* ────────────────────────────────────────────────────────────── */
/* Binary resolution helper                                      */
/* ────────────────────────────────────────────────────────────── */

UPO_Result upo_path_resolve_binary(const char *name,
                                   UPO_ResolvedBinary *resolved_out)
{
    if (!name || !resolved_out)
        return UPO_FAIL(
            UPO_ERR_INVALID_ARGUMENT,
            "invalid arguments"
        );

    UPO_PathList *list = malloc(sizeof(UPO_PathList));

    if (!list)
        return UPO_FAIL(
            UPO_ERR_MEMORY,
            "path list allocation failed"
        );

    memset(list, 0, sizeof(*list));

    const char *path_env = getenv("PATH");

    UPO_Result r = upo_path_parse(path_env, list);

    if (!r.ok) {
        free(list);
        return r;
    }

    r = upo_path_find_binary(name, list, resolved_out);

    free(list);

    return r;
}


/* ────────────────────────────────────────────────────────────── */
/* Debug printing                                                 */
/* ────────────────────────────────────────────────────────────── */

void upo_path_list_debug_print(const UPO_PathList *list)
{
    if (!list) {

        fprintf(stderr, "[upo path] (null list)\n");

        return;
    }

    fprintf(
        stderr,
        "[upo path] %zu director%s in PATH:\n",
        list->count,
        list->count == 1 ? "y" : "ies"
    );

    for (size_t i = 0; i < list->count; i++)
        fprintf(stderr, "  [%02zu] %s\n", i, list->dirs[i]);
}