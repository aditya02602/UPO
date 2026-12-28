#define _POSIX_C_SOURCE 200809L

/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/cli/cli.c
 * purpose : CLI driver — parse, route, prompt, execute
 *
 * Routing flow for install/update/remove without explicit --manager:
 *
 *   upo_registry_check_all()
 *       → collects UPO_PackageMatch[] for every manager
 *
 *   for each package:
 *       candidates = matches where available=true AND has_package=true
 *       warnings   = matches where available=false AND has_package=true
 *
 *       For each candidate, run local probe to set already_installed.
 *       Sort candidates: system managers (priority<=10) first.
 *
 *       candidates == 0 AND warnings > 0
 *           → print warnings, error: no available manager
 *
 *       candidates == 0 AND warnings == 0
 *           → error: package not found anywhere
 *
 *       ALL candidates already_installed
 *           → print "already installed" message, skip install, exit 0
 *
 *       candidates == 1
 *           → route silently (show already_installed note if applicable)
 *
 *       candidates > 1
 *           → disambiguation prompt with already_installed labels
 *           → system managers listed first
 */

#include "cli/cli.h"
#include "cli/parser.h"

#include "core/command.h"
#include "core/registry.h"
#include "core/orchestrator.h"
#include "core/error.h"

#include "platform/os_detect.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* formatter functions implemented in formatter.c */
void upo_format_result(const UPO_OrchResult *result, const UPO_Command *cmd);
void upo_format_error(const char *message);


/* ──────────────────────────────────────────────────────────────────────────
 * Internal — run probe_installed for each candidate to set already_installed
 * ────────────────────────────────────────────────────────────────────────── */

static void
check_already_installed(const UPO_PackageMatch *candidates[],
                         size_t cand_count,
                         const char *package_name)
{
    for (size_t i = 0; i < cand_count; i++) {
        /* cast away const to set already_installed — safe, we own matches[] */
        UPO_PackageMatch *m = (UPO_PackageMatch *)candidates[i];
        m->already_installed = false;

        if (!m->def->probe_installed)
            continue;

        bool installed = false;
        UPO_Result r = m->def->probe_installed(package_name,
                                               m->def->binary_path,
                                               &installed);
        if (r.ok)
            m->already_installed = installed;
    }
}


/* ──────────────────────────────────────────────────────────────────────────
 * Internal — sort candidates: system managers (priority<=10) first
 * Uses insertion sort — candidate count is tiny (<=7).
 * ────────────────────────────────────────────────────────────────────────── */

static void
sort_candidates_system_first(const UPO_PackageMatch *candidates[],
                              size_t cand_count)
{
    for (size_t i = 1; i < cand_count; i++) {
        const UPO_PackageMatch *key = candidates[i];
        size_t j = i;
        while (j > 0 &&
               candidates[j-1]->def->os_priority >
               key->def->os_priority)
        {
            candidates[j] = candidates[j-1];
            j--;
        }
        candidates[j] = key;
    }
}


/* ──────────────────────────────────────────────────────────────────────────
 * Internal — smart routing for a single package
 *
 * Returns:
 *   UPO_OK()   — manager_id set, proceed with routing
 *   UPO_FAIL(UPO_ERR_MANAGER_NOT_FOUND) — no manager found
 *   UPO_FAIL(UPO_ERR_ALREADY_INSTALLED) — all candidates already installed
 *   UPO_FAIL(UPO_ERR_INTERNAL)          — I/O error reading prompt
 * ────────────────────────────────────────────────────────────────────────── */

/* Special sentinel: all candidates already installed — not a real error */
#define UPO_ERR_ALREADY_INSTALLED UPO_ERR_INVALID_ARGUMENT

