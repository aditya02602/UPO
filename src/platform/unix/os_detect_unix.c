/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/platform/unix/os_detect_unix.c
 * purpose : Unix implementation of OS detection and package manager probing
 *
 * Implements:
 *   upo_os_detect()
 *   upo_manager_probe()
 *   upo_managers_detect()
 *   upo_os_family_str()
 *   upo_detection_result_debug_print()
 *
 * Platform: POSIX (Linux, macOS, BSD)
 *
 * Design goals:
 *
 *   Reliability
 *     • robust /etc/os-release parsing
 *     • defensive probing of managers
 *
 *   Security
 *     • no shell execution
 *     • only execv via process layer
 *
 *   Portability
 *     • strictly POSIX APIs
 *
 */

#define _POSIX_C_SOURCE 200809L

#include "platform/os_detect.h"
#include "platform/process.h"
#include "platform/path.h"
#include "core/error.h"

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/utsname.h>

/* ------------------------------------------------------------- */
/* Constants                                                     */
/* ------------------------------------------------------------- */

#define OS_RELEASE_FILE "/etc/os-release"
#define PROBE_TMP_TEMPLATE "/tmp/upo_probe_XXXXXX"
#define DEFAULT_PROBE_TIMEOUT_MS 3000

#define OS_BIT(f) ((uint8_t)(1u << (unsigned)(f)))
#define OS_LINUX  OS_BIT(UPO_OS_LINUX)
#define OS_MACOS  OS_BIT(UPO_OS_MACOS)
#define OS_BSD    OS_BIT(UPO_OS_BSD)

/* ------------------------------------------------------------- */
/* Static probe table                                            */
/* ------------------------------------------------------------- */

static const UPO_ManagerProbe PROBE_TABLE[] = {

    { "apt",    "apt",    "--version", 0, "", 3000, OS_LINUX },
    { "dnf",    "dnf",    "--version", 0, "", 3000, OS_LINUX },
    { "pacman", "pacman", "--version", 0, "", 3000, OS_LINUX },

    { "pip",    "pip3",   "--version", 0, "", 3000, UPO_OS_ALL },
    { "npm",    "npm",    "--version", 0, "", 3000, UPO_OS_ALL },
    { "cargo",  "cargo",  "--version", 0, "", 3000, UPO_OS_ALL },

    { "brew",   "brew",   "--version", 0, "", 5000, OS_MACOS }

};

static const size_t PROBE_TABLE_COUNT =
    sizeof(PROBE_TABLE) / sizeof(PROBE_TABLE[0]);

/* ------------------------------------------------------------- */
/* Helpers                                                       */
/* ------------------------------------------------------------- */

static bool os_applicable(uint8_t mask, UPO_OsFamily family)
{
    if (mask == UPO_OS_ALL)
        return true;

    return (mask & OS_BIT(family)) != 0;
}

static void strip_quotes(char *s)
{
    if (!s)
        return;

    size_t len = strlen(s);

    while (len > 0 &&
          (s[len-1] == '\n' ||
           s[len-1] == '\r' ||
           s[len-1] == ' '  ||
           s[len-1] == '\t'))
    {
        s[--len] = '\0';
    }

    if (len > 0 && s[len-1] == '"')
        s[--len] = '\0';

    if (len > 0 && s[0] == '"')
        memmove(s, s + 1, len);
}

static void parse_os_release(UPO_OsInfo *info)
{
    FILE *f = fopen(OS_RELEASE_FILE, "r");

    if (!f)
        return;

    char line[256];

    while (fgets(line, sizeof(line), f)) {

        if (strncmp(line, "NAME=", 5) == 0) {

            char *v = line + 5;
            strip_quotes(v);

            snprintf(info->distro,
                     sizeof(info->distro),
                     "%s", v);
        }

        else if (strncmp(line, "VERSION_ID=", 11) == 0) {

            char *v = line + 11;
            strip_quotes(v);

            snprintf(info->version,
                     sizeof(info->version),
                     "%s", v);
        }
    }

    fclose(f);
}

static void read_first_line(const char *path,
                            char *buf,
                            size_t len)
{
    buf[0] = '\0';

    FILE *f = fopen(path, "r");

    if (!f)
        return;

    while (fgets(buf, len, f)) {

        if (buf[0] != '\n' &&
            buf[0] != '\r' &&
            buf[0] != '\0')
        {
            size_t n = strlen(buf);

            if (n > 0 && buf[n-1] == '\n')
                buf[n-1] = '\0';

            break;
        }

        buf[0] = '\0';
    }

    fclose(f);
}

/* ------------------------------------------------------------- */
/* Public: OS family string                                      */
/* ------------------------------------------------------------- */

const char *upo_os_family_str(UPO_OsFamily family)
{
    switch (family) {

        case UPO_OS_LINUX:   return "linux";
        case UPO_OS_MACOS:   return "macos";
        case UPO_OS_WINDOWS: return "windows";
        case UPO_OS_BSD:     return "bsd";
        default:             return "unknown";
    }
}

/* ------------------------------------------------------------- */
/* OS detection                                                  */
/* ------------------------------------------------------------- */

