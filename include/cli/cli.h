/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/cli/cli.h
 * purpose : Top-level CLI entry point
 *
 * The CLI layer wires together the entire execution pipeline:
 *
 *   parse → validate → detect → registry → route → execute → format
 *
 * Called directly from main().
 */

#ifndef UPO_CLI_CLI_H
#define UPO_CLI_CLI_H

#include "core/error.h"
#include "core/command.h"
#include "core/orchestrator.h"
#include "cli/parser.h"

/* ──────────────────────────────────────────────────────────────
 * Exit codes
 * ────────────────────────────────────────────────────────────── */

#define UPO_EXIT_OK        0
#define UPO_EXIT_FAIL      1
#define UPO_EXIT_USAGE     2
#define UPO_EXIT_INTERNAL  3

/* ──────────────────────────────────────────────────────────────
 * API
 * ────────────────────────────────────────────────────────────── */

/*
 * upo_cli_run
 *
 * Main CLI driver used by main().
 *
 * Execution pipeline:
 *
 *   1. parse        → upo_parse_args()
 *   2. validate     → upo_command_validate()
 *   3. detect       → upo_managers_detect()
 *   4. init         → upo_registry_init()
 *   5. route        → upo_registry_route()
 *   6. execute      → upo_orchestrator_exec()
 *   7. format       → upo_format_result()
 *
 * Returns a process exit code:
 *
 *   UPO_EXIT_OK       success
 *   UPO_EXIT_FAIL     package operations failed
 *   UPO_EXIT_USAGE    invalid user input
 *   UPO_EXIT_INTERNAL internal infrastructure failure
 */

int upo_cli_run(int argc, const char *argv[]);

#endif /* UPO_CLI_CLI_H */