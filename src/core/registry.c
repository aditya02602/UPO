#define _POSIX_C_SOURCE 200809L

/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/core/registry.c
 * purpose : Manager registry — with HTTP + probe routing
 */

#include "core/registry.h"
#include "platform/http.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>

/* ──────────────────────────────────────────────────────────────────────────
 * Compile-time safety
 * ────────────────────────────────────────────────────────────────────────── */

_Static_assert(UPO_REGISTRY_MAX_MANAGERS <= 64,
    "registry too large for stack sorting buffer");


/* ──────────────────────────────────────────────────────────────────────────
 * Forward declarations — build_spec
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result upo_apt_build_spec   (const UPO_Command *, const UPO_RouteBatch *, const char *, UPO_ExecSpec *);
UPO_Result upo_dnf_build_spec   (const UPO_Command *, const UPO_RouteBatch *, const char *, UPO_ExecSpec *);
UPO_Result upo_pacman_build_spec(const UPO_Command *, const UPO_RouteBatch *, const char *, UPO_ExecSpec *);
UPO_Result upo_pip_build_spec   (const UPO_Command *, const UPO_RouteBatch *, const char *, UPO_ExecSpec *);
UPO_Result upo_npm_build_spec   (const UPO_Command *, const UPO_RouteBatch *, const char *, UPO_ExecSpec *);
UPO_Result upo_cargo_build_spec (const UPO_Command *, const UPO_RouteBatch *, const char *, UPO_ExecSpec *);
UPO_Result upo_brew_build_spec  (const UPO_Command *, const UPO_RouteBatch *, const char *, UPO_ExecSpec *);


/* ──────────────────────────────────────────────────────────────────────────
 * Forward declarations — probe_package (subprocess fallback)
 * Used only by managers without a registry_url (apt, dnf, pacman).
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result upo_apt_probe_package   (const char *, const char *, bool *);
UPO_Result upo_dnf_probe_package   (const char *, const char *, bool *);
UPO_Result upo_pacman_probe_package(const char *, const char *, bool *);
UPO_Result upo_pip_probe_package   (const char *, const char *, bool *);
UPO_Result upo_npm_probe_package   (const char *, const char *, bool *);
UPO_Result upo_cargo_probe_package (const char *, const char *, bool *);
UPO_Result upo_brew_probe_package  (const char *, const char *, bool *);

UPO_Result upo_apt_probe_installed   (const char *, const char *, bool *);
UPO_Result upo_dnf_probe_installed   (const char *, const char *, bool *);
UPO_Result upo_pacman_probe_installed(const char *, const char *, bool *);
UPO_Result upo_pip_probe_installed   (const char *, const char *, bool *);
UPO_Result upo_npm_probe_installed   (const char *, const char *, bool *);
UPO_Result upo_cargo_probe_installed (const char *, const char *, bool *);
UPO_Result upo_brew_probe_installed  (const char *, const char *, bool *);


/* ──────────────────────────────────────────────────────────────────────────
 * Static manager table
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {
    char               id[UPO_MANAGER_ID_MAX];
    char               display_name[UPO_MANAGER_DISPLAY_NAME_MAX];
    char               ecosystem_label[UPO_MANAGER_ECOSYSTEM_MAX];
    char               registry_url[UPO_MANAGER_REGISTRY_URL_MAX];
    char               install_hint[UPO_MANAGER_DISPLAY_NAME_MAX];
    uint32_t             supported_ops;
    uint16_t             os_priority;
    UPO_BuildSpecFn      build_spec;
    UPO_ProbePackageFn   probe_package;
    UPO_ProbeInstalledFn probe_installed;
} ManagerTableEntry;


static const ManagerTableEntry MANAGER_TABLE[] = {

    {
        .id               = "apt",
        .display_name     = "Debian/Ubuntu (apt)",
        .ecosystem_label  = "system",
        .registry_url     = "",
        .install_hint     = "",
        .supported_ops    = OPERATION_BIT(UPO_OP_INSTALL)
                          | OPERATION_BIT(UPO_OP_REMOVE)
                          | OPERATION_BIT(UPO_OP_UPDATE)
                          | OPERATION_BIT(UPO_OP_UPGRADE_ALL),
        .os_priority      = 10,
        .build_spec       = upo_apt_build_spec,
        .probe_package    = upo_apt_probe_package,
        .probe_installed  = upo_apt_probe_installed
    },
    {
        .id               = "dnf",
        .display_name     = "Fedora/RHEL (dnf)",
        .ecosystem_label  = "system",
        .registry_url     = "",
        .install_hint     = "",
        .supported_ops    = OPERATION_BIT(UPO_OP_INSTALL)
                          | OPERATION_BIT(UPO_OP_REMOVE)
                          | OPERATION_BIT(UPO_OP_UPDATE)
                          | OPERATION_BIT(UPO_OP_UPGRADE_ALL),
        .os_priority      = 10,
        .build_spec       = upo_dnf_build_spec,
        .probe_package    = upo_dnf_probe_package,
        .probe_installed  = upo_dnf_probe_installed
    },
    {
        .id               = "pacman",
        .display_name     = "Arch Linux (pacman)",
        .ecosystem_label  = "system",
        .registry_url     = "",
        .install_hint     = "",
        .supported_ops    = OPERATION_BIT(UPO_OP_INSTALL)
                          | OPERATION_BIT(UPO_OP_REMOVE)
                          | OPERATION_BIT(UPO_OP_UPDATE)
                          | OPERATION_BIT(UPO_OP_UPGRADE_ALL),
        .os_priority      = 10,
        .build_spec       = upo_pacman_build_spec,
        .probe_package    = upo_pacman_probe_package,
        .probe_installed  = upo_pacman_probe_installed
    },
    {
        .id               = "pip",
        .display_name     = "Python (pip)",
        .ecosystem_label  = "python",
        .registry_url     = "https://pypi.org/pypi/{pkg}/json",
        .install_hint     = "python3-pip",
        .supported_ops    = OPERATION_BIT(UPO_OP_INSTALL)
                          | OPERATION_BIT(UPO_OP_REMOVE)
                          | OPERATION_BIT(UPO_OP_UPDATE),
        .os_priority      = 20,
        .build_spec       = upo_pip_build_spec,
        .probe_package    = upo_pip_probe_package,
        .probe_installed  = upo_pip_probe_installed
    },
    {
        .id               = "npm",
        .display_name     = "Node.js (npm)",
        .ecosystem_label  = "javascript",
        .registry_url     = "https://registry.npmjs.org/{pkg}",
        .install_hint     = "nodejs",
        .supported_ops    = OPERATION_BIT(UPO_OP_INSTALL)
                          | OPERATION_BIT(UPO_OP_REMOVE)
                          | OPERATION_BIT(UPO_OP_UPDATE),
        .os_priority      = 20,
        .build_spec       = upo_npm_build_spec,
        .probe_package    = upo_npm_probe_package,
        .probe_installed  = upo_npm_probe_installed
    },
    {
        .id               = "cargo",
        .display_name     = "Rust (cargo)",
        .ecosystem_label  = "rust",
        .registry_url     = "https://crates.io/api/v1/crates/{pkg}",
        .install_hint     = "cargo",
        .supported_ops    = OPERATION_BIT(UPO_OP_INSTALL)
                          | OPERATION_BIT(UPO_OP_REMOVE)
                          | OPERATION_BIT(UPO_OP_UPDATE),
        .os_priority      = 20,
        .build_spec       = upo_cargo_build_spec,
        .probe_package    = upo_cargo_probe_package,
        .probe_installed  = upo_cargo_probe_installed
    },
    {
        .id               = "brew",
        .display_name     = "Homebrew (brew)",
        .ecosystem_label  = "homebrew",
        .registry_url     = "https://formulae.brew.sh/api/formula/{pkg}.json",
        .install_hint     = "",
        .supported_ops    = OPERATION_BIT(UPO_OP_INSTALL)
                          | OPERATION_BIT(UPO_OP_REMOVE)
                          | OPERATION_BIT(UPO_OP_UPDATE)
                          | OPERATION_BIT(UPO_OP_UPGRADE_ALL),
        .os_priority      = 10,
        .build_spec       = upo_brew_build_spec,
        .probe_package    = upo_brew_probe_package,
        .probe_installed  = upo_brew_probe_installed
    }
};

static const size_t MANAGER_TABLE_COUNT =
    sizeof(MANAGER_TABLE) / sizeof(MANAGER_TABLE[0]);


/* ──────────────────────────────────────────────────────────────────────────
 * Internal helpers
 * ────────────────────────────────────────────────────────────────────────── */

