/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/upo.h
 * purpose : Public master header for the UPO library.
 *
 * External programs only need:
 *
 *     #include <upo.h>
 *
 * This header aggregates all public interfaces of the system.
 *
 * NOTE
 * ----
 * Internal source files SHOULD include the specific headers they use
 * (e.g. "core/command.h") instead of relying on this umbrella header.
 *
 * This keeps compile dependencies minimal and improves build speed.
 */

#ifndef UPO_H
#define UPO_H

/* ──────────────────────────────────────────────────────────────
 * Core API
 * ────────────────────────────────────────────────────────────── */

#include "core/error.h"
#include "core/command.h"
#include "core/registry.h"
#include "core/orchestrator.h"

/* ──────────────────────────────────────────────────────────────
 * Platform Layer
 * ────────────────────────────────────────────────────────────── */

#include "platform/os_detect.h"
#include "platform/process.h"
#include "platform/path.h"

/* ──────────────────────────────────────────────────────────────
 * CLI Interface
 * ────────────────────────────────────────────────────────────── */

#include "cli/parser.h"
#include "cli/cli.h"

#endif /* UPO_H */