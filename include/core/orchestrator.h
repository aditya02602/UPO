#ifndef UPO_CORE_ORCHESTRATOR_H
#define UPO_CORE_ORCHESTRATOR_H

/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/core/orchestrator.h
 * purpose : Execution pipeline for routed commands.
 *
 * The orchestrator executes batches produced by upo_registry_route().
 *
 * Execution pipeline per batch:
 *
 *   1. registry lookup
 *   2. build execution spec
 *   3. validate execution spec
 *   4. spawn process
 *   5. record execution result
 *
 * Partial failure behaviour:
 *
 *   cmd->flags.ignore_errors
 *
 *     false → fail fast
 *     true  → run all batches and collect results
 *
 * dry_run behaviour:
 *
 *   dry_run propagates into every UPO_ExecSpec.
 *   The process layer handles dry-run printing instead of execution.
 *
 * Thread safety:
 *
 *   This module is NOT thread-safe for a shared UPO_Command.
 */

#include "core/error.h"
#include "core/command.h"
#include "core/registry.h"
#include "platform/process.h"

#include <stddef.h>
#include <stdbool.h>


/* ──────────────────────────────────────────────────────────────────────────
 * Batch execution result
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    char           manager_id[UPO_MANAGER_ID_MAX];

    size_t         package_count;

    UPO_ExecResult exec_result;

    bool           spec_built;
    bool           spec_valid;
    bool           executed;
    bool           succeeded;

    UPO_Error      err;

} UPO_BatchResult;


/* ──────────────────────────────────────────────────────────────────────────
 * Orchestration result
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    UPO_BatchResult batch_results[UPO_MAX_PACKAGES];

    size_t          batch_count;
    size_t          total_batches;

    size_t          succeeded_count;
    size_t          failed_count;

    bool            stopped_early;
    bool            dry_run;

} UPO_OrchResult;


/* ──────────────────────────────────────────────────────────────────────────
 * API
 * ────────────────────────────────────────────────────────────────────────── */


/* Initialize an orchestration result structure */
void upo_orch_result_init(UPO_OrchResult *result);


/*
 * Execute routed command batches.
 *
 * Preconditions:
 *
 *   upo_command_validate(cmd)
 *   upo_registry_route(registry, cmd)
 *   upo_registry_init(...)
 *
 * Returns:
 *
 *   UPO_OK() → orchestration completed
 *   UPO_FAIL() → infrastructure failure
 */

UPO_Result upo_orchestrator_exec(
    const UPO_Registry *registry,
    UPO_Command        *cmd,
    UPO_OrchResult     *result_out
);


/*
 * Debug helper for printing orchestration results.
 */

void upo_orch_result_debug_print(
    const UPO_OrchResult *result
);

#endif /* UPO_CORE_ORCHESTRATOR_H */