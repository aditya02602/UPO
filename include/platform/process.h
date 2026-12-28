/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/core/process.h
 * purpose : OS-agnostic contract for child process execution
 *
 * This header defines the data model and API for executing external
 * processes.  It intentionally contains **no OS-specific logic**.
 *
 * Platform implementations live in:
 *
 *   src/platform/unix/process_unix.c
 *   src/platform/windows/process_win.c
 *
 * The orchestrator and registry interact only with this interface.
 *
 * ──────────────────────────────────────────────────────────────────────────
 * Design Goals
 *
 *   Security
 *     • No shell execution — only execv/execvp/CreateProcess
 *     • Arguments passed as argv[] vectors
 *
 *   Reliability
 *     • Optional timeout enforcement
 *     • Structured result reporting
 *
 *   Portability
 *     • No platform types exposed here
 *     • Implementations plug in underneath
 *
 * ──────────────────────────────────────────────────────────────────────────
 * Execution lifecycle
 *
 *   1. upo_exec_spec_init()
 *   2. populate UPO_ExecSpec fields
 *   3. upo_exec_spec_validate()
 *   4. upo_process_exec()
 *   5. inspect UPO_ExecResult
 *
 */

#ifndef UPO_CORE_PROCESS_H
#define UPO_CORE_PROCESS_H

#include "core/error.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>


/* ──────────────────────────────────────────────────────────────────────────
 * Limits
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * Maximum number of argv entries including NULL terminator.
 *
 * Example:
 *
 *   argv[0] = "apt"
 *   argv[1] = "install"
 *   argv[2] = "curl"
 *   argv[3] = NULL
 */

#define UPO_MAX_ARGS        64

/*
 * Maximum length of any individual argument string.
 */

#define UPO_MAX_ARG_LEN     512

/*
 * Maximum environment variables when env isolation is used.
 */

#define UPO_MAX_ENV_VARS    128

/*
 * Maximum path length used throughout the platform layer.
 */

#define UPO_MAX_PATH_LEN    4096


/* ──────────────────────────────────────────────────────────────────────────
 * Execution Flags
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    /*
     * dry_run
     *
     * When true the command is printed via
     * upo_exec_spec_debug_print() but **never executed**.
     *
     * Result will always return:
     *
     *   exit_code = 0
     *   timed_out = false
     */

    bool dry_run;


    /*
     * inherit_env
     *
     * true
     *   Child inherits parent environment entirely.
     *
     * false
     *   Child receives only variables defined in spec.env[].
     *
     * When false the env array must be NULL terminated.
     */

    bool inherit_env;


    /*
     * search_path
     *
     * true
     *   argv[0] resolved via PATH (execvp behaviour)
     *
     * false
     *   argv[0] must be an absolute path.
     */

    bool search_path;

} UPO_ExecFlags;


/* ──────────────────────────────────────────────────────────────────────────
 * Execution Specification
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * UPO_ExecSpec
 *
 * Describes a complete process execution request.
 *
 * Pointer ownership:
 *
 *   argv[] and env[] contain **borrowed pointers**.
 *   The caller retains ownership and must ensure they remain valid
 *   for the entire duration of upo_process_exec().
 */

typedef struct {

    /*
     * Command arguments
     */

    const char *argv[UPO_MAX_ARGS];


    /*
     * Environment variables ("KEY=VALUE")
     */

    const char *env[UPO_MAX_ENV_VARS];


    /*
     * Input redirection
     *
     * "" = platform null device
     */

    char stdin_path[UPO_MAX_PATH_LEN];


    /*
     * Output redirection
     *
     * "" = inherit parent's stdout
     */

    char stdout_path[UPO_MAX_PATH_LEN];


    /*
     * Error redirection
     *
     * "" = inherit parent's stderr
     */

    char stderr_path[UPO_MAX_PATH_LEN];


    /*
     * Working directory
     *
     * "" = inherit parent cwd
     */

    char cwd[UPO_MAX_PATH_LEN];


    /*
     * Execution timeout
     *
     * 0 = unlimited
     */

    uint32_t timeout_ms;


    /*
     * Behaviour flags
     */

    UPO_ExecFlags flags;

} UPO_ExecSpec;


/* ──────────────────────────────────────────────────────────────────────────
 * Execution Result
 * ────────────────────────────────────────────────────────────────────────── */

typedef struct {

    /*
     * Exit code returned by process.
     *
     * Only meaningful if:
     *
     *   !timed_out && !signal_killed
     */

    int exit_code;


    /*
     * true if process exceeded timeout
     */

    bool timed_out;


    /*
     * true if process was terminated by signal
     * (Unix only)
     */

    bool signal_killed;


    /*
     * Signal number when signal_killed == true
     */

    int signal_num;

} UPO_ExecResult;


/* ──────────────────────────────────────────────────────────────────────────
 * API
 * ────────────────────────────────────────────────────────────────────────── */

/*
 * upo_exec_spec_init
 *
 * Zero-initialize a UPO_ExecSpec structure.
 */

void upo_exec_spec_init(UPO_ExecSpec *spec);


/*
 * upo_exec_spec_validate
 *
 * Verify that a specification is valid before execution.
 *
 * Checks include:
 *
 *   • argv[0] exists
 *   • argv NULL-terminated
 *   • env NULL-terminated when inherit_env=false
 *   • argument count limits
 *
 */

UPO_Result upo_exec_spec_validate(const UPO_ExecSpec *spec);


/*
 * upo_process_exec
 *
 * Execute a process described by spec.
 *
 * Returns:
 *
 *   UPO_OK()
 *     process spawned successfully
 *
 *   UPO_FAIL(UPO_ERR_PROCESS_SPAWN)
 *     process could not be started
 */

UPO_Result upo_process_exec(
    const UPO_ExecSpec *spec,
    UPO_ExecResult     *result_out
);


/*
 * upo_exec_spec_debug_print
 *
 * Print a readable representation of a spec.
 *
 * Used for:
 *   • dry_run
 *   • diagnostics
 */

void upo_exec_spec_debug_print(const UPO_ExecSpec *spec);


#endif /* UPO_CORE_PROCESS_H */