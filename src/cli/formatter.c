#define _POSIX_C_SOURCE 200809L

/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/cli/formatter.c
 * purpose : Human-readable CLI output formatting.
 *
 * Design goals:
 *
 *   • predictable output suitable for scripts
 *   • no colour codes (CI friendly)
 *   • stdout for normal output
 *   • stderr for errors
 */

#include "core/orchestrator.h"
#include "core/command.h"

#include <stdio.h>
#include <stddef.h>

/* ──────────────────────────────────────────────────────────────
 * PUBLIC — format orchestration result
 * ────────────────────────────────────────────────────────────── */

void upo_format_result(
        const UPO_OrchResult *result,
        const UPO_Command *cmd)
{
    if (!result || !cmd)
        return;

    const char *operation = upo_operation_str(cmd->operation);

    /* ── dry-run notice ───────────────────────────────────── */

    if (result->dry_run)
        printf("[dry-run] no changes were made\n");

    /* ── batch results ────────────────────────────────────── */

    for (size_t i = 0; i < result->batch_count; i++)
    {
        const UPO_BatchResult *br = &result->batch_results[i];

        if (br->succeeded)
        {
            printf("[%s] %s succeeded",
                   br->manager_id,
                   operation);

            if (br->package_count > 0)
            {
                printf(" (%zu package%s)",
                       br->package_count,
                       br->package_count == 1 ? "" : "s");
            }

            printf("\n");
            continue;
        }

        /* infrastructure errors */

        if (!br->spec_built)
        {
            fprintf(stderr,
                    "[%s] error: failed to build command: %s\n",
                    br->manager_id,
                    br->err.message);
            continue;
        }

        if (!br->spec_valid)
        {
            fprintf(stderr,
                    "[%s] error: invalid command specification: %s\n",
                    br->manager_id,
                    br->err.message);
            continue;
        }

        if (!br->executed)
        {
            fprintf(stderr,
                    "[%s] error: failed to launch process: %s\n",
                    br->manager_id,
                    br->err.message);
            continue;
        }

        /* runtime errors */

        if (br->exec_result.timed_out)
        {
            fprintf(stderr,
                    "[%s] error: command timed out\n",
                    br->manager_id);
            continue;
        }

        if (br->exec_result.signal_killed)
        {
            fprintf(stderr,
                    "[%s] error: command killed by signal %d\n",
                    br->manager_id,
                    br->exec_result.signal_num);
            continue;
        }

        /* package manager failure */

        fprintf(stderr,
                "[%s] %s failed (exit code %d)\n",
                br->manager_id,
                operation,
                br->exec_result.exit_code);
    }

    /* ── summary line ─────────────────────────────────────── */

    printf("\n[upo] %zu batch%s executed — %zu succeeded, %zu failed\n",
           result->batch_count,
           result->batch_count == 1 ? "" : "es",
           result->succeeded_count,
           result->failed_count);

    /* fail-fast notice */

    if (result->stopped_early)
    {
        fprintf(stderr,
                "[upo] stopped early — %zu of %zu batches executed\n",
                result->batch_count,
                result->total_batches);
    }
}

/* ──────────────────────────────────────────────────────────────
 * PUBLIC — format CLI error
 * ────────────────────────────────────────────────────────────── */

void upo_format_error(const char *message)
{
    if (!message || !message[0])
        return;

    fprintf(stderr, "upo: error: %s\n", message);
    fprintf(stderr, "Try 'upo --help' for usage.\n");
}