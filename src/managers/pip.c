#define _POSIX_C_SOURCE 200809L
/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/managers/pip.c
 * purpose : Build UPO_ExecSpec for pip operations + package probes
 *
 * probe_package   — pip index versions <pkg>   (registry check, PyPI)
 * probe_installed — pip show <pkg>             (local install check)
 */
#include "core/registry.h"
#include "core/command.h"
#include "platform/process.h"
#include "core/error.h"
#include <stddef.h>
#include <string.h>

#define PIP_TIMEOUT_MS       120000
#define PIP_PROBE_TIMEOUT_MS   8000

/* ── probe_package (registry check) ─────────────────────────── */
UPO_Result upo_pip_probe_package(const char *package_name,
                                 const char *binary_path,
                                 bool       *found_out)
{
    if (!package_name || !binary_path || !found_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null argument");
    *found_out = false;

    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    spec.argv[0] = binary_path;
    spec.argv[1] = "index";
    spec.argv[2] = "versions";
    spec.argv[3] = package_name;
    spec.argv[4] = NULL;

    strncpy(spec.stdout_path, "/dev/null", sizeof(spec.stdout_path) - 1);
    strncpy(spec.stderr_path, "/dev/null", sizeof(spec.stderr_path) - 1);

    spec.timeout_ms        = PIP_PROBE_TIMEOUT_MS;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;

    UPO_ExecResult result;
    UPO_Result r = upo_process_exec(&spec, &result);
    if (!r.ok) return r;

    *found_out = (!result.timed_out &&
                  !result.signal_killed &&
                  result.exit_code == 0);
    return UPO_OK();
}

/* ── probe_installed (local install check) ───────────────────── */
UPO_Result upo_pip_probe_installed(const char *package_name,
                                   const char *binary_path,
                                   bool       *installed_out)
{
    if (!package_name || !binary_path || !installed_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null argument");
    *installed_out = false;

    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    spec.argv[0] = binary_path;
    spec.argv[1] = "show";
    spec.argv[2] = package_name;
    spec.argv[3] = NULL;

    strncpy(spec.stdout_path, "/dev/null", sizeof(spec.stdout_path) - 1);
    strncpy(spec.stderr_path, "/dev/null", sizeof(spec.stderr_path) - 1);

    spec.timeout_ms        = PIP_PROBE_TIMEOUT_MS;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;

    UPO_ExecResult result;
    UPO_Result r = upo_process_exec(&spec, &result);
    if (!r.ok) return r;

    *installed_out = (!result.timed_out &&
                      !result.signal_killed &&
                      result.exit_code == 0);
    return UPO_OK();
}

/* ── build_spec ──────────────────────────────────────────────── */
UPO_Result upo_pip_build_spec(
    const UPO_Command *cmd,
    const UPO_RouteBatch *batch,
    const char *binary_path,
    UPO_ExecSpec *spec_out)
{
    if (!cmd || !batch || !binary_path || !spec_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null argument");
    if (binary_path[0] == '\0')
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "empty binary_path");
    if (batch->count == 0)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "empty package batch");

    upo_exec_spec_init(spec_out);
    size_t argc = 0;

    spec_out->argv[argc++] = binary_path;

    switch (cmd->operation) {
        case UPO_OP_INSTALL:
            spec_out->argv[argc++] = "install";
            break;
        case UPO_OP_REMOVE:
            spec_out->argv[argc++] = "uninstall";
            if (argc >= UPO_MAX_ARGS - 1)
                return UPO_FAIL(UPO_ERR_INTERNAL, "argv overflow");
            spec_out->argv[argc++] = "-y";
            break;
        case UPO_OP_UPDATE:
            spec_out->argv[argc++] = "install";
            if (argc >= UPO_MAX_ARGS - 1)
                return UPO_FAIL(UPO_ERR_INTERNAL, "argv overflow");
            spec_out->argv[argc++] = "--upgrade";
            break;
        default:
            return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                            "unsupported operation for pip");
    }

    for (size_t i = 0; i < batch->count; i++) {
        if (argc >= UPO_MAX_ARGS - 1)
            return UPO_FAIL(UPO_ERR_INTERNAL, "argv overflow");
        spec_out->argv[argc++] = batch->packages[i]->name;
    }

    spec_out->argv[argc] = NULL;
    spec_out->timeout_ms        = PIP_TIMEOUT_MS;
    spec_out->flags.dry_run     = cmd->flags.dry_run;
    spec_out->flags.inherit_env = true;
    spec_out->flags.search_path = false;
    return UPO_OK();
}