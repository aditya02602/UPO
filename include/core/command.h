#ifndef UPO_CORE_COMMAND_H
#define UPO_CORE_COMMAND_H

/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/core/command.h
 * purpose : Command data model used between CLI and orchestrator
 *
 * The command object represents a normalized request after CLI parsing.
 * It contains validated package requests and execution flags.
 */

#include "core/error.h"
#include <stddef.h>
#include <stdbool.h>

/* ──────────────────────────────────────────────────────────────────────────
 * Command Lifecycle
 *
 * Correct construction order:
 *
 *   1. upo_command_init()
 *   2. upo_command_add_package()
 *   3. upo_command_dedup()
 *   4. upo_command_validate()
 *   5. orchestrator routing (fills batches[])
 *
 * Notes:
 *   • Never skip steps.
 *   • Never modify batches[] directly outside the orchestrator.
 *   • batches[] is owned and written only by the orchestrator.
 * ────────────────────────────────────────────────────────────────────────── */


/* ──────────────────────────────────────────────────────────────────────────
 * Limits
 *
 * Hard limits avoid dynamic memory allocation.
 * This keeps CLI behavior deterministic and simplifies error handling.
 * ────────────────────────────────────────────────────────────────────────── */

#define UPO_MAX_PACKAGES      64
#define UPO_MAX_PACKAGE_LEN   214   /* npm imposes the strictest limit */
#define UPO_MANAGER_ID_MAX    32


/* ──────────────────────────────────────────────────────────────────────────
 * Operation Type
 * ────────────────────────────────────────────────────────────────────────── */

typedef enum {
    UPO_OP_INSTALL = 0,
    UPO_OP_REMOVE,
    UPO_OP_UPDATE,
    UPO_OP_UPGRADE_ALL   /* upgrades everything — no package list allowed */
} UPO_Operation;


/* ──────────────────────────────────────────────────────────────────────────
 * Routing Confidence
 *
 * Indicates how certain the routing decision is.
 *
 * Priority (highest wins):
 *
 *   EXPLICIT > PROBED > HEURISTIC > UNKNOWN
 *
 * WARNING:
 * Do NOT reorder — numeric ordering is used in routing comparisons.
 * ────────────────────────────────────────────────────────────────────────── */

typedef enum {
    UPO_ROUTE_UNKNOWN   = 0,
    UPO_ROUTE_HEURISTIC = 1,
    UPO_ROUTE_PROBED    = 2,
    UPO_ROUTE_EXPLICIT  = 3
} UPO_RouteConfidence;


/* ──────────────────────────────────────────────────────────────────────────
 * Package Request
 *
 * Represents a single package requested by the user.
 *
 * manager_id:
 *   empty → auto-detect manager
 *   non-empty → explicit manager
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {
    char                name[UPO_MAX_PACKAGE_LEN + 1];
    char                manager_id[UPO_MANAGER_ID_MAX];
    UPO_RouteConfidence confidence;
} UPO_PackageRequest;


/* ──────────────────────────────────────────────────────────────────────────
 * Command Flags
 *
 * Behavioral flags controlling execution.
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {
    bool dry_run;       /* print commands without executing them      */
    bool verbose;       /* show full manager output                   */
    bool assume_yes;    /* pass -y to managers that support it        */
    bool no_confirm;    /* skip upo confirmation prompts              */
    bool ignore_errors; /* continue execution after package failures  */
} UPO_Flags;


/* ──────────────────────────────────────────────────────────────────────────
 * Route Batch
 *
 * Packages grouped by manager after routing.
 *
 * One batch corresponds to one process invocation.
 *
 * packages[] stores pointers into UPO_Command.packages[].
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {
    char                manager_id[UPO_MANAGER_ID_MAX];
    UPO_PackageRequest *packages[UPO_MAX_PACKAGES];
    size_t              count;
} UPO_RouteBatch;


/* ──────────────────────────────────────────────────────────────────────────
 * Command Object
 *
 * Normalized command structure after CLI parsing.
 *
 * batches[] is filled only by the orchestrator.
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    UPO_Operation      operation;

    UPO_PackageRequest packages[UPO_MAX_PACKAGES];
    size_t             package_count;

    UPO_Flags          flags;

    UPO_RouteBatch     batches[UPO_MAX_PACKAGES];
    size_t             batch_count;

} UPO_Command;


/* ──────────────────────────────────────────────────────────────────────────
 * API
 * ────────────────────────────────────────────────────────────────────────── */

/* Initialize a command structure. Must be called first. */
void        upo_command_init(UPO_Command *cmd);


/*
 * Add a package request.
 *
 * Performs:
 *   • validation
 *   • normalization
 *
 * On failure the command remains unchanged.
 */
UPO_Result  upo_command_add_package(
    UPO_Command *cmd,
    const char  *name,
    const char  *manager_id
);


/*
 * Remove duplicate package requests.
 *
 * Duplicates require BOTH name and manager_id to match.
 */
void        upo_command_dedup(UPO_Command *cmd);


/*
 * Validate structural correctness of the command.
 *
 * Checks operation constraints and package counts.
 */
UPO_Result  upo_command_validate(const UPO_Command *cmd);


/* Convert operation enum to a readable string. */
const char *upo_operation_str(UPO_Operation op);


/* Print a debug representation of the command to stderr. */
void        upo_command_debug_print(const UPO_Command *cmd);


#endif /* UPO_CORE_COMMAND_H */