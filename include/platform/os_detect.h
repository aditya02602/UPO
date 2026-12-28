/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/platform/os_detect.h
 * purpose : OS detection and package manager probing interface
 *
 * This module identifies the host operating system and detects which
 * package managers are installed on the system.
 *
 * The detection process is performed once at startup and the result
 * is passed to the registry layer.
 *
 * Platform implementations:
 *
 *   src/platform/unix/os_detect_unix.c
 *   src/platform/windows/os_detect_win.c
 *
 * ──────────────────────────────────────────────────────────────────────────
 * Detection lifecycle
 *
 *   1. upo_os_detect()
 *        Detect OS family and distribution.
 *
 *   2. upo_managers_detect()
 *        Probe known package manager binaries.
 *
 *   3. registry initialization
 *        Builds manager registry from detection results.
 *
 * ──────────────────────────────────────────────────────────────────────────
 * Probing strategy
 *
 * Each manager probe executes:
 *
 *     <binary> <version_flag>
 *
 * Example:
 *
 *     apt --version
 *
 * If the exit code matches expected_exit_code the manager is considered
 * available. The first line of stdout is captured as the version string.
 *
 * ──────────────────────────────────────────────────────────────────────────
 * Design goals
 *
 *   Portability
 *     No platform types exposed in this header.
 *
 *   Reliability
 *     Managers must successfully execute a probe command to be detected.
 *
 *   Maintainability
 *     Adding a manager requires only adding a probe entry.
 *
 */

#ifndef UPO_PLATFORM_OS_DETECT_H
#define UPO_PLATFORM_OS_DETECT_H

#include "core/error.h"
#include "platform/process.h"

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>


/* ──────────────────────────────────────────────────────────────────────────
 * Limits
 * ────────────────────────────────────────────────────────────────────────── */

#define UPO_MAX_DETECTED_MANAGERS   32
#define UPO_MAX_VERSION_LEN         128
#define UPO_MAX_DISTRO_LEN          64
#define UPO_MAX_MANAGER_ID_LEN      32
#define UPO_MAX_BINARY_NAME_LEN     64
#define UPO_MAX_BINARY_PATH_LEN     UPO_MAX_PATH_LEN


/* ──────────────────────────────────────────────────────────────────────────
 * OS Family
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * Broad operating system classification.
 */

typedef enum {

    UPO_OS_UNKNOWN = 0,
    UPO_OS_LINUX,
    UPO_OS_MACOS,
    UPO_OS_WINDOWS,
    UPO_OS_BSD

} UPO_OsFamily;


/* ──────────────────────────────────────────────────────────────────────────
 * OS Information
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * Result of OS detection.
 */

typedef struct {

    UPO_OsFamily family;

    /*
     * Linux distributions populate this.
     *
     * Examples:
     *
     *   ubuntu
     *   fedora
     *   arch
     */

    char distro[UPO_MAX_DISTRO_LEN];

    /*
     * OS version string.
     */

    char version[UPO_MAX_VERSION_LEN];

} UPO_OsInfo;


/* ──────────────────────────────────────────────────────────────────────────
 * Manager Probe Description
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * Static description of how to detect a package manager.
 */

#define UPO_OS_ALL 0xFF

typedef struct {

    /*
     * Manager identifier.
     *
     * Examples:
     *
     *   apt
     *   pip
     *   npm
     */

    char manager_id[UPO_MAX_MANAGER_ID_LEN];

    /*
     * Binary name used for detection.
     */

    char binary_name[UPO_MAX_BINARY_NAME_LEN];

    /*
     * Argument used to query version.
     */

    char version_flag[UPO_MAX_ARG_LEN];

    /*
     * Expected exit code from probe execution.
     */

    int expected_exit_code;

    /*
     * Minimum version string required.
     *
     * Empty string disables version validation.
     */

    char min_version[UPO_MAX_VERSION_LEN];

    /*
     * Probe timeout.
     */

    uint32_t probe_timeout_ms;

    /*
     * Bitmask of applicable OS families.
     *
     * Bit i corresponds to (1 << UPO_OsFamily).
     */

    uint8_t applicable_os;

} UPO_ManagerProbe;


/* ──────────────────────────────────────────────────────────────────────────
 * Detected Manager
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    /*
     * Manager identifier.
     */

    char manager_id[UPO_MAX_MANAGER_ID_LEN];

    /*
     * Absolute binary path.
     */

    char binary_path[UPO_MAX_BINARY_PATH_LEN];

    /*
     * Version string captured during probe.
     */

    char version_str[UPO_MAX_VERSION_LEN];

    /*
     * Whether probe confirmed manager availability.
     */

    bool available;

} UPO_DetectedManager;


/* ──────────────────────────────────────────────────────────────────────────
 * Detection Result
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    /*
     * OS information.
     */

    UPO_OsInfo os;

    /*
     * Detected managers.
     */

    UPO_DetectedManager managers[UPO_MAX_DETECTED_MANAGERS];

    /*
     * Number of valid entries in managers[].
     */

    size_t manager_count;

} UPO_DetectionResult;


/* ──────────────────────────────────────────────────────────────────────────
 * API
 * ────────────────────────────────────────────────────────────────────────── */


/*
 * Detect operating system.
 */

UPO_Result upo_os_detect(
    UPO_OsInfo *info_out
);


/*
 * Probe a single package manager.
 */

UPO_Result upo_manager_probe(
    const UPO_ManagerProbe *probe,
    UPO_DetectedManager    *result_out
);


/*
 * Detect all supported package managers.
 */

UPO_Result upo_managers_detect(
    UPO_DetectionResult *result_out
);


/*
 * Convert OS family enum to readable string.
 */

const char *upo_os_family_str(
    UPO_OsFamily family
);


/*
 * Debug print detection results.
 */

void upo_detection_result_debug_print(
    const UPO_DetectionResult *result
);


#endif /* UPO_PLATFORM_OS_DETECT_H */