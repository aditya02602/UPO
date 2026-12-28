/*
 * upo — Universal Package Orchestrator
 *
 * file    : src/platform/unix/process_unix.c
 * purpose : Unix implementation of process execution contract
 *
 * Implements:
 *   upo_exec_spec_init()
 *   upo_exec_spec_validate()
 *   upo_process_exec()
 *   upo_exec_spec_debug_print()
 *
 * Platform: POSIX systems (Linux, macOS, BSD)
 *
 * Design goals:
 *
 *   Security
 *     • No shell execution
 *     • Only execv/execvp used
 *
 *   Reliability
 *     • Timeout enforcement
 *     • Full error propagation
 *     • No zombie processes
 *
 *   Portability
 *     • Strict POSIX APIs
 *
 */

#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE

#include "platform/process.h"
#include "core/error.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>

#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>


/* ────────────────────────────────────────────────────────────── */
/* Internal constants                                             */
/* ────────────────────────────────────────────────────────────── */

#define UPO_POLL_INTERVAL_MS 10
#define UPO_NULL_DEVICE "/dev/null"


/* ────────────────────────────────────────────────────────────── */
/* Helper: open redirect target                                  */
/* ────────────────────────────────────────────────────────────── */

static int open_redirect(const char *path, int role)
{
    if (role == STDIN_FILENO)
        return open(path, O_RDONLY | O_CLOEXEC);

    if (role == STDOUT_FILENO || role == STDERR_FILENO)
        return open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

    return -1;
}


/* ────────────────────────────────────────────────────────────── */
/* Monotonic clock helper                                        */
/* ────────────────────────────────────────────────────────────── */

static uint64_t now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return (uint64_t)time(NULL) * 1000ULL;

    return (uint64_t)ts.tv_sec * 1000ULL +
           (uint64_t)ts.tv_nsec / 1000000ULL;
}


/* ────────────────────────────────────────────────────────────── */
/* Sleep helper                                                   */
/* ────────────────────────────────────────────────────────────── */

static void sleep_ms(uint32_t ms)
{
    struct timespec ts;

    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;

    while (nanosleep(&ts, &ts) != 0) {
        if (errno != EINTR)
            break;
    }
}


/* ────────────────────────────────────────────────────────────── */
/* Wait for child with timeout                                   */
/* ────────────────────────────────────────────────────────────── */

static void wait_for_child(pid_t pid,
                           uint32_t timeout_ms,
                           UPO_ExecResult *result)
{
    int status = 0;

    if (timeout_ms == 0) {

        for (;;) {

            pid_t r = waitpid(pid, &status, 0);

            if (r == pid)
                break;

            if (r < 0) {
                if (errno == EINTR)
                    continue;

                result->exit_code = -1;
                return;
            }
        }

    } else {

        uint64_t deadline = now_ms() + timeout_ms;

        for (;;) {

            pid_t r = waitpid(pid, &status, WNOHANG);

            if (r == pid)
                break;

            if (r < 0) {

                if (errno == EINTR)
                    continue;

                result->exit_code = -1;
                return;
            }

            if (now_ms() >= deadline) {

                if (killpg(pid, SIGKILL) < 0) {
                    /* process group may already be gone */
                }

                for (;;) {
                    pid_t wr = waitpid(pid, &status, 0);

                    if (wr == pid || (wr < 0 && errno != EINTR))
                        break;
                }

                result->timed_out = true;
                result->exit_code = -1;
                return;
            }

            sleep_ms(UPO_POLL_INTERVAL_MS);
        }
    }

    if (WIFEXITED(status)) {

        result->exit_code = WEXITSTATUS(status);
        result->signal_killed = false;
        result->signal_num = 0;

    } else if (WIFSIGNALED(status)) {

        result->signal_killed = true;
        result->signal_num = WTERMSIG(status);
        result->exit_code = -1;

    } else {

        result->exit_code = -1;
    }
}


/* ────────────────────────────────────────────────────────────── */
/* Public API: exec spec init                                    */
/* ────────────────────────────────────────────────────────────── */

void upo_exec_spec_init(UPO_ExecSpec *spec)
{
    if (!spec)
        return;

    memset(spec, 0, sizeof(UPO_ExecSpec));
}


/* ────────────────────────────────────────────────────────────── */
/* Public API: spec validation                                   */
/* ────────────────────────────────────────────────────────────── */

UPO_Result upo_exec_spec_validate(const UPO_ExecSpec *spec)
{
    if (!spec)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null exec spec");

    if (!spec->argv[0] || spec->argv[0][0] == '\0')
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "missing argv[0]");

    bool null_found = false;

    for (size_t i = 0; i < UPO_MAX_ARGS; i++) {

        if (spec->argv[i] == NULL) {
            null_found = true;
            break;
        }
    }

    if (!null_found)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "argv not null terminated");

    if (!spec->flags.inherit_env) {

        bool env_null = false;

        for (size_t i = 0; i < UPO_MAX_ENV_VARS; i++) {

            if (spec->env[i] == NULL) {
                env_null = true;
                break;
            }
        }

        if (!env_null)
            return UPO_FAIL(
                UPO_ERR_INVALID_ARGUMENT,
                "env not null terminated"
            );
    }

    return UPO_OK();
}


