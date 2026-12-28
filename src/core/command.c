#define _POSIX_C_SOURCE 200809L

/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/core/command.c
 * purpose : Command model — validation, normalization, deduplication
 * depends : core/command.h, core/error.h
 *
 * ISO/IEC 25010 attributes targeted:
 *   Reliability     — command never enters invalid state after failure
 *   Security        — shell metacharacters rejected at input boundary
 *   Maintainability — small focused functions with clear responsibilities
 */

#include "core/command.h"

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <stdarg.h>

/* ──────────────────────────────────────────────────────────────────────────
 * INTERNAL — Forbidden character lookup table
 *
 * Provides O(1) detection of dangerous shell metacharacters.
 *
 * uint8_t guarantees exactly one byte per entry.
 * The table lives in read-only memory (.rodata).
 *
 * Blocks shell injection vectors while still allowing legitimate
 * package naming conventions.
 *
 * Forbidden:
 *   ; | & $ ` ( ) < > \ ' " newline carriage-return tab
 *
 * Allowed:
 *   - . @ / _
 * ────────────────────────────────────────────────────────────────────────── */

static const uint8_t FORBIDDEN[256] = {
    [';']  = 1,
    ['|']  = 1,
    ['&']  = 1,
    ['$']  = 1,
    ['`']  = 1,
    ['(']  = 1,
    [')']  = 1,
    ['<']  = 1,
    ['>']  = 1,
    ['\\'] = 1,
    ['\''] = 1,
    ['"']  = 1,
    ['\n'] = 1,
    ['\r'] = 1,
    ['\t'] = 1,
};


/* ──────────────────────────────────────────────────────────────────────────
 * INTERNAL — Safe formatted error writer
 *
 * Writes a formatted error message into err_out if provided.
 * Silently ignores NULL buffer or zero buffer size.
 * ────────────────────────────────────────────────────────────────────────── */

static void write_err(char *err_out,
                      size_t err_out_size,
                      const char *fmt, ...)
{
    if (!err_out || err_out_size == 0)
        return;

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err_out, err_out_size, fmt, ap);
    va_end(ap);
}


/* ──────────────────────────────────────────────────────────────────────────
 * INTERNAL — Package name normalization
 *
 * Converts package names to lowercase in place.
 *
 * Real-world ecosystems require preserving:
 *   / . @ - _
 *
 * Examples:
 *   @nestjs/core
 *   react-dom
 *   zope.interface
 * ────────────────────────────────────────────────────────────────────────── */

static void package_name_normalize(char *name)
{
    for (; *name != '\0'; name++)
        *name = (char)tolower((unsigned char)*name);
}


/* ──────────────────────────────────────────────────────────────────────────
 * INTERNAL — Package name validation
 *
 * Accepts real-world package names used by:
 *   npm, pip, apt, cargo, dnf, pacman
 *
 * Rejects:
 *   • empty names
 *   • names beginning with '-'
 *   • shell metacharacters
 *   • non-printable characters
 *   • names exceeding UPO_MAX_PACKAGE_LEN
 * ────────────────────────────────────────────────────────────────────────── */

static bool package_name_is_valid(const char *name,
                                  char *err_out,
                                  size_t err_out_size)
{
    if (!name || name[0] == '\0') {
        write_err(err_out, err_out_size, "package name is empty");
        return false;
    }

    if (name[0] == '-') {
        write_err(err_out, err_out_size,
                  "package name \"%.*s\" starts with '-' — looks like a flag",
                  64, name);
        return false;
    }

    size_t len = 0;

    for (const char *p = name; *p != '\0'; p++) {

        len++;

        unsigned char c = (unsigned char)*p;

        if (!isprint(c)) {
            write_err(err_out, err_out_size,
                      "package name contains non-printable byte 0x%02x at position %zu",
                      c, len - 1);
            return false;
        }

        if (FORBIDDEN[c]) {
            write_err(err_out, err_out_size,
                      "package name \"%.*s\" contains forbidden character '%c'",
                      64, name, *p);
            return false;
        }
    }

    if (len > UPO_MAX_PACKAGE_LEN) {
        write_err(err_out, err_out_size,
                  "package name exceeds maximum length of %d characters",
                  UPO_MAX_PACKAGE_LEN);
        return false;
    }

    return true;
}