UPO_Result upo_os_detect(UPO_OsInfo *out)
{
    if (!out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null os info");

    memset(out, 0, sizeof(*out));

    struct utsname uts;

    if (uname(&uts) != 0)
        return UPO_FAIL(UPO_ERR_IO, "uname failed");

    if (strcmp(uts.sysname, "Linux") == 0) {

        out->family = UPO_OS_LINUX;

        parse_os_release(out);

        if (out->distro[0] == '\0')
            snprintf(out->distro,
                     sizeof(out->distro),
                     "linux");

        if (out->version[0] == '\0')
            snprintf(out->version,
                     sizeof(out->version),
                     "%s", uts.release);
    }

    else if (strcmp(uts.sysname, "Darwin") == 0) {

        out->family = UPO_OS_MACOS;

        snprintf(out->distro,
                 sizeof(out->distro),
                 "macos");

        snprintf(out->version,
                 sizeof(out->version),
                 "%s", uts.release);
    }

    else {

        out->family = UPO_OS_BSD;

        /* uts.sysname is char[65], out->distro is char[64] —
         * use strncpy to avoid format-truncation warning.      */
        strncpy(out->distro, uts.sysname, sizeof(out->distro) - 1);
        out->distro[sizeof(out->distro) - 1] = '\0';

        strncpy(out->version, uts.release, sizeof(out->version) - 1);
        out->version[sizeof(out->version) - 1] = '\0';
    }

    return UPO_OK();
}

/* ------------------------------------------------------------- */
/* Manager probing                                               */
/* ------------------------------------------------------------- */

UPO_Result upo_manager_probe(const UPO_ManagerProbe *probe,
                             UPO_DetectedManager *out)
{
    if (!probe || !out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "invalid probe args");

    memset(out, 0, sizeof(*out));

    snprintf(out->manager_id,
             sizeof(out->manager_id),
             "%s",
             probe->manager_id);

    UPO_ResolvedBinary resolved;

    UPO_Result r =
        upo_path_resolve_binary(probe->binary_name, &resolved);

    if (!r.ok || !resolved.executable)
        return UPO_OK();

    char tmp_path[] = PROBE_TMP_TEMPLATE;

    int fd = mkstemp(tmp_path);

    if (fd < 0)
        return UPO_FAIL(UPO_ERR_IO, "mkstemp failed");

    close(fd);

    UPO_ExecSpec spec;
    upo_exec_spec_init(&spec);

    char argv0[UPO_MAX_PATH_LEN];
    char argv1[UPO_MAX_ARG_LEN];

    snprintf(argv0, sizeof(argv0), "%s", resolved.path);
    snprintf(argv1, sizeof(argv1), "%s", probe->version_flag);

    spec.argv[0] = argv0;
    spec.argv[1] = argv1;

    snprintf(spec.stdout_path,
             sizeof(spec.stdout_path),
             "%s",
             tmp_path);

    snprintf(spec.stderr_path,
             sizeof(spec.stderr_path),
             "/dev/null");

    spec.timeout_ms =
        probe->probe_timeout_ms ?
        probe->probe_timeout_ms :
        DEFAULT_PROBE_TIMEOUT_MS;

    spec.flags.search_path = false;
    spec.flags.inherit_env = true;

    UPO_ExecResult exec_result;

    r = upo_process_exec(&spec, &exec_result);

    if (r.ok &&
        !exec_result.timed_out &&
        !exec_result.signal_killed &&
        exec_result.exit_code == probe->expected_exit_code)
    {
        out->available = true;

        snprintf(out->binary_path,
                 sizeof(out->binary_path),
                 "%s",
                 resolved.path);

        read_first_line(tmp_path,
                        out->version_str,
                        sizeof(out->version_str));
    }

    unlink(tmp_path);

    return r.ok ? UPO_OK() : r;
}

/* ------------------------------------------------------------- */
/* Manager detection                                             */
/* ------------------------------------------------------------- */

UPO_Result upo_managers_detect(UPO_DetectionResult *result)
{
    if (!result)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null result");

    memset(result, 0, sizeof(*result));

    UPO_Result r = upo_os_detect(&result->os);

    if (!r.ok)
        return r;

    for (size_t i = 0; i < PROBE_TABLE_COUNT; i++) {

        const UPO_ManagerProbe *probe = &PROBE_TABLE[i];

        if (!os_applicable(probe->applicable_os,
                           result->os.family))
            continue;

        if (result->manager_count >=
            UPO_MAX_DETECTED_MANAGERS)
            break;

        UPO_DetectedManager *dm =
            &result->managers[result->manager_count];

        UPO_Result pr = upo_manager_probe(probe, dm);

        if (!pr.ok) {

            upo_error_print(&pr.err);
            continue;
        }

        result->manager_count++;
    }

    return UPO_OK();
}

/* ------------------------------------------------------------- */
/* Debug printing                                                */
/* ------------------------------------------------------------- */

void upo_detection_result_debug_print(
    const UPO_DetectionResult *r)
{
    if (!r)
        return;

    fprintf(stderr,
        "[upo detect] os=%s distro=\"%s\" version=\"%s\"\n",
        upo_os_family_str(r->os.family),
        r->os.distro,
        r->os.version);

    fprintf(stderr,
        "[upo detect] managers=%zu\n",
        r->manager_count);

    for (size_t i = 0; i < r->manager_count; i++) {

        const UPO_DetectedManager *dm = &r->managers[i];

        fprintf(stderr,
            "  [%02zu] id=%-8s available=%s path=\"%s\" version=\"%s\"\n",
            i,
            dm->manager_id,
            dm->available ? "yes" : "no",
            dm->binary_path,
            dm->version_str);
    }
}