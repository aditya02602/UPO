#define _POSIX_C_SOURCE 200809L

/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/core/error.c
 * purpose : Error construction, formatting, and reporting
 *
 * ISO/IEC 25010 attributes targeted:
 *   Reliability     — errno captured immediately at failure site
 *   Maintainability — small, focused functions
 *   Observability   — structured and readable error output
 */

#include "core/error.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

/* ──────────────────────────────────────────────────────────────────────────
 * upo_error_make
 *
 * Constructs a failure result containing structured error information.
 *
 * Intended usage:
 *     return UPO_FAIL(UPO_ERR_IO, "file read failed");
 *
 * errno is captured immediately to prevent accidental modification
 * by later library calls.
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result upo_error_make(
    UPO_ErrCode code,
    const char *message,
    const char *file,
    int line)
{
    int saved_errno = errno;

    UPO_Result result = {0};

    result.ok = false;

    result.err.code     = code;
    result.err.os_errno = saved_errno;
    result.err.line     = line;

    snprintf(
        result.err.message,
        sizeof(result.err.message),
        "%s",
        message ? message : "(no message)"
    );

    snprintf(
        result.err.file,
        sizeof(result.err.file),
        "%s",
        file ? file : "(unknown)"
    );

    return result;
}

/* ──────────────────────────────────────────────────────────────────────────
 * upo_error_code_str
 *
 * Convert an error code to a stable printable string.
 *
 * The returned pointer is always valid and static.
 * ────────────────────────────────────────────────────────────────────────── */

const char *upo_error_code_str(UPO_ErrCode code)
{
    switch (code) {
        case UPO_ERR_NONE:              return "NONE";
        case UPO_ERR_INVALID_ARGUMENT:  return "INVALID_ARGUMENT";
        case UPO_ERR_MANAGER_NOT_FOUND: return "MANAGER_NOT_FOUND";
        case UPO_ERR_PROCESS_SPAWN:     return "PROCESS_SPAWN";
        case UPO_ERR_PROCESS_EXIT:      return "PROCESS_EXIT";
        case UPO_ERR_IO:                return "IO";
        case UPO_ERR_MEMORY:            return "MEMORY";
        case UPO_ERR_UNSUPPORTED_OS:    return "UNSUPPORTED_OS";
        case UPO_ERR_PERMISSION:        return "PERMISSION";
        case UPO_ERR_INTERNAL:          return "INTERNAL";
        default:                        return "UNKNOWN";
    }
}

/* ──────────────────────────────────────────────────────────────────────────
 * upo_error_print
 *
 * Print a formatted error report to stderr.
 *
 * Example output:
 *
 *   [upo error] code=IO message="failed to read file"
 *               at=src/core/io.c:42 errno=2 (No such file or directory)
 *
 * Safe to call with a NULL pointer.
 * ────────────────────────────────────────────────────────────────────────── */

void upo_error_print(const UPO_Error *err)
{
    if (!err) {
        fprintf(stderr, "[upo error] (null error pointer)\n");
        return;
    }

    fprintf(stderr,
            "[upo error] code=%s message=\"%s\"\n",
            upo_error_code_str(err->code),
            err->message);

    fprintf(stderr,
            "            at=%s:%d",
            err->file,
            err->line);

    if (err->os_errno != 0) {
        fprintf(stderr,
                " errno=%d (%s)",
                err->os_errno,
                strerror(err->os_errno));
    }

    fprintf(stderr, "\n");
}