#define _POSIX_C_SOURCE 200809L
/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/managers/apt.c
 * purpose : Build UPO_ExecSpec for apt operations + package probes
 *
 * probe_package   — apt-cache show <pkg>     (registry check)
 * probe_installed — dpkg -s <pkg>            (local install check)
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

#define APT_TIMEOUT_MS       120000
#define APT_PROBE_TIMEOUT_MS   5000

/* ── probe_package (registry check) ─────────────────────────── */
UPO_Result upo_apt_probe_package(const char *package_name,
                                 const char *binary_path,
                                 bool       *found_out)
{
    if (!package_name || !binary_path || !found_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null argument");
    *found_out = false;

    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    static const char *apt_cache = "apt-cache";
    spec.argv[0] = apt_cache;
    spec.argv[1] = "show";
    spec.argv[2] = package_name;
    spec.argv[3] = NULL;

    strncpy(spec.stdout_path, "/dev/null", sizeof(spec.stdout_path) - 1);
    strncpy(spec.stderr_path, "/dev/null", sizeof(spec.stderr_path) - 1);

    spec.timeout_ms        = APT_PROBE_TIMEOUT_MS;
    spec.flags.inherit_env = true;
    spec.flags.search_path = true;

    UPO_ExecResult result;
    UPO_Result r = upo_process_exec(&spec, &result);
    if (!r.ok) return r;

    *found_out = (!result.timed_out &&
                  !result.signal_killed &&
                  result.exit_code == 0);
    return UPO_OK();
}

/* ── probe_installed (local install check) ───────────────────── */
UPO_Result upo_apt_probe_installed(const char *package_name,
                                   const char *binary_path,
                                   bool       *installed_out)
{
    if (!package_name || !binary_path || !installed_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null argument");
    *installed_out = false;

    (void)binary_path;

    /*
     * dpkg -s returns exit 0 even for removed-but-not-purged packages.
     * dpkg-query -W with showformat checks actual install status accurately.
     * Exit 0 + output "install ok installed" = truly installed.
     * Exit 1 = not installed or unknown package.
     */
    char tmp[] = "/tmp/upo_apt_XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0)
        return UPO_FAIL(UPO_ERR_INTERNAL, "mkstemp failed");
    close(fd);

    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    spec.argv[0] = "dpkg-query";
    spec.argv[1] = "-W";
    spec.argv[2] = "--showformat=${Status}";
    spec.argv[3] = package_name;
    spec.argv[4] = NULL;

    strncpy(spec.stdout_path, tmp, sizeof(spec.stdout_path) - 1);
    strncpy(spec.stderr_path, "/dev/null", sizeof(spec.stderr_path) - 1);

    spec.timeout_ms        = APT_PROBE_TIMEOUT_MS;
    spec.flags.inherit_env = true;
    spec.flags.search_path = true;

    UPO_ExecResult result;
    UPO_Result r = upo_process_exec(&spec, &result);

    if (!r.ok || result.timed_out || result.signal_killed ||
        result.exit_code != 0) {
        unlink(tmp);
        return r.ok ? UPO_OK() : r;
    }

    /* read status string and check for "install ok installed" */
    FILE *f = fopen(tmp, "r");
    unlink(tmp);

    if (!f) return UPO_FAIL(UPO_ERR_INTERNAL, "failed to read dpkg-query output");

    char status[64] = {0};
    size_t n = fread(status, 1, sizeof(status) - 1, f);
    fclose(f);
    status[n] = '\0';

    *installed_out = (strncmp(status, "install ok installed", 20) == 0);
    return UPO_OK();
}

/* ── build_spec ──────────────────────────────────────────────── */
UPO_Result upo_apt_build_spec(
    const UPO_Command *cmd,
    const UPO_RouteBatch *batch,
    const char *binary_path,
    UPO_ExecSpec *spec_out)
{
    if (!cmd || !batch || !binary_path || !spec_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null argument");
    if (binary_path[0] == '\0')
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "empty binary_path");

    upo_exec_spec_init(spec_out);
    size_t argc = 0;

    spec_out->argv[argc++] = binary_path;

    switch (cmd->operation) {
        case UPO_OP_INSTALL:
        case UPO_OP_UPDATE:
            spec_out->argv[argc++] = "install";
            break;
        case UPO_OP_REMOVE:
            spec_out->argv[argc++] = "remove";
            break;
        case UPO_OP_UPGRADE_ALL:
            spec_out->argv[argc++] = "upgrade";
            break;
        default:
            return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                            "unsupported operation for apt");
    }

    if (cmd->flags.assume_yes) {
        if (argc >= UPO_MAX_ARGS - 1)
            return UPO_FAIL(UPO_ERR_INTERNAL, "argv overflow");
        spec_out->argv[argc++] = "-y";
    }

    if (cmd->operation != UPO_OP_UPGRADE_ALL) {
        for (size_t i = 0; i < batch->count; i++) {
            if (argc >= UPO_MAX_ARGS - 1)
                return UPO_FAIL(UPO_ERR_INTERNAL, "argv overflow");
            spec_out->argv[argc++] = batch->packages[i]->name;
        }
    }

    spec_out->argv[argc] = NULL;
    spec_out->timeout_ms        = APT_TIMEOUT_MS;
    spec_out->flags.dry_run     = cmd->flags.dry_run;
    spec_out->flags.inherit_env = true;
    spec_out->flags.search_path = false;
    return UPO_OK();
}