static const UPO_DetectedManager *
find_detected_manager(const UPO_DetectionResult *det, const char *id)
{
    if (!det || !id) return NULL;
    for (size_t i = 0; i < det->manager_count; i++)
        if (strcmp(det->managers[i].manager_id, id) == 0)
            return &det->managers[i];
    return NULL;
}

static UPO_RouteBatch *
find_or_create_batch(UPO_Command *cmd, const char *manager_id)
{
    for (size_t i = 0; i < cmd->batch_count; i++)
        if (strcmp(cmd->batches[i].manager_id, manager_id) == 0)
            return &cmd->batches[i];

    if (cmd->batch_count >= UPO_REGISTRY_MAX_MANAGERS)
        return NULL;

    UPO_RouteBatch *batch = &cmd->batches[cmd->batch_count++];
    memset(batch, 0, sizeof(*batch));
    snprintf(batch->manager_id, sizeof(batch->manager_id), "%s", manager_id);
    return batch;
}

/*
 * Build a priority-sorted index of available managers that support op.
 * Returns count of entries written into out_idx[].
 */
static size_t
sorted_candidates(const UPO_Registry *registry,
                  UPO_Operation op,
                  size_t out_idx[UPO_REGISTRY_MAX_MANAGERS])
{
    size_t n = 0;

    for (size_t i = 0; i < registry->count; i++) {
        const UPO_ManagerDef *def = &registry->managers[i];
        if (!def->available) continue;
        if (!upo_registry_supports_op(def, op)) continue;
        out_idx[n++] = i;
    }

    /* insertion sort by os_priority ascending */
    for (size_t i = 1; i < n; i++) {
        size_t key = out_idx[i];
        size_t j = i;
        while (j > 0 &&
               registry->managers[out_idx[j-1]].os_priority >
               registry->managers[key].os_priority)
        {
            out_idx[j] = out_idx[j-1];
            j--;
        }
        out_idx[j] = key;
    }

    return n;
}

