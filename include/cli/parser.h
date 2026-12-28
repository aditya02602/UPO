/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/cli/parser.h
 * purpose : Parse argc/argv into a UPO_Command ready for routing
 * depends : core/error.h, core/command.h
 *
 * Parser lifecycle:
 *
 *   1. upo_parse_result_init(&result)
 *   2. upo_parse_args(argc, argv, &cmd, &result)
 *
 *   Result handling:
 *
 *     UPO_PARSE_OK
 *         cmd is populated → call upo_command_validate()
 *         then pass to registry routing.
 *
 *     UPO_PARSE_HELP
 *         print help text and exit(0)
 *
 *     UPO_PARSE_VERSION
 *         print version and exit(0)
 *
 *     UPO_PARSE_ERROR
 *         print result.message and exit(1)
 *
 * Command grammar:
 *
 *   upo <operation> [options] [packages...]
 *
 * Operations:
 *
 *   install   → UPO_OP_INSTALL
 *   remove    → UPO_OP_REMOVE
 *   update    → UPO_OP_UPDATE
 *   upgrade   → UPO_OP_UPGRADE_ALL
 *
 * Options:
 *
 *   -y, --yes
 *   --dry-run
 *   -v, --verbose
 *   --no-confirm
 *   --ignore-errors
 *
 *   --manager <id>
 *        route following packages to a specific manager
 *        scope persists until another --manager appears
 *
 * Global options:
 *
 *   -h, --help
 *   --version
 */

#ifndef UPO_CLI_PARSER_H
#define UPO_CLI_PARSER_H

#include "core/error.h"
#include "core/command.h"

#include <stddef.h>
#include <stdbool.h>

#define UPO_PARSE_MSG_MAX 256

/* ───────────────────────────────────────────────────────────────
 * Parse result type
 * ─────────────────────────────────────────────────────────────── */

typedef enum
{
    UPO_PARSE_OK = 0,
    UPO_PARSE_HELP,
    UPO_PARSE_VERSION,
    UPO_PARSE_ERROR
} UPO_ParseKind;

/* ───────────────────────────────────────────────────────────────
 * Parse result structure
 * ─────────────────────────────────────────────────────────────── */

typedef struct
{
    UPO_ParseKind kind;

    char message[UPO_PARSE_MSG_MAX];

    /* operation context where error occurred */
    UPO_Operation operation_ctx;

} UPO_ParseResult;

/* ───────────────────────────────────────────────────────────────
 * API
 * ─────────────────────────────────────────────────────────────── */

void upo_parse_result_init(UPO_ParseResult *result);

void upo_parse_args(
        int argc,
        const char *argv[],
        UPO_Command *cmd,
        UPO_ParseResult *result
);

bool upo_operation_from_str(
        const char *str,
        UPO_Operation *op
);

const char *upo_parse_help_text(void);

const char *upo_parse_version_text(void);

#endif /* UPO_CLI_PARSER_H */