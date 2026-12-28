#define _POSIX_C_SOURCE 200809L
/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/managers/cargo.c
 * purpose : Build UPO_ExecSpec for cargo operations + package probes
 *
 * probe_package   — cargo search --limit 1 <pkg>  (registry check)
 * probe_installed — cargo install --list           (local install check)
 *                   parses stdout for package name
 */
#include "core/registry.h"
#include "core/command.h"
#include "platform/process.h"
#include "core/error.h"
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#define CARGO_TIMEOUT_MS       120000
#define CARGO_PROBE_TIMEOUT_MS   8000

/* ── probe_package (registry check) ─────────────────────────── */
UPO_Result upo_cargo_probe_package(const char *package_name,
                                   const char *binary_path,
                                   bool       *found_out)
{
    if (!package_name || !binary_path || !found_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null argument");
    *found_out = false;

    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    spec.argv[0] = binary_path;
    spec.argv[1] = "search";
    spec.argv[2] = "--limit";
    spec.argv[3] = "1";
    spec.argv[4] = package_name;
    spec.argv[5] = NULL;

    strncpy(spec.stdout_path, "/dev/null", sizeof(spec.stdout_path) - 1);
    strncpy(spec.stderr_path, "/dev/null", sizeof(spec.stderr_path) - 1);

    spec.timeout_ms        = CARGO_PROBE_TIMEOUT_MS;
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
/*
 * cargo install --list outputs lines like:
 *   ripgrep v13.0.0:
 *       rg
 *   bat v0.24.0:
 *       bat
 *
 * We capture stdout to a temp file and grep for "<package_name> v"
 * at the start of a line.
 */
UPO_Result upo_cargo_probe_installed(const char *package_name,
                                     const char *binary_path,
                                     bool       *installed_out)
{
    if (!package_name || !binary_path || !installed_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null argument");
    *installed_out = false;

    char tmp[] = "/tmp/upo_cargo_XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0)
        return UPO_FAIL(UPO_ERR_INTERNAL, "mkstemp failed");
    close(fd);

    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    spec.argv[0] = binary_path;
    spec.argv[1] = "install";
    spec.argv[2] = "--list";
    spec.argv[3] = NULL;

    strncpy(spec.stdout_path, tmp, sizeof(spec.stdout_path) - 1);
    strncpy(spec.stderr_path, "/dev/null", sizeof(spec.stderr_path) - 1);

    spec.timeout_ms        = CARGO_PROBE_TIMEOUT_MS;
    spec.flags.inherit_env = true;
    spec.flags.search_path = false;

    UPO_ExecResult result;
    UPO_Result r = upo_process_exec(&spec, &result);

    if (!r.ok || result.timed_out || result.signal_killed ||
        result.exit_code != 0) {
        unlink(tmp);
        return r.ok ? UPO_OK() : r;
    }

    /* scan output for "<package_name> v" at start of line */
    FILE *f = fopen(tmp, "r");
    unlink(tmp);

    if (!f)
        return UPO_FAIL(UPO_ERR_INTERNAL, "failed to read cargo list output");

    char line[512];
    size_t pkg_len = strlen(package_name);

    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, package_name, pkg_len) == 0 &&
            line[pkg_len] == ' ' && line[pkg_len + 1] == 'v') {
            *installed_out = true;
            break;
        }
    }

    fclose(f);
    return UPO_OK();
}

/* ── build_spec ──────────────────────────────────────────────── */
UPO_Result upo_cargo_build_spec(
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
            break;
        case UPO_OP_UPDATE:
            spec_out->argv[argc++] = "install";
            if (argc >= UPO_MAX_ARGS - 1)
                return UPO_FAIL(UPO_ERR_INTERNAL, "argv overflow");
            spec_out->argv[argc++] = "--force";
            break;
        default:
            return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                            "unsupported operation for cargo");
    }

    for (size_t i = 0; i < batch->count; i++) {
        if (argc >= UPO_MAX_ARGS - 1)
            return UPO_FAIL(UPO_ERR_INTERNAL, "argv overflow");
        spec_out->argv[argc++] = batch->packages[i]->name;
    }

    spec_out->argv[argc] = NULL;
    spec_out->timeout_ms        = CARGO_TIMEOUT_MS;
    spec_out->flags.dry_run     = cmd->flags.dry_run;
    spec_out->flags.inherit_env = true;
    spec_out->flags.search_path = false;
    return UPO_OK();
}