/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/platform/path.h
 * purpose : PATH parsing and executable resolution
 *
 * This module provides utilities for locating executable binaries in the
 * system PATH and validating executable files.
 *
 * Platform implementations:
 *
 *   src/platform/unix/path_unix.c
 *   src/platform/windows/path_win.c
 *
 * This header is OS-agnostic and defines only the interface and shared
 * data structures.
 *
 * ──────────────────────────────────────────────────────────────────────────
 * Responsibilities
 *
 *   • Parse PATH environment variable into directory list
 *   • Search PATH directories for a named binary
 *   • Validate that files exist and are executable
 *   • Return **absolute paths only**
 *
 * ──────────────────────────────────────────────────────────────────────────
 * What this module does NOT do
 *
 *   • Execute binaries (handled by process layer)
 *   • Cache PATH results
 *   • Perform shell interpretation
 *
 * ──────────────────────────────────────────────────────────────────────────
 * Security properties
 *
 *   • Binary names validated before filesystem access
 *   • No shell expansion
 *   • Only absolute resolved paths returned
 *
 */

#ifndef UPO_PLATFORM_PATH_H
#define UPO_PLATFORM_PATH_H

#include "core/error.h"
#include "platform/process.h"

#include <stddef.h>
#include <stdbool.h>


/* ──────────────────────────────────────────────────────────────────────────
 * Limits
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * Maximum number of directories parsed from PATH.
 */

#define UPO_MAX_PATH_DIRS   256


/*
 * Maximum binary name length.
 *
 * Example:
 *
 *   apt
 *   pip3
 *   cargo
 */

#define UPO_MAX_BINARY_NAME 64


/* ──────────────────────────────────────────────────────────────────────────
 * Parsed PATH List
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * UPO_PathList
 *
 * Parsed representation of the PATH environment variable.
 *
 * Each directory entry is copied into the structure to ensure the list
 * remains valid even if the original PATH string changes.
 *
 * Memory considerations:
 *
 *   UPO_PathList can be large (~1MB).
 *
 *   Recommended usage:
 *
 *     allocate on heap
 *     allocate as static/global variable
 *
 *   Avoid allocating on small stacks.
 */

typedef struct {

    char   dirs[UPO_MAX_PATH_DIRS][UPO_MAX_PATH_LEN];

    size_t count;

} UPO_PathList;


/* ──────────────────────────────────────────────────────────────────────────
 * Binary Resolution Result
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    /*
     * Absolute path to executable
     */

    char path[UPO_MAX_PATH_LEN];

    /*
     * Executable flag
     *
     * Always true when returned via UPO_OK().
     */

    bool executable;

} UPO_ResolvedBinary;


/* ──────────────────────────────────────────────────────────────────────────
 * API
 * ────────────────────────────────────────────────────────────────────────── */


/*
 * upo_path_parse
 *
 * Split a PATH string into directory entries.
 *
 * Behaviour:
 *
 *   • Empty components interpreted as current directory (POSIX behaviour)
 *   • Components longer than UPO_MAX_PATH_LEN ignored
 *   • Parsing never fails — only produces empty results
 *
 * Example:
 *
 *   PATH="/usr/bin:/usr/local/bin"
 *
 * Result:
 *
 *   dirs[0] = "/usr/bin"
 *   dirs[1] = "/usr/local/bin"
 *
 */

UPO_Result upo_path_parse(
    const char  *path_env,
    UPO_PathList *list_out
);


/*
 * upo_path_find_binary
 *
 * Search PATH directories for a binary.
 *
 * Requirements:
 *
 *   name must be a bare binary name (not a path).
 *
 * Valid examples:
 *
 *   apt
 *   pip3
 *   cargo
 *
 * Invalid examples:
 *
 *   /usr/bin/apt
 *   ../script
 *
 * Returns first matching executable.
 */

UPO_Result upo_path_find_binary(
    const char          *name,
    const UPO_PathList  *list,
    UPO_ResolvedBinary  *resolved_out
);


/*
 * upo_path_is_executable
 *
 * Check if a path refers to an executable file.
 *
 * Returns:
 *
 *   true  → file exists and is executable
 *   false → file missing or not executable
 */

bool upo_path_is_executable(
    const char *path
);


/*
 * upo_path_resolve_binary
 *
 * Convenience helper.
 *
 * Reads PATH from environment and performs a binary lookup.
 */

UPO_Result upo_path_resolve_binary(
    const char         *name,
    UPO_ResolvedBinary *resolved_out
);


/*
 * upo_path_list_debug_print
 *
 * Print PATH entries for debugging.
 */

void upo_path_list_debug_print(
    const UPO_PathList *list
);


#endif /* UPO_PLATFORM_PATH_H */