#define _POSIX_C_SOURCE 200809L

/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/platform/unix/http_unix.c
 * purpose : HTTP availability check via curl or wget
 *
 * Strategy:
 *   1. Resolve curl binary — use if available
 *   2. Resolve wget binary — use if curl not found
 *   3. Neither found      — return UPO_FAIL, caller uses subprocess probe
 *
 * curl invocation:
 *   curl -s -o /dev/null -w "%{http_code}" <url>
 *   Writes exactly the 3-digit HTTP status code to stdout.
 *   We capture stdout via a temp file and compare to "200".
 *
 * wget invocation:
 *   wget -q -O /dev/null <url>
 *   Exit code 0  → HTTP 200 (or redirect that resolved to 200)
 *   Exit code 8  → server error / 404
 *   Other codes  → network/config failure
 */

#include "platform/http.h"
#include "platform/path.h"
#include "platform/process.h"
#include "core/error.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>

#ifndef UPO_NULL_DEVICE
#define UPO_NULL_DEVICE "/dev/null"
#endif

#define HTTP_TIMEOUT_MS   8000
#define HTTP_STATUS_LEN   8      /* "200\0" with room to spare */
#define HTTP_URL_MAX      512


/* ──────────────────────────────────────────────────────────────────────────
 * Internal — locate curl or wget
 * ────────────────────────────────────────────────────────────────────────── */

static bool
find_http_tool(char *path_out, size_t path_len,
               bool *is_curl_out)
{
    UPO_ResolvedBinary rb;

    upo_path_resolve_binary("curl", &rb);
    if (rb.executable) {
        snprintf(path_out, path_len, "%s", rb.path);
        *is_curl_out = true;
        return true;
    }

    upo_path_resolve_binary("wget", &rb);
    if (rb.executable) {
        snprintf(path_out, path_len, "%s", rb.path);
        *is_curl_out = false;
        return true;
    }

    return false;
}


/* ──────────────────────────────────────────────────────────────────────────
 * Internal — check via curl
 *
 * curl -s -o /dev/null -w "%{http_code}" <url>
 * Stdout captured to temp file — contains "200", "404", etc.
 * ────────────────────────────────────────────────────────────────────────── */

static UPO_Result
check_with_curl(const char *curl_path,
                const char *url,
                bool *found_out)
{
    /* temp file to capture status code */
    char tmp[] = "/tmp/upo_http_XXXXXX";
    int fd = mkstemp(tmp);
    if (fd < 0)
        return UPO_FAIL(UPO_ERR_INTERNAL, "mkstemp failed for http check");
    close(fd);

    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    spec.argv[0] = curl_path;
    spec.argv[1] = "-s";
    spec.argv[2] = "-o";
    spec.argv[3] = "/dev/null";
    spec.argv[4] = "-w";
    spec.argv[5] = "%{http_code}";
    spec.argv[6] = url;
    spec.argv[7] = NULL;

    snprintf(spec.stdout_path, sizeof(spec.stdout_path), "%s", tmp);
    snprintf(spec.stderr_path, sizeof(spec.stderr_path), "%s", "/dev/null");

    spec.timeout_ms         = HTTP_TIMEOUT_MS;
    spec.flags.inherit_env  = true;
    spec.flags.search_path  = false;
    spec.flags.dry_run      = false;

    UPO_ExecResult exec_result;
    UPO_Result r = upo_process_exec(&spec, &exec_result);

    if (!r.ok) {
        unlink(tmp);
        return r;
    }

    /* read the captured status code */
    FILE *f = fopen(tmp, "r");
    unlink(tmp);

    if (!f)
        return UPO_FAIL(UPO_ERR_INTERNAL, "failed to read http status temp file");

    char status[HTTP_STATUS_LEN] = {0};
    size_t nread = fread(status, 1, sizeof(status) - 1, f);
    fclose(f);

    if (nread == 0) {
        *found_out = false;
        return UPO_OK();
    }

    status[nread] = '\0';
    *found_out = (strncmp(status, "200", 3) == 0);
    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * Internal — check via wget
 *
 * wget -q -O /dev/null <url>
 * Exit code 0 → 200, anything else → not found or error
 * ────────────────────────────────────────────────────────────────────────── */

static UPO_Result
check_with_wget(const char *wget_path,
                const char *url,
                bool *found_out)
{
    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    spec.argv[0] = wget_path;
    spec.argv[1] = "-q";
    spec.argv[2] = "-O";
    spec.argv[3] = "/dev/null";
    spec.argv[4] = url;
    spec.argv[5] = NULL;

    snprintf(spec.stderr_path, sizeof(spec.stderr_path), "%s", "/dev/null");

    spec.timeout_ms         = HTTP_TIMEOUT_MS;
    spec.flags.inherit_env  = true;
    spec.flags.search_path  = false;
    spec.flags.dry_run      = false;

    UPO_ExecResult exec_result;
    UPO_Result r = upo_process_exec(&spec, &exec_result);

    if (!r.ok)
        return r;

    *found_out = (exec_result.exit_code == 0);
    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * Public API
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result
upo_http_check(const char *url, bool *found_out)
{
    if (!url || url[0] == '\0')
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "empty url");
    if (!found_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null found_out");

    *found_out = false;

    char tool_path[UPO_MAX_PATH_LEN];
    bool is_curl = false;

    if (!find_http_tool(tool_path, sizeof(tool_path), &is_curl))
        return UPO_FAIL(UPO_ERR_MANAGER_NOT_FOUND,
                        "neither curl nor wget found — cannot check registry");

    if (is_curl)
        return check_with_curl(tool_path, url, found_out);
    else
        return check_with_wget(tool_path, url, found_out);
}