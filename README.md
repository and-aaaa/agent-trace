# agent-trace

Local observability for a command and its child processes on Linux: process,
file, and network activity recorded with eBPF, stored in SQLite, and shown in a
local dashboard (see `PRD.md`). This repository is an assignment prototype in
progress: only the development environment and the daemon build skeleton exist
so far.

Related documents: `PRD.md` (the supplied PRD, converted from PDF),
`DECISION.md` (gaps, interpretations, and decisions), `docs/DEV_LOG.md`
(commands and results), `CLAUDE.md` (working rules for this assignment).

## Repository layout

All source code is under `src/` (DEC-021):

| Path | Contents |
|---|---|
| `src/daemon/` | `agent-traced` (C++23, eBPF): `src/` program, `lib/` libraries, `tests/`, `external/` submodules libbpf v1.8.0 and bpftool v7.8.1 |
| `src/monitor/` | Rust workspace: `cli` (`agent-trace`), `server`, `dashboard` (Dioxus web), `daemon-client`, `api-types` |
| `src/proto/` | CON-daemon-api contract `agenttrace/v1/daemon.proto` and vendored `google/rpc` protos |
| `build/` | build outputs (not tracked): `build/daemon/agent-traced`, `build/monitor/agent-trace` |
| `docs/` | `DEV_LOG.md`, `PROTO_RECONSTRUCTION.md`, superseded `DECISIONS.md` |

## Status against the PRD

Status words: **verified** = run and checked on the development machine;
**built** = compiles and unprivileged tests pass, privileged check pending;
**not started**.

| PRD feature | Scope | Status |
|---|---|---|
| FEAT-000 | Development environment, tool versions | verified; `src/proto/` is compiled by `protoc` in every `make` (DEC-003) |
| FEAT-001 | Daemon build skeleton: Makefile, `lib/common`, one eBPF program (`exec_count`) attached by `agent-traced`, unit and privileged tests, fmt/lint, CI | verified except lint and CI: build, unit tests, real eBPF attach (`sudo build/daemon/agent-traced`), and real exec observation (`sudo make test-privileged`, count == 1 after the WSL 2 PID-namespace fix, DEC-005). `make lint-daemon` pending clang-tidy-19 (DEC-006). CI workflow written, never run (no remote) |
| 1단계 RUN flow (DEC-017) | Daemon: process fork/exec/exit capture per session, masking, SQLite store, gRPC API on a Unix socket (`src/proto/`, DEC-004). Monitor: `agent-trace run`, `monitor`, `stop`, `daemon status`; local dashboard (session list, session timeline, filters, loss marker, themes) | verified with the real daemon on WSL 2: a `run` session's real events (11) stored, shown in Chrome with `--token=***` masking and exit code 3, and shown again after a daemon restart. Not checked: filter controls and dark theme in the browser, `stop` against a live session |
| Other FEAT-002 … FEAT-020 | File/network capture, alerts and rules, WATCH, config, `daemon start/stop`, web demo, release, NFR measurement | not started (scope decided after the RUN flow, DEC-017) |

Not implemented: `agent-trace watch`, `agent-trace daemon start|stop`
(start the daemon with `sudo build/daemon/agent-traced`), file and network
events, alerts, StreamEvents use by the dashboard (it polls ListEvents every
second), web demo, release binaries.

## Development environment

Supported platform: Ubuntu 24.04 x86_64 with a kernel ≥ 5.15 that exposes BTF
(`/sys/kernel/btf/vmlinux`). Checked on WSL 2 (Ubuntu 24.04.5, kernel
6.18.58.1-microsoft-standard-WSL2).

Install the packages (run by the owner; needs sudo):

```sh
sudo apt-get update
sudo apt-get install -y make g++ clang llvm clang-format clang-tidy clang-tidy-19 bear \
  pkg-config libelf-dev zlib1g-dev libcap-dev libgrpc++-dev protobuf-compiler-grpc \
  libprotobuf-dev protobuf-compiler libsqlite3-dev libtomlplusplus-dev libgtest-dev
```

`clang-tidy-19` is listed because clang-tidy 18 cannot parse libstdc++'s
`<expected>` (DEC-006). It has not been installed and checked yet.

Versions checked on the development machine:

