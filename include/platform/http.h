#ifndef UPO_PLATFORM_HTTP_H
#define UPO_PLATFORM_HTTP_H

/*
 * upo — Universal Package Orchestrator
 *
 * file    : include/platform/http.h
 * purpose : Lightweight HTTP availability check
 *
 * Checks whether a URL returns HTTP 200.
 * Used by probe routing to query online package registries.
 *
 * Implementation strategy (in priority order):
 *
 *   1. curl  — curl -s -o /dev/null -w "%{http_code}" <url>
 *              reads stdout, checks for "200"
 *
 *   2. wget  — wget -q -O /dev/null <url>
 *              checks exit code == 0
 *
 *   3. neither available — returns UPO_FAIL so caller falls back
 *              to subprocess probe
 *
 * No persistent state. No global initialisation required.
 * Thread-unsafe (uses mkstemp temp files internally).
 */

#include "core/error.h"
#include <stdbool.h>

/*
 * upo_http_check
 *
 * Fires a HEAD-equivalent request to url and reports whether it
 * returned HTTP 200.
 *
 * Parameters:
 *   url       — fully qualified URL, must be non-null and non-empty
 *   found_out — set to true if HTTP 200 received, false otherwise
 *
 * Returns:
 *   UPO_OK()   — check completed successfully (found_out is valid)
 *   UPO_FAIL() — could not run check (no curl/wget, exec failure)
 *                caller should fall back to subprocess probe
 *
 * A 404 or other non-200 response is NOT an error — it sets
 * found_out=false and returns UPO_OK().
 */
UPO_Result upo_http_check(const char *url, bool *found_out);

#endif /* UPO_PLATFORM_HTTP_H */