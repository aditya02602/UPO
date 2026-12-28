# UPO — Universal Package Orchestrator

**One command-line interface for many package managers, written in C.**

UPO wraps `apt`, `dnf`, `pacman`, `brew`, `pip`, `npm` and `cargo` behind a single command. Give it a package name and it works out which managers offer it, asks you to choose if there is more than one, and runs the native tool for you.

```bash
upo install requests
```

```text
upo: 'requests' found in multiple managers:
  [1] Python (pip)             [python]  (already installed)
  [2] Node.js (npm)            [javascript]
Select manager (1-2):
```

> **Status:** early development (v0.1.0). Developed and tested on Linux. See [Known limitations](#known-limitations).

## Why UPO?

Developers routinely switch between system and language package managers, each with its own verbs and flags (`apt remove`, `pacman -R`, `pip uninstall`). UPO gives them one vocabulary. It does not replace those tools or resolve dependencies itself; it routes your request to them.

## Features

- **Unified commands:** `install`, `remove`, `update` and `upgrade`.
- **Smart routing:** finds which managers offer a package, so you don't have to say.
- **Disambiguation:** prompts when several managers match, listing system managers first.
- **Installed-state awareness:** tells you when there is nothing to do.
- **Explicit routing:** `--manager <id>` skips discovery, and can be repeated to mix ecosystems.
- **Batching:** packages for the same manager go into a single native command.
- **Dry run:** shows the exact command without executing it.
- **No shell invocation:** commands are launched with `fork` and `execv`/`execvp` using argument arrays, which avoids shell injection.
- **Input validation and timeouts:** package names and manager IDs are checked, and child processes have time limits.

## Supported package managers

| ID | Ecosystem | install | remove | update | upgrade* | Discovery method |
|---|---|:-:|:-:|:-:|:-:|---|
| `apt` | Debian/Ubuntu | ✓ | ✓ | ✓ | ✓ | `apt-cache show` |
| `dnf` | Fedora/RHEL | ✓ | ✓ | ✓ | ✓ | `dnf info --cacheonly` |
| `pacman` | Arch Linux | ✓ | ✓ | ✓ | ✓ | `pacman -Si` |
| `brew` | Homebrew (detected on macOS) | ✓ | ✓ | ✓ | ✓ | Homebrew API |
| `pip` | Python (via `pip3`) | ✓ | ✓ | ✓ | | PyPI API |
| `npm` | Node.js (global installs) | ✓ | ✓ | ✓ | | npm registry |
| `cargo` | Rust | ✓ | ✓ | ✓ | | crates.io API |

\* `upgrade` is declared for these managers but does not yet execute (see [Known limitations](#known-limitations)).

## Getting started

### Requirements

- A Linux system
- A C11 compiler such as GCC
- At least one supported package manager
- `curl` or `wget`, for online package discovery

### Build

```bash
git clone https://github.com/aditya02602/UPO.git
cd UPO
mkdir -p build
gcc -std=c11 -Wall -Wextra -Iinclude \
    src/main.c src/cli/*.c src/core/*.c src/managers/*.c src/platform/unix/*.c \
    -o build/upo
```

Optionally, install it on your `PATH`:

```bash
sudo install -m 755 build/upo /usr/local/bin/upo
```

## Usage

```text
upo <operation> [options] [packages...]
```

```bash
upo install ripgrep                      # discover, then install
upo remove ripgrep                       # offers managers that have it installed
upo update requests                      # update a package

upo install --manager pip requests flask # choose the manager yourself
upo install --manager pip flask --manager npm express

upo install --dry-run --manager pip requests
```

A dry run prints the command UPO would have run:

```text
[upo exec] dry_run=1 search_path=0 inherit_env=1
[upo exec] argv: "/usr/bin/pip3" "install" "requests"
[upo exec] timeout=120000ms
[dry-run] no changes were made
[pip] install succeeded (1 package)

[upo] 1 batch executed — 1 succeeded, 0 failed
```

### Options

| Option | Description |
|---|---|
| `--manager <id>` | Route the packages that follow to this manager |
| `-y`, `--yes` | Pass the non-interactive flag to `apt`, `dnf` and `pacman` |
| `--dry-run` | Show the command without executing it |
| `--ignore-errors` | Continue with remaining batches after a failure |
| `-v`, `--verbose` | Accepted, not yet implemented |
| `--no-confirm` | Accepted, not yet implemented |
| `-h`, `--help` | Show help |
| `--version` | Show version |

System package managers usually need root. UPO does not elevate privileges itself, so run it with `sudo` where the native tool would require it.

### Exit codes

| Code | Meaning |
|:-:|---|
| `0` | Success |
| `1` | A package operation failed |
| `2` | Usage, routing or selection error |
| `3` | Internal failure |

## How it works

```text
parse → validate → detect managers → build registry → route → execute → format
```

1. **Parse and validate** the arguments into a command model.
2. **Detect** the package managers on this machine.
3. **Discover** where each package is available, through registry APIs or native queries.
4. **Route** packages into one batch per manager.
5. **Execute** each batch through the platform process layer.
6. **Report** the result of every batch and a summary.

Each manager is one entry in a table in `registry.c`, supplying its ID, priority, supported operations and three functions: `build_spec`, `probe_package` and `probe_installed`.

## Project structure

```text
UPO/
├── include/            # Public headers (cli, core, platform)
├── src/
│   ├── main.c          # Entry point
│   ├── cli/            # Argument parsing, routing prompts, output
│   ├── core/           # Command model, registry, orchestrator, errors
│   ├── managers/       # One adapter per package manager
│   └── platform/       # OS detection, processes, paths, HTTP checks
├── tests/unit/         # Unit tests
└── docs/
```

## Testing

There are eight self-contained test suites with no external framework. To build and run them all:

```bash
for t in tests/unit/*.c; do
  gcc -std=c11 -Iinclude "$t" \
      src/cli/*.c src/core/*.c src/managers/*.c src/platform/unix/*.c \
      -o /tmp/upo_test && /tmp/upo_test
done
```

All 469 tests passed on Ubuntu 24.04 with GCC 13.3. They cover the parser, command model, errors, orchestrator, registry, OS detection, paths and process execution.

## Adding a package manager

1. Create `src/managers/<name>.c` with the `build_spec`, `probe_package` and `probe_installed` functions.
2. Declare them and add an entry to `MANAGER_TABLE` in `src/core/registry.c`.
3. Add a detection entry in `src/platform/unix/os_detect_unix.c`.

## Known limitations

- `upo upgrade` runs no commands: with no packages, no batches are created.
- When installing or updating several packages without `--manager`, one that is reported as already installed can still be routed and run if another package in the command needs action.
- `--verbose` and `--no-confirm` have no effect yet.
- Windows is not supported; its platform files are empty placeholders.
- macOS has not been tested.
- The CMake configuration is not written yet.
- The selection prompt still appears when `--yes` is used.
- A package with the same name in two ecosystems may be unrelated software, so check your selection.

## Roadmap

- [ ] Make `upgrade` work across managers
- [ ] Fix skipping of already-installed packages in multi-package commands
- [ ] Add a CMake build and CI
- [ ] Implement verbose output
- [ ] Add integration tests
- [ ] Test on macOS and add Windows support

## Author

**Aditya Panda** · [@aditya02602](https://github.com/aditya02602)