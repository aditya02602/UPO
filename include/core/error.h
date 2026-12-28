#ifndef UPO_CORE_ERROR_H
#define UPO_CORE_ERROR_H

/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/core/error.h
 * purpose : Centralized error handling types and helpers
 *
 * Design goals:
 *   • Provide a uniform error reporting mechanism across the project
 *   • Preserve OS-level error information (errno)
 *   • Carry contextual debugging metadata (file + line)
 *   • Allow functions to return structured success/failure results
 */

#include <stdbool.h>

/* ──────────────────────────────────────────────────────────────────────────
 * Error Codes
 *
 * Stable high-level categories of failure across the entire system.
 *
 * IMPORTANT:
 * Once this enum becomes part of a public interface, DO NOT reorder values.
 * Logs, telemetry, and external tooling may depend on their stability.
 * ────────────────────────────────────────────────────────────────────────── */

typedef enum {
    UPO_ERR_NONE = 0,
    UPO_ERR_INVALID_ARGUMENT,
    UPO_ERR_MANAGER_NOT_FOUND,
    UPO_ERR_PROCESS_SPAWN,
    UPO_ERR_PROCESS_EXIT,
    UPO_ERR_IO,
    UPO_ERR_MEMORY,
    UPO_ERR_UNSUPPORTED_OS,
    UPO_ERR_PERMISSION,
    UPO_ERR_INTERNAL
} UPO_ErrCode;

/* ──────────────────────────────────────────────────────────────────────────
 * Error Structure
 *
 * Contains structured diagnostic information describing a failure.
 *
 * Fields:
 *   code      → high-level error classification
 *   os_errno  → errno captured at the failure point (if relevant)
 *   message   → human-readable description
 *   file      → source file where the error originated
 *   line      → line number of the failure
 * ────────────────────────────────────────────────────────────────────────── */

#define UPO_ERR_MSG_MAX   256
#define UPO_ERR_FILE_MAX  128

typedef struct {
    UPO_ErrCode code;
    int         os_errno;

    char        message[UPO_ERR_MSG_MAX];
    char        file[UPO_ERR_FILE_MAX];

    int         line;
} UPO_Error;

/* ──────────────────────────────────────────────────────────────────────────
 * Result Type
 *
 * Standard return type used by most public functions in the project.
 *
 * Pattern:
 *   UPO_Result r = some_function(...);
 *   if (!r.ok) {
 *       upo_error_print(&r.err);
 *       return;
 *   }
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {
    bool      ok;
    UPO_Error err;
} UPO_Result;

/* ──────────────────────────────────────────────────────────────────────────
 * Convenience Macros
 * ────────────────────────────────────────────────────────────────────────── */

/* Construct a successful result */
#define UPO_OK() \
    ((UPO_Result){ .ok = true })

/*
 * Construct a failure result with automatic source location.
 *
 * Example:
 *     return UPO_FAIL(UPO_ERR_IO, "failed to read file");
 */
#define UPO_FAIL(code_, msg_) \
    upo_error_make((code_), (msg_), __FILE__, __LINE__)

/* ──────────────────────────────────────────────────────────────────────────
 * API
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * Create a failure result.
 *
 * NOTE:
 * This function is typically invoked through the UPO_FAIL macro
 * to automatically attach file and line information.
 */
UPO_Result upo_error_make(
    UPO_ErrCode code,
    const char *message,
    const char *file,
    int line
);

/*
 * Convert an error code to a stable human-readable string.
 *
 * Guaranteed to never return NULL.
 */
const char *upo_error_code_str(UPO_ErrCode code);

/*
 * Print a formatted error message to stderr.
 *
 * Safe to call with a NULL pointer.
 */
void upo_error_print(const UPO_Error *err);

#endif /* UPO_CORE_ERROR_H */