#define _POSIX_C_SOURCE 200809L

/*
 * upo — Universal Package Orchestrator
 *
 * main entry point
 */

#include "cli/cli.h"

int main(int argc, char *argv[])
{
    return upo_cli_run(argc, (const char **)argv);
}