/*
 * Expand "{pkg}" in url_template into url_out.
 * Returns false if result would overflow url_out_len.
 */
static bool
expand_registry_url(const char *url_template,
                    const char *pkg,
                    char *url_out,
                    size_t url_out_len)
{
    const char *placeholder = "{pkg}";
    const size_t ph_len = 5; /* strlen("{pkg}") */

    const char *pos = strstr(url_template, placeholder);
    if (!pos) {
        /* no placeholder — copy verbatim */
        snprintf(url_out, url_out_len, "%s", url_template);
        return true;
    }

    size_t prefix_len = (size_t)(pos - url_template);
    size_t pkg_len    = strlen(pkg);
    size_t suffix_len = strlen(pos + ph_len);
    size_t total      = prefix_len + pkg_len + suffix_len;

    if (total + 1 > url_out_len)
        return false;

    memcpy(url_out, url_template, prefix_len);
    memcpy(url_out + prefix_len, pkg, pkg_len);
    memcpy(url_out + prefix_len + pkg_len, pos + ph_len, suffix_len + 1);
    return true;
}


/* ──────────────────────────────────────────────────────────────────────────
 * Registry initialization
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result
upo_registry_init(UPO_Registry *registry,
                  const UPO_DetectionResult *detection)
{
    if (!registry)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null registry");
    if (!detection)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null detection");

    memset(registry, 0, sizeof(*registry));
    registry->os_family = detection->os.family;

    for (size_t i = 0; i < MANAGER_TABLE_COUNT; i++) {

        if (registry->count >= UPO_REGISTRY_MAX_MANAGERS)
            break;

        const ManagerTableEntry *src = &MANAGER_TABLE[i];
        UPO_ManagerDef *dst = &registry->managers[registry->count];

        memset(dst, 0, sizeof(*dst));
        snprintf(dst->id,              sizeof(dst->id),              "%s", src->id);
        snprintf(dst->display_name,    sizeof(dst->display_name),    "%s", src->display_name);
        snprintf(dst->ecosystem_label, sizeof(dst->ecosystem_label), "%s", src->ecosystem_label);
        snprintf(dst->registry_url,    sizeof(dst->registry_url),    "%s", src->registry_url);
        snprintf(dst->install_hint,    sizeof(dst->install_hint),    "%s", src->install_hint);

        dst->supported_ops   = src->supported_ops;
        dst->os_priority     = src->os_priority;
        dst->build_spec      = src->build_spec;
        dst->probe_package   = src->probe_package;
        dst->probe_installed = src->probe_installed;

        const UPO_DetectedManager *det =
            find_detected_manager(detection, src->id);

        if (det && det->available) {
            dst->available = true;
            snprintf(dst->binary_path, sizeof(dst->binary_path), "%s", det->binary_path);
            snprintf(dst->version_str, sizeof(dst->version_str), "%s", det->version_str);
        }

        registry->count++;
    }

    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * Lookup functions
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result
upo_registry_find(const UPO_Registry *registry,
                  const char *manager_id,
                  const UPO_ManagerDef **def_out)
{
    if (!registry || !manager_id || !def_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "invalid arguments");

    if (manager_id[0] == '\0')
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "empty manager id");

    for (size_t i = 0; i < registry->count; i++) {
        const UPO_ManagerDef *def = &registry->managers[i];
        if (strcmp(def->id, manager_id) != 0) continue;
        if (!def->available)
            return UPO_FAIL(UPO_ERR_MANAGER_NOT_FOUND,
                            "manager installed but unavailable");
        *def_out = def;
        return UPO_OK();
    }

    return UPO_FAIL(UPO_ERR_MANAGER_NOT_FOUND, "manager id not known");
}


UPO_Result
upo_registry_find_for_op(const UPO_Registry *registry,
                         UPO_Operation op,
                         const UPO_ManagerDef **def_out)
{
    if (!registry || !def_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "invalid arguments");

    const UPO_ManagerDef *best = NULL;
    uint16_t best_priority = UINT16_MAX;

    for (size_t i = 0; i < registry->count; i++) {
        const UPO_ManagerDef *def = &registry->managers[i];
        if (!def->available) continue;
        if (!upo_registry_supports_op(def, op)) continue;
        if (def->os_priority < best_priority) {
            best = def;
            best_priority = def->os_priority;
        }
    }

    if (!best)
        return UPO_FAIL(UPO_ERR_MANAGER_NOT_FOUND,
                        "no manager supports this operation");

    *def_out = best;
    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * Probe routing (subprocess-only, available managers only)
 *
 * Legacy path — used internally when HTTP check is unavailable.
 * Tries each available manager's probe_package() in priority order.
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result
upo_registry_probe_package(const UPO_Registry *registry,
                           const char *package_name,
                           UPO_Operation op,
                           const UPO_ManagerDef **def_out)
{
    if (!registry || !package_name || !def_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "invalid arguments");

    size_t idx[UPO_REGISTRY_MAX_MANAGERS];
    size_t n = sorted_candidates(registry, op, idx);

    for (size_t i = 0; i < n; i++) {

        const UPO_ManagerDef *def = &registry->managers[idx[i]];

        if (!def->probe_package)
            continue;

        bool found = false;
        UPO_Result r = def->probe_package(package_name,
                                          def->binary_path,
                                          &found);
        if (!r.ok)
            continue;

        if (found) {
            *def_out = def;
            return UPO_OK();
        }
    }

    return UPO_FAIL(UPO_ERR_MANAGER_NOT_FOUND,
                    "package not found in any available manager");
}


/* ──────────────────────────────────────────────────────────────────────────
 * Check ALL managers (installed or not) for a package
 *
 * For each manager in priority order:
 *   - Has registry_url → HTTP check via upo_http_check()
 *     (runs regardless of whether manager is installed)
 *   - No registry_url  → subprocess probe
 *     (only runs if manager is installed — no binary = can't probe)
 *
 * Failures in individual checks are silent — has_package stays false.
 * The function itself always returns UPO_OK().
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result
upo_registry_check_all(const UPO_Registry *registry,
                       const char         *package_name,
                       UPO_Operation       op,
                       UPO_PackageMatch    matches_out[UPO_MAX_PACKAGE_MATCHES],
                       size_t             *match_count_out)
{
    if (!registry || !package_name || !matches_out || !match_count_out)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "invalid arguments");

    *match_count_out = 0;

    for (size_t i = 0; i < registry->count; i++) {

        const UPO_ManagerDef *def = &registry->managers[i];

        /* skip managers that don't support this operation */
        if (!upo_registry_supports_op(def, op))
            continue;

        if (*match_count_out >= UPO_MAX_PACKAGE_MATCHES)
            break;

        UPO_PackageMatch *m = &matches_out[*match_count_out];
        m->def              = def;
        m->available        = def->available;
        m->has_package      = false;
        m->already_installed = false;

        if (op == UPO_OP_REMOVE) {

            /* For remove: check local install state only.
             * Only managers that have it installed are valid candidates. */
            if (def->available && def->probe_installed) {
                bool installed = false;
                (void)def->probe_installed(package_name,
                                           def->binary_path,
                                           &installed);
                m->has_package       = installed;
                m->already_installed = installed;
            }

        } else if (def->registry_url[0] != '\0') {

            /* HTTP check — works whether manager is installed or not. */
            char url[UPO_MANAGER_REGISTRY_URL_MAX + UPO_MAX_PACKAGE_LEN];
            if (expand_registry_url(def->registry_url, package_name,
                                    url, sizeof(url))) {
                bool found = false;
                (void)upo_http_check(url, &found);
                m->has_package = found;
            }

        } else if (def->available && def->probe_package) {

            /* subprocess probe — fallback for managers without registry_url */
            bool found = false;
            (void)def->probe_package(package_name, def->binary_path, &found);
            m->has_package = found;
        }

        (*match_count_out)++;
    }

    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * Routing
 *
 * For each package:
 *   - Explicit --manager flag → direct lookup (unchanged)
 *   - Auto-route → upo_registry_check_all(), result handled by cli.c
 *     via the new UPO_PackageMatch[] path
 *
 * Note: upo_registry_route() is still used for the explicit-manager path
 * and for operations that don't need disambiguation (upgrade, remove).
 * The cli.c layer calls upo_registry_check_all() before calling this
 * for install/update operations with no explicit manager.
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result
upo_registry_route(const UPO_Registry *registry,
                   UPO_Command *cmd)
{
    if (!registry || !cmd)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "invalid arguments");

    if (cmd->package_count > UPO_MAX_PACKAGES)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                        "package count exceeds maximum");

    memset(cmd->batches, 0, sizeof(cmd->batches));
    cmd->batch_count = 0;

    for (size_t i = 0; i < cmd->package_count; i++) {

        UPO_PackageRequest *pkg = &cmd->packages[i];
        const UPO_ManagerDef *def = NULL;
        UPO_Result r;

        if (pkg->manager_id[0] != '\0') {

            /* explicit manager requested — validate and use */
            r = upo_registry_find(registry, pkg->manager_id, &def);
            if (!r.ok) return r;

            if (!upo_registry_supports_op(def, cmd->operation))
                return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT,
                                "manager does not support operation");

            pkg->confidence = UPO_ROUTE_EXPLICIT;

        } else {

            /*
             * Auto-route via subprocess probe (legacy path).
             * For install operations without explicit manager,
             * cli.c runs upo_registry_check_all() first and
             * fills in pkg->manager_id before calling this function.
             * By the time we get here, manager_id is always set.
             */
            r = upo_registry_probe_package(registry,
                                           pkg->name,
                                           cmd->operation,
                                           &def);
            if (!r.ok) return r;

            snprintf(pkg->manager_id,
                     sizeof(pkg->manager_id),
                     "%s", def->id);

            pkg->confidence = UPO_ROUTE_PROBED;
        }

        UPO_RouteBatch *batch = find_or_create_batch(cmd, def->id);

        if (!batch)
            return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "batch table full");

        if (batch->count >= UPO_MAX_PACKAGES)
            return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "batch overflow");

        batch->packages[batch->count++] = pkg;
    }

    return UPO_OK();
}