/* ────────────────────────────────────────────────────────────── */
/* Public API: process execution                                 */
/* ────────────────────────────────────────────────────────────── */

UPO_Result upo_process_exec(const UPO_ExecSpec *spec,
                            UPO_ExecResult *result)
{
    if (!spec)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null spec");

    if (!result)
        return UPO_FAIL(UPO_ERR_INVALID_ARGUMENT, "null result");

    UPO_Result vr = upo_exec_spec_validate(spec);

    if (!vr.ok)
        return vr;

    if (spec->flags.dry_run) {

        upo_exec_spec_debug_print(spec);

        memset(result, 0, sizeof(UPO_ExecResult));
        result->exit_code = 0;

        return UPO_OK();
    }

    int fd_in  = -1;
    int fd_out = -1;
    int fd_err = -1;

    /*
     * Only redirect stdin if explicitly set.
     * When stdin_path is empty, the child inherits the parent's
     * stdin — allowing interactive prompts (e.g. apt Y/n) to work.
     */
    if (spec->stdin_path[0]) {

        fd_in = open_redirect(spec->stdin_path, STDIN_FILENO);

        if (fd_in < 0)
            return UPO_FAIL(UPO_ERR_IO, "stdin redirect failed");
    }

    if (spec->stdout_path[0]) {

        fd_out = open_redirect(spec->stdout_path, STDOUT_FILENO);

        if (fd_out < 0) {
            if (fd_in >= 0) close(fd_in);
            return UPO_FAIL(UPO_ERR_IO, "stdout redirect failed");
        }
    }

    if (spec->stderr_path[0]) {

        fd_err = open_redirect(spec->stderr_path, STDERR_FILENO);

        if (fd_err < 0) {

            if (fd_in  >= 0) close(fd_in);
            if (fd_out >= 0) close(fd_out);

            return UPO_FAIL(UPO_ERR_IO, "stderr redirect failed");
        }
    }

    pid_t pid = fork();

    if (pid < 0) {

        int saved = errno;

        if (fd_in  >= 0) close(fd_in);
        if (fd_out >= 0) close(fd_out);
        if (fd_err >= 0) close(fd_err);

        errno = saved;

        return UPO_FAIL(UPO_ERR_PROCESS_SPAWN, "fork failed");
    }

    if (pid == 0) {

        setsid();

        if (fd_in  >= 0 && dup2(fd_in,  STDIN_FILENO)  < 0) _exit(127);
        if (fd_out >= 0 && dup2(fd_out, STDOUT_FILENO) < 0) _exit(127);
        if (fd_err >= 0 && dup2(fd_err, STDERR_FILENO) < 0) _exit(127);

        if (fd_in  >= 0) close(fd_in);
        if (fd_out >= 0) close(fd_out);
        if (fd_err >= 0) close(fd_err);

        if (spec->cwd[0] && chdir(spec->cwd) < 0)
            _exit(127);

        if (spec->flags.inherit_env) {

            if (spec->flags.search_path)
                execvp(spec->argv[0], (char * const *)spec->argv);
            else
                execv(spec->argv[0], (char * const *)spec->argv);

        } else {

            execve(spec->argv[0],
                   (char * const *)spec->argv,
                   (char * const *)spec->env);
        }

        _exit(127);
    }

    if (fd_in  >= 0) close(fd_in);
    if (fd_out >= 0) close(fd_out);
    if (fd_err >= 0) close(fd_err);

    memset(result, 0, sizeof(UPO_ExecResult));

    wait_for_child(pid, spec->timeout_ms, result);

    return UPO_OK();
}


/* ────────────────────────────────────────────────────────────── */
/* Debug printing                                                */
/* ────────────────────────────────────────────────────────────── */

void upo_exec_spec_debug_print(const UPO_ExecSpec *spec)
{
    if (!spec) {
        fprintf(stderr, "[upo exec] (null spec)\n");
        return;
    }

    fprintf(stderr,
        "[upo exec] dry_run=%d search_path=%d inherit_env=%d\n",
        spec->flags.dry_run,
        spec->flags.search_path,
        spec->flags.inherit_env);

    fprintf(stderr, "[upo exec] argv:");

    for (size_t i = 0; i < UPO_MAX_ARGS && spec->argv[i]; i++)
        fprintf(stderr, " \"%s\"", spec->argv[i]);

    fprintf(stderr, "\n");

    if (spec->timeout_ms)
        fprintf(stderr, "[upo exec] timeout=%ums\n", spec->timeout_ms);

    if (spec->stdin_path[0])
        fprintf(stderr, "[upo exec] stdin  → %s\n", spec->stdin_path);

    if (spec->stdout_path[0])
        fprintf(stderr, "[upo exec] stdout → %s\n", spec->stdout_path);

    if (spec->stderr_path[0])
        fprintf(stderr, "[upo exec] stderr → %s\n", spec->stderr_path);

    if (spec->cwd[0])
        fprintf(stderr, "[upo exec] cwd    = %s\n", spec->cwd);
}