static UPO_Result
smart_route_package(const UPO_Registry *registry,
                    UPO_PackageRequest *pkg,
                    UPO_Operation op,
                    bool *already_installed_out)
{
    *already_installed_out = false;

    UPO_PackageMatch matches[UPO_MAX_PACKAGE_MATCHES];
    size_t match_count = 0;

    UPO_Result r = upo_registry_check_all(registry,
                                          pkg->name,
                                          op,
                                          matches,
                                          &match_count);
    if (!r.ok) return r;

    /* split into candidates and warnings */
    const UPO_PackageMatch *candidates[UPO_MAX_PACKAGE_MATCHES];
    const UPO_PackageMatch *warnings[UPO_MAX_PACKAGE_MATCHES];
    size_t cand_count = 0;
    size_t warn_count = 0;

    for (size_t i = 0; i < match_count; i++) {
        const UPO_PackageMatch *m = &matches[i];
        if (!m->has_package) continue;
        if (m->available)
            candidates[cand_count++] = m;
        else
            warnings[warn_count++] = m;
    }

    /* ── warn about uninstalled managers that have the package ── */
    for (size_t i = 0; i < warn_count; i++) {
        const UPO_ManagerDef *def = warnings[i]->def;
        if (def->install_hint[0] != '\0') {
            fprintf(stderr,
                "upo: warning: '%s' was found on %s [%s] but it is not installed\n"
                "              install it first: upo install %s\n",
                pkg->name,
                def->display_name,
                def->ecosystem_label,
                def->install_hint);
        } else {
            fprintf(stderr,
                "upo: warning: '%s' was found on %s [%s] but it is not installed\n",
                pkg->name,
                def->display_name,
                def->ecosystem_label);
        }
    }

    /* ── no candidates ── */
    if (cand_count == 0) {
        if (warn_count > 0)
            return UPO_FAIL(UPO_ERR_MANAGER_NOT_FOUND,
                            "no available manager can install this package");
        return UPO_FAIL(UPO_ERR_MANAGER_NOT_FOUND,
                        "package not found in any manager");
    }

    /* ── check local install state for each candidate ──
     * Only for install/update — for remove, locally installed = valid
     * removal target, not a reason to skip. */
    if (op == UPO_OP_INSTALL || op == UPO_OP_UPDATE)
        check_already_installed(candidates, cand_count, pkg->name);

    /* ── sort: system managers first ── */
    sort_candidates_system_first(candidates, cand_count);

    /* ── check if ALL candidates are already installed (install/update only) ── */
    if (op == UPO_OP_INSTALL || op == UPO_OP_UPDATE) {
        size_t installed_count = 0;
        for (size_t i = 0; i < cand_count; i++)
            if (candidates[i]->already_installed)
                installed_count++;

        if (installed_count == cand_count) {
            fprintf(stdout, "upo: '%s' is already installed via:\n", pkg->name);
            for (size_t i = 0; i < cand_count; i++) {
                fprintf(stdout,
                    "  %-24s [%s]\n",
                    candidates[i]->def->display_name,
                    candidates[i]->def->ecosystem_label);
            }
            fprintf(stdout, "upo: nothing to do\n");
            *already_installed_out = true;
            return UPO_OK();
        }
    }

    /* ── exactly one candidate — silent route ── */
    if (cand_count == 1) {
        if ((op == UPO_OP_INSTALL || op == UPO_OP_UPDATE) &&
             candidates[0]->already_installed) {
            fprintf(stdout,
                "upo: '%s' is already installed via %s [%s]\n",
                pkg->name,
                candidates[0]->def->display_name,
                candidates[0]->def->ecosystem_label);
            fprintf(stdout, "upo: nothing to do\n");
            *already_installed_out = true;
            return UPO_OK();
        }
        snprintf(pkg->manager_id,
                 sizeof(pkg->manager_id),
                 "%s", candidates[0]->def->id);
        pkg->confidence = UPO_ROUTE_PROBED;
        return UPO_OK();
    }

    /* ── multiple candidates — disambiguation prompt ── */
    fprintf(stdout,
        "upo: '%s' found in multiple managers:\n",
        pkg->name);

    for (size_t i = 0; i < cand_count; i++) {
        if ((op == UPO_OP_INSTALL || op == UPO_OP_UPDATE) &&
             candidates[i]->already_installed) {
            fprintf(stdout,
                "  [%zu] %-24s [%s]  (already installed)\n",
                i + 1,
                candidates[i]->def->display_name,
                candidates[i]->def->ecosystem_label);
        } else {
            fprintf(stdout,
                "  [%zu] %-24s [%s]\n",
                i + 1,
                candidates[i]->def->display_name,
                candidates[i]->def->ecosystem_label);
        }
    }

    fprintf(stdout, "Select manager (1-%zu): ", cand_count);
    fflush(stdout);

    char line[16];
    if (!fgets(line, sizeof(line), stdin)) {
        fprintf(stderr, "\n");
        return UPO_FAIL(UPO_ERR_INTERNAL, "failed to read selection");
    }

    char *endptr = NULL;
    long choice = strtol(line, &endptr, 10);

    if (endptr == line || choice < 1 || (size_t)choice > cand_count) {
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                        "invalid manager selection");
    }

    snprintf(pkg->manager_id,
             sizeof(pkg->manager_id),
             "%s", candidates[(size_t)choice - 1]->def->id);
    pkg->confidence = UPO_ROUTE_PROBED;
    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * Internal — check whether smart routing applies
 * ────────────────────────────────────────────────────────────────────────── */

