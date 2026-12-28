#define _POSIX_C_SOURCE 200809L

/*
 * src/cli/parser.c
 *
 * CLI argument parser for UPO.
 */

#include "cli/parser.h"
#include "core/command.h"

#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#define UPO_VERSION_STRING "upo 0.1.0"

/* ───────────────────────────────────────────────────────────────
 * Help text
 * ─────────────────────────────────────────────────────────────── */

static const char UPO_HELP_TEXT[] =
"upo — Universal Package Orchestrator\n"
"\n"
"Usage:\n"
"  upo <operation> [options] [packages...]\n"
"\n"
"Operations:\n"
"  install   Install one or more packages\n"
"  remove    Remove one or more packages\n"
"  update    Update one or more packages\n"
"  upgrade   Upgrade all installed packages\n"
"\n"
"Options:\n"
"  --manager <id>    Route packages to a specific manager\n"
"  -y, --yes         Assume yes to prompts\n"
"  --dry-run         Show actions without executing\n"
"  -v, --verbose     Verbose output\n"
"  --no-confirm      Skip upo confirmation prompts\n"
"  --ignore-errors   Continue on failure\n"
"  -h, --help        Show help\n"
"  --version         Show version\n";

/* ───────────────────────────────────────────────────────────────
 * Utility helpers
 * ─────────────────────────────────────────────────────────────── */

static bool is_flag(const char *arg)
{
    return arg && arg[0] == '-' && arg[1] != '\0';
}

static void set_error(
        UPO_ParseResult *result,
        UPO_Operation op,
        const char *msg)
{
    result->kind = UPO_PARSE_ERROR;
    result->operation_ctx = op;

    snprintf(result->message, UPO_PARSE_MSG_MAX, "%s", msg);
}

/* ───────────────────────────────────────────────────────────────
 * Public helpers
 * ─────────────────────────────────────────────────────────────── */

void upo_parse_result_init(UPO_ParseResult *result)
{
    if (!result) return;

    memset(result, 0, sizeof(*result));

    result->kind = UPO_PARSE_OK;
    result->operation_ctx = UPO_OP_INSTALL;
}

bool upo_operation_from_str(
        const char *str,
        UPO_Operation *op)
{
    if (!str || !op) return false;

    if (strcmp(str, "install") == 0)
    {
        *op = UPO_OP_INSTALL;
        return true;
    }

    if (strcmp(str, "remove") == 0)
    {
        *op = UPO_OP_REMOVE;
        return true;
    }

    if (strcmp(str, "update") == 0)
    {
        *op = UPO_OP_UPDATE;
        return true;
    }

    if (strcmp(str, "upgrade") == 0)
    {
        *op = UPO_OP_UPGRADE_ALL;
        return true;
    }

    return false;
}

const char *upo_parse_help_text(void)
{
    return UPO_HELP_TEXT;
}

const char *upo_parse_version_text(void)
{
    return UPO_VERSION_STRING;
}

/* ───────────────────────────────────────────────────────────────
 * Main parser
 * ─────────────────────────────────────────────────────────────── */

void upo_parse_args(
        int argc,
        const char *argv[],
        UPO_Command *cmd,
        UPO_ParseResult *result)
{
    if (!argv || !cmd || !result)
    {
        if (result)
            set_error(result, UPO_OP_INSTALL, "null argument");
        return;
    }

    upo_parse_result_init(result);
    upo_command_init(cmd);

    if (argc < 2)
    {
        result->kind = UPO_PARSE_HELP;
        return;
    }

    int i = 1;
    bool got_operation = false;

    char current_manager[UPO_MANAGER_ID_MAX];
    memset(current_manager, 0, sizeof(current_manager));

    /* global help/version */

    if (strcmp(argv[1], "-h") == 0 ||
        strcmp(argv[1], "--help") == 0)
    {
        result->kind = UPO_PARSE_HELP;
        return;
    }

    if (strcmp(argv[1], "--version") == 0)
    {
        result->kind = UPO_PARSE_VERSION;
        return;
    }

    while (i < argc)
    {
        const char *arg = argv[i];

        /* operation */

        if (!got_operation && !is_flag(arg))
        {
            UPO_Operation op;

            if (!upo_operation_from_str(arg, &op))
            {
                snprintf(result->message,
                         UPO_PARSE_MSG_MAX,
                         "unknown operation: '%s'",
                         arg);

                result->kind = UPO_PARSE_ERROR;
                return;
            }

            cmd->operation = op;
            result->operation_ctx = op;

            got_operation = true;
            i++;
            continue;
        }

        if (!got_operation)
        {
            set_error(result,
                      UPO_OP_INSTALL,
                      "expected operation before options");
            return;
        }

        /* help */

        if (strcmp(arg, "--help") == 0)
        {
            result->kind = UPO_PARSE_HELP;
            return;
        }

        /* flags */

        if (is_flag(arg))
        {
            if (strcmp(arg, "-y") == 0 ||
                strcmp(arg, "--yes") == 0)
            {
                cmd->flags.assume_yes = true;
                i++;
                continue;
            }

            if (strcmp(arg, "--dry-run") == 0)
            {
                cmd->flags.dry_run = true;
                i++;
                continue;
            }

            if (strcmp(arg, "-v") == 0 ||
                strcmp(arg, "--verbose") == 0)
            {
                cmd->flags.verbose = true;
                i++;
                continue;
            }

            if (strcmp(arg, "--no-confirm") == 0)
            {
                cmd->flags.no_confirm = true;
                i++;
                continue;
            }

            if (strcmp(arg, "--ignore-errors") == 0)
            {
                cmd->flags.ignore_errors = true;
                i++;
                continue;
            }

            if (strcmp(arg, "--manager") == 0)
            {
                if (i + 1 >= argc)
                {
                    set_error(result,
                              cmd->operation,
                              "--manager requires an id");
                    return;
                }

                const char *mgr = argv[++i];

                if (strlen(mgr) >= UPO_MANAGER_ID_MAX)
                {
                    set_error(result,
                              cmd->operation,
                              "manager id too long");
                    return;
                }

                strncpy(current_manager,
                        mgr,
                        UPO_MANAGER_ID_MAX - 1);

                current_manager[UPO_MANAGER_ID_MAX - 1] = '\0';

                i++;
                continue;
            }

            set_error(result, cmd->operation, "unknown flag");
            return;
        }

        /* packages */

        if (cmd->operation == UPO_OP_UPGRADE_ALL)
        {
            set_error(result,
                      cmd->operation,
                      "upgrade takes no packages");
            return;
        }

        UPO_Result r =
            upo_command_add_package(cmd,
                                    arg,
                                    current_manager);

        if (!r.ok)
        {
            set_error(result,
                      cmd->operation,
                      r.err.message);
            return;
        }

        i++;
    }

    if (!got_operation)
    {
        result->kind = UPO_PARSE_HELP;
        return;
    }

    if (cmd->operation != UPO_OP_UPGRADE_ALL &&
        cmd->package_count == 0)
    {
        set_error(result,
                  cmd->operation,
                  "operation requires at least one package");
        return;
    }

    result->kind = UPO_PARSE_OK;
}