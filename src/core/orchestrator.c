#define _POSIX_C_SOURCE 200809L

/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/core/orchestrator.c
 * purpose : Execute routed command batches
 */

#include "core/orchestrator.h"

#include <stdio.h>
#include <string.h>


/* ──────────────────────────────────────────────────────────────────────────
 * Result initialization
 * ────────────────────────────────────────────────────────────────────────── */

void upo_orch_result_init(UPO_OrchResult *result)
{
    if (!result)
        return;

    memset(result, 0, sizeof(*result));
}


/* ──────────────────────────────────────────────────────────────────────────
 * Main execution pipeline
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result
upo_orchestrator_exec(const UPO_Registry *registry,
                      UPO_Command *cmd,
                      UPO_OrchResult *result_out)
{
    if (!registry)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null registry");

    if (!cmd)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null command");

    if (!result_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null result");

    upo_orch_result_init(result_out);

    result_out->total_batches = cmd->batch_count;
    result_out->dry_run = cmd->flags.dry_run;

    for (size_t i = 0; i < cmd->batch_count; i++) {

        UPO_RouteBatch  *batch = &cmd->batches[i];
        UPO_BatchResult *br    = &result_out->batch_results[i];

        memset(br, 0, sizeof(*br));

        snprintf(br->manager_id,
                 sizeof(br->manager_id),
                 "%s",
                 batch->manager_id);

        br->package_count = batch->count;

        /* ── lookup manager ───────────────────────────────────────── */

        const UPO_ManagerDef *def = NULL;

        UPO_Result r =
            upo_registry_find(registry, batch->manager_id, &def);

        if (!r.ok) {

            br->err = r.err;
            result_out->failed_count++;
            result_out->batch_count++;

            if (!cmd->flags.ignore_errors) {
                result_out->stopped_early = true;
                return r;
            }

            continue;
        }

        /* ── build exec spec ───────────────────────────────────────── */

        UPO_ExecSpec spec;
        upo_exec_spec_init(&spec);

        r = def->build_spec(cmd, batch, def->binary_path, &spec);

        br->spec_built = r.ok;

        if (!r.ok) {

            br->err = r.err;
            result_out->failed_count++;
            result_out->batch_count++;

            if (!cmd->flags.ignore_errors) {
                result_out->stopped_early = true;
                return UPO_OK();
            }

            continue;
        }

        /* ── validate exec spec ───────────────────────────────────── */

        r = upo_exec_spec_validate(&spec);

        br->spec_valid = r.ok;

        if (!r.ok) {

            br->err = r.err;
            result_out->failed_count++;
            result_out->batch_count++;

            if (!cmd->flags.ignore_errors) {
                result_out->stopped_early = true;
                return UPO_OK();
            }

            continue;
        }

        /* ── execute process ─────────────────────────────────────── */

        UPO_ExecResult exec_result;
        memset(&exec_result, 0, sizeof(exec_result));

        r = upo_process_exec(&spec, &exec_result);

        br->executed = r.ok;
        br->exec_result = exec_result;

        if (!r.ok) {

            br->err = r.err;
            result_out->failed_count++;
            result_out->batch_count++;

            if (!cmd->flags.ignore_errors) {
                result_out->stopped_early = true;
                return r;
            }

            continue;
        }

        /* ── determine success ───────────────────────────────────── */

        br->succeeded =
            (!exec_result.timed_out &&
             !exec_result.signal_killed &&
              exec_result.exit_code == 0);

        if (br->succeeded)
            result_out->succeeded_count++;
        else
            result_out->failed_count++;

        result_out->batch_count++;

        /* ── fail-fast logic ─────────────────────────────────────── */

        if (!br->succeeded && !cmd->flags.ignore_errors) {

            result_out->stopped_early =
                (i + 1 < cmd->batch_count);

            break;
        }
    }

    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * Debug printing
 * ────────────────────────────────────────────────────────────────────────── */

void upo_orch_result_debug_print(const UPO_OrchResult *result)
{
    if (!result) {
        fprintf(stderr, "[upo orchestrator] (null)\n");
        return;
    }

    fprintf(stderr,
        "[upo orchestrator] batches=%zu/%zu succeeded=%zu failed=%zu "
        "stopped_early=%s dry_run=%s\n",
        result->batch_count,
        result->total_batches,
        result->succeeded_count,
        result->failed_count,
        result->stopped_early ? "yes" : "no",
        result->dry_run ? "yes" : "no");

    for (size_t i = 0; i < result->batch_count; i++) {

        const UPO_BatchResult *br = &result->batch_results[i];

        fprintf(stderr,
            "  [%02zu] manager=%-8s pkgs=%zu built=%s valid=%s "
            "exec=%s success=%s exit=%d timeout=%s signal=%s\n",
            i,
            br->manager_id,
            br->package_count,
            br->spec_built ? "yes" : "no",
            br->spec_valid ? "yes" : "no",
            br->executed ? "yes" : "no",
            br->succeeded ? "yes" : "no",
            br->exec_result.exit_code,
            br->exec_result.timed_out ? "yes" : "no",
            br->exec_result.signal_killed ? "yes" : "no");

        if (br->err.code != UPO_ERR_NONE) {
            fprintf(stderr,
                "       error=%d message=\"%s\"\n",
                br->err.code,
                br->err.message);
        }
    }
}