static bool
needs_smart_routing(const UPO_Command *cmd)
{
    if (cmd->operation != UPO_OP_INSTALL &&
        cmd->operation != UPO_OP_UPDATE  &&
        cmd->operation != UPO_OP_REMOVE)
        return false;

    for (size_t i = 0; i < cmd->package_count; i++)
        if (cmd->packages[i].manager_id[0] == '\0')
            return true;

    return false;
}


/* ──────────────────────────────────────────────────────────────────────────
 * CLI entry point
 * ────────────────────────────────────────────────────────────────────────── */

int upo_cli_run(int argc, const char *argv[])
{
    /* ── Parse arguments ───────────────────────────────────── */

    UPO_Command cmd;
    UPO_ParseResult parse_result;

    upo_parse_result_init(&parse_result);
    upo_command_init(&cmd);

    upo_parse_args(argc, argv, &cmd, &parse_result);

    switch (parse_result.kind)
    {
        case UPO_PARSE_HELP:
            printf("%s", upo_parse_help_text());
            return UPO_EXIT_OK;

        case UPO_PARSE_VERSION:
            printf("%s\n", upo_parse_version_text());
            return UPO_EXIT_OK;

        case UPO_PARSE_ERROR:
            upo_format_error(parse_result.message);
            return UPO_EXIT_USAGE;

        case UPO_PARSE_OK:
            break;
    }

    /* ── Validate command ─────────────────────────────────── */

    UPO_Result res = upo_command_validate(&cmd);

    if (!res.ok)
    {
        upo_format_error(res.err.message);
        return UPO_EXIT_USAGE;
    }

    /* ── Detect system managers ───────────────────────────── */

    UPO_DetectionResult detection;

    res = upo_managers_detect(&detection);

    if (!res.ok)
    {
        fprintf(stderr,
                "upo: detection failed: %s\n",
                res.err.message);
        return UPO_EXIT_INTERNAL;
    }

    /* ── Initialize registry ─────────────────────────────── */

    UPO_Registry registry;

    res = upo_registry_init(&registry, &detection);

    if (!res.ok)
    {
        fprintf(stderr,
                "upo: registry initialization failed: %s\n",
                res.err.message);
        return UPO_EXIT_INTERNAL;
    }

    /* ── Smart routing (install/update/remove, no explicit manager) ── */

    if (needs_smart_routing(&cmd))
    {
        bool all_already_installed = true;
        bool any_needs_routing = false;

        for (size_t i = 0; i < cmd.package_count; i++)
        {
            UPO_PackageRequest *pkg = &cmd.packages[i];

            if (pkg->manager_id[0] != '\0')
                continue;

            bool already = false;
            res = smart_route_package(&registry, pkg,
                                      cmd.operation, &already);

            if (!res.ok)
            {
                upo_format_error(res.err.message);
                return UPO_EXIT_USAGE;
            }

            if (already)
                ; /* already_installed — skip this package */
            else {
                all_already_installed = false;
                any_needs_routing = true;
            }
        }

        /* if every package was already installed, exit cleanly */
        if (!any_needs_routing && all_already_installed)
            return UPO_EXIT_OK;
    }

    /* ── Route packages to managers (batching) ───────────── */

    res = upo_registry_route(&registry, &cmd);

    if (!res.ok)
    {
        upo_format_error(res.err.message);
        return UPO_EXIT_USAGE;
    }

    /* ── Execute orchestration ───────────────────────────── */

    UPO_OrchResult orch_result;

    upo_orch_result_init(&orch_result);

    res = upo_orchestrator_exec(
            &registry,
            &cmd,
            &orch_result);

    if (!res.ok)
    {
        fprintf(stderr,
                "upo: execution failure: %s\n",
                res.err.message);
        return UPO_EXIT_INTERNAL;
    }

    /* ── Format output ───────────────────────────────────── */

    upo_format_result(&orch_result, &cmd);

    /* ── Exit code ───────────────────────────────────────── */

    if (orch_result.failed_count > 0)
        return UPO_EXIT_FAIL;

    return UPO_EXIT_OK;
}