| Tool / library | Version |
|---|---|
| GNU Make | 4.3 |
| g++ | 13.3.0 |
| clang, clang-format, llvm-strip | 18.1.3 |
| clang-tidy-19 | 19.1.1 available in Ubuntu 24.04; not yet installed or checked |
| bear | 3.1.3 |
| pkg-config | 1.8.1 |
| protoc / libprotobuf | 3.21.12 |
| gRPC C++ (grpc++, grpc_cpp_plugin) | 1.51.1 |
| SQLite | 3.45.1 |
| GoogleTest | 1.14.0 |
| libelf / zlib / libcap | 0.190 / 1.3 / 2.66 |
| toml++ | 3.4.0 |
| libbpf (submodule) | v1.8.0 |
| bpftool (submodule) | v7.8.1 |

Checks (no root needed), both passed:

```sh
pkg-config --exists grpc++ protobuf sqlite3 gtest_main && echo ok
ls -l /sys/kernel/btf/vmlinux
```

Monitor toolchain (DEC-019), installed per user without sudo:
Rust 1.100.1 via rustup with the `wasm32-unknown-unknown` target, and
`dx` 0.7.11 (crate `dioxus-cli` 0.7.11, listed by `cargo install --list`). On its first
release build `dx` downloads `wasm-opt` from GitHub into its own cache.

## Build

Commands reproduced on the development machine as a normal user, with their
results:

```sh
git submodule update --init --recursive   # ok
make                                      # exit 0, no warnings; builds build/daemon/agent-traced and build/monitor/agent-trace (dashboard embedded)
make test                                 # exit 0: daemon 40/40 unit tests, monitor 15/15 Rust tests
make lint-monitor                         # exit 0 (clippy -D warnings)
make -C monitor fmt-check                 # exit 0
make fmt-check-daemon                     # exit 0
make build-tests                          # exit 0, also builds the privileged test
build/daemon/agent-traced --version       # "agent-traced 0.0.0-dev", exit 0
build/daemon/agent-traced                 # as a normal user: one "agent-traced: error: ..." line, exit 1
build/monitor/agent-trace --version       # "agent-trace 0.0.0-dev", exit 0
build/monitor/agent-trace run -- no-such-cmd-xyz   # "...: command not found", exit 127
build/monitor/agent-trace run -- true     # daemon not running: "daemon is not running or cannot trace; ...", exit 125
build/monitor/agent-trace daemon status   # daemon not running: "agent-trace: daemon is not running", exit 3
build/monitor/agent-trace monitor         # daemon not running: error line, exit 1
```

Run by the owner with sudo (after `make build-tests`), with their results:

```sh
sudo make test-privileged                 # [  PASSED  ] 2 tests (exec count == 1; RUN session records the process tree)
sudo build/daemon/agent-traced            # "probes attached; listening on /run/agent-trace/agent-trace.sock"; Ctrl-C -> "SIGINT received, exiting", exit 0
                                          # (one later stop, after several Ctrl-C presses, showed exit code 130; cause not investigated)
```

With the daemon running (owner, sudo, in another terminal), as a normal user:

```sh
build/monitor/agent-trace daemon status   # "daemon running: version 0.0.0-dev, API v1, ...", exit 0
build/monitor/agent-trace monitor         # "dashboard at http://127.0.0.1:8730/"; open it in a browser
build/monitor/agent-trace run -- sh -c '/bin/true --token=fake-secret-value; sleep 1; exit 3'
                                          # "session <id> started (dashboard: http://127.0.0.1:8730/#/sessions/<id>, ...)"
                                          # "session <id> ended: 8 events, 0 alerts (0 critical), loss: none"; exit 3
```

In the browser the session shows 8 events (sh exec, `/bin/true --token=***`
created/exec/exit, sleep created/exec/exit, sh exit 3). After restarting the
daemon, the same URL shows the same ended session and events.

Not yet passing:

```sh
make lint-daemon                          # needs clang-tidy-19 (DEC-006); fails with clang-tidy 18
```

`sudo make test-privileged` stops with "run 'make build-tests' first" if its
binary is missing or older than the sources, so sudo never creates root-owned
files under `build/` (`find build -user root` printed nothing after the runs so
far).