/* ──────────────────────────────────────────────────────────────────────────
 * INTERNAL — Manager ID normalization
 *
 * Manager identifiers are normalized to lowercase so that
 * "APT", "apt", and "Apt" resolve to the same registry entry.
 * ────────────────────────────────────────────────────────────────────────── */

static void manager_id_normalize(char *id)
{
    for (; *id != '\0'; id++)
        *id = (char)tolower((unsigned char)*id);
}


/* ──────────────────────────────────────────────────────────────────────────
 * INTERNAL — Manager ID validation
 *
 * Must match the pattern:
 *
 *   [a-z0-9_-]
 *
 * Empty ID is valid and indicates auto-detection.
 * ────────────────────────────────────────────────────────────────────────── */

static bool manager_id_is_valid(const char *id)
{
    if (!id || id[0] == '\0')
        return true;

    size_t len = 0;

    for (const char *p = id; *p != '\0'; p++) {

        len++;

        bool valid =
            ((*p >= 'a' && *p <= 'z') ||
             (*p >= '0' && *p <= '9') ||
              *p == '_' ||
              *p == '-');

        if (!valid)
            return false;
    }

    if (len > UPO_MANAGER_ID_MAX - 1)
        return false;

    return true;
}


/* ──────────────────────────────────────────────────────────────────────────
 * PUBLIC — upo_command_init
 * ────────────────────────────────────────────────────────────────────────── */

void upo_command_init(UPO_Command *cmd)
{
    if (!cmd)
        return;

    memset(cmd, 0, sizeof(*cmd));

    /*
     * Zero initialization guarantees:
     *   operation     = UPO_OP_INSTALL
     *   package_count = 0
     *   batch_count   = 0
     *   flags         = false
     *   names         = ""
     *   manager_id    = "" (auto-detect)
     */
}


/* ──────────────────────────────────────────────────────────────────────────
 * PUBLIC — upo_command_add_package
 *
 * Validates and normalizes input before mutating the command.
 * On failure the command remains unchanged.
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result upo_command_add_package(UPO_Command *cmd,
                                   const char *name,
                                   const char *manager_id)
{
    if (!cmd)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                        "null command pointer");

    if (!name)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                        "null package name");

    if (cmd->package_count >= UPO_MAX_PACKAGES)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                        "package list full — maximum 64 packages");

    char name_err[UPO_ERR_MSG_MAX];

    if (!package_name_is_valid(name, name_err, sizeof(name_err)))
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, name_err);

    UPO_PackageRequest *req = &cmd->packages[cmd->package_count];

    int written = snprintf(req->name, sizeof(req->name), "%s", name);

    if (written < 0)
        return UPO_FAIL(UPO_ERR_INTERNAL,
                        "snprintf encoding error on package name");

    if ((size_t)written >= sizeof(req->name))
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                        "package name truncated — exceeds buffer size");

    package_name_normalize(req->name);

    if (manager_id && manager_id[0] != '\0') {

        int mgr_written =
            snprintf(req->manager_id,
                     sizeof(req->manager_id),
                     "%s",
                     manager_id);

        if (mgr_written < 0)
            return UPO_FAIL(UPO_ERR_INTERNAL,
                            "snprintf encoding error on manager id");

        if ((size_t)mgr_written >= sizeof(req->manager_id))
            return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                            "manager id truncated — exceeds buffer size");

        manager_id_normalize(req->manager_id);

        if (!manager_id_is_valid(req->manager_id)) {

            char msg[UPO_ERR_MSG_MAX];

            snprintf(msg, sizeof(msg),
                     "invalid manager id \"%.*s\" — must match [a-z0-9_-]",
                     UPO_MANAGER_ID_MAX - 1,
                     req->manager_id);

            return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, msg);
        }

        req->confidence = UPO_ROUTE_EXPLICIT;

    } else {

        req->manager_id[0] = '\0';
        req->confidence = UPO_ROUTE_UNKNOWN;
    }

    cmd->package_count++;

    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * PUBLIC — upo_command_dedup
 *
 * Removes duplicate package entries.
 *
 * Duplicate definition:
 *   name AND manager_id both match.
 *
 * Complexity: O(n²) — acceptable since n ≤ 64.
 * ────────────────────────────────────────────────────────────────────────── */

