#ifndef UPO_CORE_REGISTRY_H
#define UPO_CORE_REGISTRY_H

/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/core/registry.h
 * purpose : Package manager registry
 */

#include "core/error.h"
#include "core/command.h"
#include "platform/os_detect.h"
#include "platform/process.h"

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>


/* ──────────────────────────────────────────────────────────────────────────
 * Limits
 * ────────────────────────────────────────────────────────────────────────── */

#define UPO_REGISTRY_MAX_MANAGERS    UPO_MAX_DETECTED_MANAGERS
#define UPO_MANAGER_DISPLAY_NAME_MAX 64
#define UPO_MANAGER_REGISTRY_URL_MAX 128
#define UPO_MANAGER_ECOSYSTEM_MAX    32

/* Maximum number of managers that can claim a single package */
#define UPO_MAX_PACKAGE_MATCHES      UPO_REGISTRY_MAX_MANAGERS


/* ──────────────────────────────────────────────────────────────────────────
 * Operation Support Bitmask
 * ────────────────────────────────────────────────────────────────────────── */

#define OPERATION_BIT(op)  ((uint32_t)(1u << (unsigned)(op)))
#define UPO_OPS_ALL        ((uint32_t)0xFFFFFFFFu)


/* ──────────────────────────────────────────────────────────────────────────
 * Compile-time safety checks
 * ────────────────────────────────────────────────────────────────────────── */

_Static_assert(UPO_OP_UPGRADE_ALL < 32,
    "UPO_Operation enum values must remain < 32");

_Static_assert(UPO_REGISTRY_MAX_MANAGERS == UPO_MAX_DETECTED_MANAGERS,
    "Registry limit must match detection limit");

_Static_assert(UPO_MANAGER_ID_MAX == UPO_MAX_MANAGER_ID_LEN,
    "Manager id size mismatch");


/* ──────────────────────────────────────────────────────────────────────────
 * Forward declarations
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct UPO_ManagerDef UPO_ManagerDef;


/* ──────────────────────────────────────────────────────────────────────────
 * Manager build-spec function
 * ────────────────────────────────────────────────────────────────────────── */

typedef UPO_Result (*UPO_BuildSpecFn)(
    const UPO_Command    *cmd,
    const UPO_RouteBatch *batch,
    const char           *binary_path,
    UPO_ExecSpec         *spec_out
);


/* ──────────────────────────────────────────────────────────────────────────
 * Manager probe function — registry check
 * ────────────────────────────────────────────────────────────────────────── */

typedef UPO_Result (*UPO_ProbePackageFn)(
    const char *package_name,
    const char *binary_path,
    bool       *found_out
);


/* ──────────────────────────────────────────────────────────────────────────
 * Manager probe function — local install check
 *
 * Checks whether a package is currently installed on the local system
 * via this manager. Does NOT hit the network.
 *
 * Returns UPO_OK() with installed_out=false if not installed.
 * Returns UPO_FAIL() only on infrastructure errors.
 * ────────────────────────────────────────────────────────────────────────── */

typedef UPO_Result (*UPO_ProbeInstalledFn)(
    const char *package_name,
    const char *binary_path,
    bool       *installed_out
);


/* ──────────────────────────────────────────────────────────────────────────
 * Manager definition
 * ────────────────────────────────────────────────────────────────────────── */

struct UPO_ManagerDef {

    char            id[UPO_MANAGER_ID_MAX];

    char            display_name[UPO_MANAGER_DISPLAY_NAME_MAX];

    /*
     * Short ecosystem label shown in disambiguation prompt and warnings.
     * Examples: "system", "python", "javascript", "rust", "homebrew"
     */
    char            ecosystem_label[UPO_MANAGER_ECOSYSTEM_MAX];

    /*
     * URL template for online registry check.
     * "{pkg}" is replaced with the package name at runtime.
     * Empty string = no HTTP check, subprocess probe used instead.
     */
    char            registry_url[UPO_MANAGER_REGISTRY_URL_MAX];

    /*
     * Package name to pass to "upo install" when this manager is not
     * installed but has the requested package.
     * Empty string = no hint available.
     */
    char            install_hint[UPO_MANAGER_DISPLAY_NAME_MAX];

    uint32_t        supported_ops;

    uint16_t        os_priority;

    bool            available;

    char            binary_path[UPO_MAX_PATH_LEN];

    char            version_str[UPO_MAX_VERSION_LEN];

    UPO_BuildSpecFn      build_spec;
    UPO_ProbePackageFn   probe_package;
    UPO_ProbeInstalledFn probe_installed;
};


/* ──────────────────────────────────────────────────────────────────────────
 * Package match result
 *
 * Records whether a single manager knows about a package,
 * whether it is currently installed on the system, and
 * whether the package is already locally installed via that manager.
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    /* Points into registry->managers[] — valid for registry lifetime */
    const UPO_ManagerDef *def;

    /* Manager is installed and available on this system */
    bool available;

    /* Manager's registry / probe reports the package exists */
    bool has_package;

    /*
     * Package is already installed locally via this manager.
     * Determined by running the subprocess probe (local state check).
     * Only meaningful when available=true and has_package=true.
     */
    bool already_installed;

} UPO_PackageMatch;


/* ──────────────────────────────────────────────────────────────────────────
 * Registry
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {
    UPO_ManagerDef managers[UPO_REGISTRY_MAX_MANAGERS];
    size_t         count;
    UPO_OsFamily   os_family;
} UPO_Registry;


/* ──────────────────────────────────────────────────────────────────────────
 * Registry API
 * ────────────────────────────────────────────────────────────────────────── */

UPO_Result upo_registry_init(
    UPO_Registry              *registry,
    const UPO_DetectionResult *detection
);

UPO_Result upo_registry_find(
    const UPO_Registry    *registry,
    const char            *manager_id,
    const UPO_ManagerDef **def_out
);

UPO_Result upo_registry_find_for_op(
    const UPO_Registry    *registry,
    UPO_Operation          op,
    const UPO_ManagerDef **def_out
);

UPO_Result upo_registry_probe_package(
    const UPO_Registry    *registry,
    const char            *package_name,
    UPO_Operation          op,
    const UPO_ManagerDef **def_out
);

UPO_Result upo_registry_check_all(
    const UPO_Registry *registry,
    const char         *package_name,
    UPO_Operation       op,
    UPO_PackageMatch    matches_out[UPO_MAX_PACKAGE_MATCHES],
    size_t             *match_count_out
);

UPO_Result upo_registry_route(
    const UPO_Registry *registry,
    UPO_Command        *cmd
);

static inline bool
upo_registry_supports_op(const UPO_ManagerDef *def, UPO_Operation op)
{
    if (!def) return false;
    return (def->supported_ops & OPERATION_BIT(op)) != 0;
}

typedef bool (*UPO_ManagerListFn)(
    const UPO_ManagerDef *def,
    void *userdata
);

size_t upo_registry_list(
    const UPO_Registry *registry,
    UPO_ManagerListFn   callback,
    void               *userdata
);

void upo_registry_debug_print(
    const UPO_Registry *registry
);

#endif /* UPO_CORE_REGISTRY_H */