/* ──────────────────────────────────────────────────────────────────────────
 * Listing
 * ────────────────────────────────────────────────────────────────────────── */

size_t
upo_registry_list(const UPO_Registry *registry,
                  UPO_ManagerListFn callback,
                  void *userdata)
{
    if (!registry || !callback)
        return 0;

    size_t idx[UPO_REGISTRY_MAX_MANAGERS];
    size_t n = 0;

    for (size_t i = 0; i < registry->count; i++)
        if (registry->managers[i].available)
            idx[n++] = i;

    for (size_t i = 1; i < n; i++) {
        size_t key = idx[i];
        size_t j = i;
        while (j > 0 &&
               registry->managers[idx[j-1]].os_priority >
               registry->managers[key].os_priority)
        {
            idx[j] = idx[j-1];
            j--;
        }
        idx[j] = key;
    }

    size_t called = 0;
    for (size_t i = 0; i < n; i++) {
        called++;
        if (!callback(&registry->managers[idx[i]], userdata))
            break;
    }

    return called;
}


/* ──────────────────────────────────────────────────────────────────────────
 * Debug printing
 * ────────────────────────────────────────────────────────────────────────── */

void
upo_registry_debug_print(const UPO_Registry *registry)
{
    if (!registry) {
        fprintf(stderr, "[upo registry] (null)\n");
        return;
    }

    fprintf(stderr,
        "[upo registry] os_family=%s count=%zu\n",
        upo_os_family_str(registry->os_family),
        registry->count);

    for (size_t i = 0; i < registry->count; i++) {
        const UPO_ManagerDef *m = &registry->managers[i];
        fprintf(stderr,
            "  [%02zu] id=%-8s available=%s priority=%u path=\"%s\" version=\"%s\"\n",
            i, m->id,
            m->available ? "yes" : "no",
            (unsigned)m->os_priority,
            m->binary_path,
            m->version_str);
    }
}