void upo_command_dedup(UPO_Command *cmd)
{
    if (!cmd || cmd->package_count < 2)
        return;

    for (size_t i = 0; i < cmd->package_count; i++) {

        for (size_t j = i + 1; j < cmd->package_count; ) {

            bool name_match =
                strcmp(cmd->packages[i].name,
                       cmd->packages[j].name) == 0;

            bool mgr_match =
                strcmp(cmd->packages[i].manager_id,
                       cmd->packages[j].manager_id) == 0;

            if (name_match && mgr_match) {

                for (size_t k = j; k + 1 < cmd->package_count; k++)
                    cmd->packages[k] = cmd->packages[k + 1];

                cmd->package_count--;

            } else {
                j++;
            }
        }
    }
}


/* ──────────────────────────────────────────────────────────────────────────
 * PUBLIC — upo_command_validate
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result upo_command_validate(const UPO_Command *cmd)
{
    if (!cmd)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null command");

    if (cmd->operation == UPO_OP_UPGRADE_ALL &&
        cmd->package_count > 0)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                        "'upgrade' takes no packages — did you mean 'update'?");

    if (cmd->operation != UPO_OP_UPGRADE_ALL &&
        cmd->package_count == 0)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                        "no packages specified");

    if (cmd->package_count > UPO_MAX_PACKAGES)
        return UPO_FAIL(UPO_ERR_INTERNAL,
                        "package_count exceeds limit — internal bug");

    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * PUBLIC — upo_operation_str
 * ────────────────────────────────────────────────────────────────────────── */

const char *upo_operation_str(UPO_Operation op)
{
    switch (op) {
        case UPO_OP_INSTALL:     return "install";
        case UPO_OP_REMOVE:      return "remove";
        case UPO_OP_UPDATE:      return "update";
        case UPO_OP_UPGRADE_ALL: return "upgrade";
        default:                 return "unknown";
    }
}


/* ──────────────────────────────────────────────────────────────────────────
 * PUBLIC — upo_command_debug_print
 * ────────────────────────────────────────────────────────────────────────── */

void upo_command_debug_print(const UPO_Command *cmd)
{
    if (!cmd) {
        fprintf(stderr, "[upo command debug] NULL\n");
        return;
    }

    fprintf(stderr, "[upo command debug]\n");

    fprintf(stderr,
            "  operation    : %s\n",
            upo_operation_str(cmd->operation));

    fprintf(stderr,
            "  package_count: %zu\n",
            cmd->package_count);

    fprintf(stderr,
            "  flags        : dry_run=%d verbose=%d assume_yes=%d "
            "ignore_errors=%d no_confirm=%d\n",
            cmd->flags.dry_run,
            cmd->flags.verbose,
            cmd->flags.assume_yes,
            cmd->flags.ignore_errors,
            cmd->flags.no_confirm);

    for (size_t i = 0; i < cmd->package_count; i++) {

        const UPO_PackageRequest *req = &cmd->packages[i];

        const char *conf;

        switch (req->confidence) {
            case UPO_ROUTE_UNKNOWN:   conf = "unknown";   break;
            case UPO_ROUTE_HEURISTIC: conf = "heuristic"; break;
            case UPO_ROUTE_PROBED:    conf = "probed";    break;
            case UPO_ROUTE_EXPLICIT:  conf = "explicit";  break;
            default:                  conf = "?";         break;
        }

        fprintf(stderr,
                "  package[%02zu]  : name=\"%s\" manager=\"%s\" confidence=%s\n",
                i,
                req->name,
                (req->manager_id[0] != '\0') ? req->manager_id : "(auto)",
                conf);
    }

    if (cmd->batch_count == 0) {
        fprintf(stderr, "  batches      : (not yet routed)\n");
        return;
    }

    fprintf(stderr, "  batch_count  : %zu\n", cmd->batch_count);

    for (size_t i = 0; i < cmd->batch_count; i++) {

        const UPO_RouteBatch *b = &cmd->batches[i];

        fprintf(stderr,
                "  batch[%02zu]    : manager=%-12s packages=",
                i, b->manager_id);

        for (size_t j = 0; j < b->count; j++) {

            if (!b->packages[j])
                fprintf(stderr, "(null)");
            else
                fprintf(stderr, "%s", b->packages[j]->name);

            if (j + 1 < b->count)
                fprintf(stderr, ", ");
        }

        fprintf(stderr, "\n");
    }
}