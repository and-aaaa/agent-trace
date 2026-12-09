# agent-trace PRD (Markdown conversion of the supplied PDF)

> **Source / conversion notice (not part of the original PRD).**
> - Source file: `agent-trace-PRD-en-comprehensive.pdf` (58 pages, "Version 3.0 · 9 December 2026 · English edition"), SHA-256 `0710a359eb37124a64b5a055601d6c110d1fdc3f4ffaa657376c9ec9acc79a23`.
> - Converted on 2026-12-09 with PyMuPDF 2.2 by `pdf2md.py`: text blocks and tables (`find_tables`) in page order; monospace text as code blocks; larger fonts as headings.
> - Wording is not edited. Removed only the running page header ("AGENT-TRACE / COMPREHENSIVE AI IMPLEMENTATION SPECIFICATION") and footer ("Version 3.0 · N"); page boundaries are kept as `<!-- page N -->` comments.
> - Known limits: diagrams drawn as graphics appear as their text labels only; table cell line breaks appear as `<br>`; heading levels are inferred from font size. When in doubt the PDF is authoritative.
> - Requirements added or interpreted during this project are **not** inserted here; see `DECISION.md`.
> - The Korean summary `agent-trace_PRD.pdf` (15 pages) is a separate document and is not converted here.


<!-- page 1 -->

## PRODUCT REQUIREMENTS DOCUMENT agent-trace

## Comprehensive AI-Agent Implementation Specification

A complete, human-reviewable specification for delegating product engineering to an AI coding agent—even when the project
owner is not familiar with the underlying technologies.

Version 3.0 · 9 December 2026 · English edition

Source baseline: all nine Markdown documents supplied in docs.zip. The source documents are preserved in the appendices; this
main body adds beginner-oriented explanations, diagrams, implementation guidance, and review workflows.

IMPORTANT — The agent must distinguish confirmed source requirements from explanatory guidance added in this
document. Explanations make the system understandable; they do not authorize changing a confirmed interface,
behavior, technology decision, or feature scope.


<!-- page 2 -->

## How to read and use this document

This document is written for two audiences at once. The project owner should be able to understand what is being built, why each
component exists, what the user will see, and how completion is verified. The implementation agent should be able to translate
each requirement into repository changes, code, tests, and a reviewable report.

The main body explains the product and the implementation model. The source appendices reproduce the original architecture,
product, requirements, module, contract, feature, and report-template documents. The original source remains the authority for
detailed behavior where this PRD does not repeat every line.

• Read Parts 1–4 to understand the product, vocabulary, and system structure.

• Read Parts 5–10 before implementing collection, processing, APIs, CLI, storage, or UI.

• Read Part 11 before starting any assigned feature. It defines how the agent must work and when it must stop.

• Use the source appendices to resolve detailed implementation questions and to preserve the original terminology.

• Use the traceability and acceptance sections to demonstrate that every requirement has evidence.

### Labels used in this document

|Label|Meaning|
|---|---|
|CONFIRMED|Explicitly defined in the supplied source documents; do not change without approval.|
|IMPLEMENTATION GUIDANCE|Additional explanation or a recommended way for the agent to approach work; implementation may<br>vary if requirements remain satisfied.|
|OWNER DECISION|Not settled by the source documents; agent must not invent a product decision.|
|OUT OF SCOPE|Explicitly excluded from the first release.|

## Part 1 — Product vision and user experience

### 1.1 What is agent-trace?

agent-trace is a local observability tool for commands and their child processes. A user explicitly selects a process tree to observe.
The product records supported metadata about process lifecycle, file activity, and network activity; groups the records into a
session; evaluates local alert rules; stores the result; and shows it in a local dashboard.

The product is agent-agnostic. It does not need to understand whether the command is Claude Code, Codex CLI, Gemini CLI, a
shell script, or another program. It observes the operating-system processes created by the selected command.

The product is not a security enforcement tool. It observes and reports; it does not block commands, prevent file access, kill
processes, or inspect encrypted application payloads.

### 1.2 The user problem

When a developer delegates a task to a local coding agent, the visible terminal output does not provide a complete activity record.
The user may want to know which child processes ran, which files were opened or changed, which network peers were contacted,
and whether sensitive paths were accessed. Agent-specific logs differ and may not describe activity at the operating-system
boundary.

### 1.3 Product promise

• Observe an explicitly selected process tree, rather than guessing which processes belong to an agent.

• Show supported activity in a live timeline and retain it for later review.

• Keep process lineage visible even when children detach or are re-parented.

• Provide rule-based alerts for configured sensitive activity.

• Make missing or incomplete data visible instead of implying that every operation was captured.

• Keep collection and data local; do not require hosted services or AI runtime dependencies.


<!-- page 3 -->

### 1.4 Primary user journey

### User journey — from command to review

1. Start daemon

2. Run / watch

3. Collect

Privileged collector
runs in background

Select process tree

Process · File
Network events

create session

ready
register

persist

4. Review

5. Stop / retain

Timeline · Processes

Observation ends

Files · Alerts

history remains

browse

### 1.5 User-visible command examples

```text
# Start the privileged collector once
sudo agent-trace daemon start
```

```text
# Observe a command from its first instruction
agent-trace run -- codex
```

```text
# Attach to a process that is already running
agent-trace watch --pid 12345
```

```text
# Open the local dashboard
agent-trace monitor
```

```text
# Stop observing a session (does not kill its processes)
agent-trace stop <session-id>
```

### 1.6 First-release boundaries

Included
Not included in the first release

Windows/macOS; multi-host; fleet management; enforcement; packet payload
capture; TLS plaintext; agent-specific integration; container PID namespaces; public
live dashboard; export integrations; terminal UI; desktop app

Linux host process tree; process/file/network metadata; sessions; alerts; SQLite
history; local dashboard; static demo

## Part 2 — Beginner-friendly technical foundations

This section explains the technologies used by the source architecture. It is explanatory context for the owner and the agent, not a
replacement for upstream documentation. The agent must verify exact APIs and version-specific behavior against the pinned
toolchain and official documentation during implementation.


<!-- page 4 -->

### 2.1 Linux process and syscall concepts

|Term|Plain-language explanation|Role in agent-trace|
|---|---|---|
|Process|A running program instance with a PID, memory, and resources.|The unit grouped into a traced session.|
|Thread / TID|An execution thread inside a process.|Event metadata records the acting TID while views group by<br>process.|
|PID|Numeric process identifier assigned by Linux. It can be reused<br>after a process exits.|Never use PID alone as a durable identity.|
|Process lineage|Parent-child relationship between processes.|Determines which descendants belong to a session.|
|Re-parenting|When a parent exits, a child may be adopted by another<br>process.|Membership must remain based on creation-time lineage.|
|Syscall|A controlled request from a program to the Linux kernel, such as<br>open/read/write/connect.|A primary observation point for file and network activity.|
|File descriptor (FD)|A small integer handle a process uses to refer to an open file or<br>socket.|Used to track Open Files and aggregate I/O per open handle.|
|`/proc`|A virtual filesystem exposing information about running<br>processes and the kernel.|Used for attach-time process and open-file snapshots.|
|PID reuse|Linux may assign a previously used PID to a new process.|Identity includes PID plus process start time.|

### 2.2 What is eBPF?

eBPF is a Linux kernel facility that allows verified programs to run at defined kernel instrumentation points. In this product, small
eBPF programs observe selected lifecycle and syscall events and send compact metadata to the daemon. The eBPF code does
not provide the dashboard or durable database; it is the kernel-side collection layer.

The daemon loads and attaches the eBPF programs. The kernel verifies programs before they run. eBPF maps hold short-lived
state such as process membership and I/O counters. A ring buffer transports event records from kernel space to user space.

|eBPF term|Meaning in this product|Col3|
|---|---|---|
|Probe / hook|A kernel location where an eBPF program is attached.|Observe process, syscall, socket, or file-related behavior.|
|Tracepoint|A defined kernel instrumentation event with a relatively stable event<br>interface.|Used for process fork/exec/exit and socket state events.|
|fentry|A BPF attachment to a kernel function entry when supported by BTF<br>and kernel configuration.|Planned for`security_file_open` path observation.|
|BPF map|Kernel-managed key/value storage shared with eBPF programs and<br>user space.|Track session membership, pending syscalls, per-FD counters, flows,<br>and drops.|
|Ring buffer|A bounded kernel-to-user event transport buffer.|Carries event records to the daemon poll thread.|
|CO-RE|Compile Once – Run Everywhere: relocation metadata lets BPF<br>programs adapt to kernel type layouts at load time.|Supports the Linux kernel range selected by the project.|
|BTF|Kernel type metadata used by CO-RE and typed BPF access.|Required by the documented kernel baseline.|

Implementation consequence: the agent must verify kernel capabilities before attaching probes, handle unavailable hooks
explicitly, and report degraded tracing rather than silently pretending full coverage.

### 2.3 C++ daemon and Rust monitor

|Technology|What it is|Why it appears here|
|---|---|---|
|C++23|Modern C++ language standard.|Implements the privileged daemon, state management,<br>SQLite access, and gRPC service.|
|C|Low-level systems language.|Implements eBPF programs compiled for the kernel BPF<br>target.|
|Rust stable / edition 2024|Systems/application language with compile-time ownership<br>and memory-safety checks.|Implements CLI, client, local server, and dashboard<br>integration.|
|Cargo|Rust package/build/workspace tool.|Builds the monitor crates and Dioxus assets.|
|Make|Build automation interface.|Provides a single documented top-level build/test entry point.|
|RAII|C++ resource acquisition is initialization: resource lifetime is<br>tied to object lifetime.|Ensures file descriptors, DB handles, and resources are<br>released on all paths.|
|Tokio|Asynchronous runtime for Rust.|Runs async client/server tasks and streaming.|
|Clap|Rust command-line parser.|Defines CLI commands, arguments, validation, and help<br>output.|


<!-- page 5 -->

### 2.4 IPC, gRPC, protobuf, and Unix sockets

The daemon and monitor are separate operating-system processes. They communicate through IPC (inter-process
communication), not by sharing memory or directly accessing each other's internal modules.

gRPC is an RPC framework: one process calls a typed operation exposed by another. Protocol Buffers (protobuf) define the
request and response messages in a .proto schema. Both C++ and Rust generate language-specific code from the same
schema, reducing the chance that the two sides disagree about field names or types.

A Unix domain socket is a local IPC endpoint represented by a filesystem path. The project uses
/run/agent-trace/agent-trace.sock, not a TCP listener. Linux SO_PEERCRED lets the daemon identify the connecting
process's UID so it can enforce session ownership.

|Term|Simple analogy|Product use|
|---|---|---|
|RPC|Calling a function in another process|StartSession, ListEvents, StreamEvents, etc.|
|protobuf message|A shared form with defined fields and types|Session, Event, ProcessRef, Alert, errors.|
|gRPC service|The set of remote operations|Daemon API v1.|
|Unix domain socket|A local communication channel|Secure local daemon/monitor transport.|
|Streaming RPC|A call that delivers multiple messages over time|Live events and alerts.|
|SSE|Server-Sent Events; browser receives one-way HTTP event<br>stream|Dashboard live timeline.|
|JSON|Text representation of structured data|Internal HTTP API between Axum server and Dioxus UI.|

### 2.5 SQLite and data persistence

SQLite is an embedded relational database stored in a local file. Unlike a separate database server, the daemon opens and
manages the database directly. Tables store sessions, process metadata, events, alerts, and schema version. Indexes speed up
common queries such as reading events for one session in sequence order.

WAL mode (Write-Ahead Logging) allows readers to access a stable database view while writes are committed through a log. The
source module specification defines one writer thread and batched commits. The agent must implement migrations through
schema_version and must not assume that an existing database is always at the newest schema.

### 2.6 Axum, Dioxus, WASM, and browser UI

|Technology|Meaning|Product role|
|---|---|---|
|Axum|Rust web framework built on the Tokio ecosystem.|Local HTTP/JSON/SSE server.|
|Dioxus|Rust framework for building user interfaces.|Dashboard SPA shared by live and demo modes.|
|WASM / WebAssembly|Portable compiled format executed by browsers.|Runs the Dioxus web dashboard in the browser.|
|SPA|Single-page application; navigation updates without full page<br>loads.|Session list/detail UI.|
|EventSource|Browser API for receiving SSE messages.|Live event timeline updates and reconnects.|
|`rust-embed`|Embeds static files into a Rust executable at compile time.|Allows the monitor binary to serve dashboard assets.|
|`localStorage`|Browser-local key/value persistence.|Stores theme selection.|

### 2.7 Important implementation concepts

• CO-RE is not a promise that every kernel hook exists on every kernel. Load-time feature detection and clear capability reporting are
still required.

• An event is not necessarily one syscall. File I/O is aggregated per open handle; UDP traffic is aggregated per process and peer.

• An event timestamp is not interchangeable with a process start-time identity. Use the contract's time representation and conversion
formula.

• A session is a durable logical grouping, not the same thing as a process. One session can contain many processes over time.

• Open Files is a current-state snapshot/view; file open/read/write/close history is represented separately as events.

• An incomplete session is not necessarily a software failure. It may reflect an observed drop, interrupted daemon, or an explicitly
documented coverage limit.


<!-- page 6 -->

## Part 3 — System architecture

### 3.1 Context diagram

### System context — trust boundaries and primary interfaces

User / Terminal

Monitor

Daemon

CLI commands

Rust CLI
Axum + Dioxus

C++ service
eBPF + SQLite

Browser

commands
gRPC / UDS

HTTP / SSE
BPF

Browser

Linux Kernel

127.0.0.1
HTTP / SSE

BPF hooks/maps

syscalls

events

Interpretation: the user interacts with the unprivileged monitor. The monitor calls the privileged daemon over a local Unix socket.
The daemon attaches eBPF programs to the kernel and stores processed events in SQLite. The browser talks only to the monitor's
loopback HTTP server; it does not connect directly to the daemon or database.


<!-- page 7 -->

### 3.2 Component architecture

### Component view — modules and responsibility boundaries

CLI crate

Daemon client

Daemon API

run / watch / stop
daemon / monitor

tonic / prost
Unix socket

gRPC v1
UID authorization

client calls
RPC

internal HTTP

internal

Axum server

Dioxus SPA

Collector + Store

JSON routes

pages / components
Live or Sample source

eBPF decode
rules / SQLite

SSE stream

data source

The monitor must not read SQLite directly. The dashboard must not call gRPC directly. The daemon must not implement UI
behavior. All cross-module behavior is governed by CON-daemon-api v1.

### 3.3 Daemon event pipeline

Linux kernel
II tracepoints / fentry / syscall hooks
II BPF maps: members, pending, file_io, udp_flows,
I            tcp_socks, drops
II 16 MB BPF ring buffer
|
v
Daemon poll thread (single owner of session state)
1. Decode kernel event
2. Resolve process + session identity
3. Enrich path / DNS / domain data
4. Mask argv and command_line
5. Evaluate alert rules
6. Assign per-session sequence number
|
v
Bounded writer queue
|
v
Single SQLite writer thread
- batch commit every 100 ms or 1,000 events
- persist events / alerts / counters
|
v
Publish committed events to gRPC streams

The single poll thread is important because it serializes membership and session mutations. The single writer thread centralizes
database writes and makes transaction ordering easier to reason about. The queue is bounded to prevent unbounded memory
growth.


<!-- page 8 -->

### 3.4 Monitor data pipeline

Daemon gRPC API
|
v
daemon-client (tonic)
|
v
Axum server
II REST-like JSON routes -> api-types
II SSE endpoint          -> EventSource
|
v
Dioxus dashboard
II LiveSource   (local HTTP + SSE)
II SampleSource (embedded sanitized JSON)
|
v
Session list / timeline / process tree / Open Files / alerts

### 3.5 Directory layout and module ownership

|Path|Responsibility|Agent ownership guidance|
|---|---|---|
|`daemon/`|Privileged collector and API server.|Daemon features only; follow`daemon/CLAUDE.md`.|
|`monitor/daemon-client/`|Generated API client and typed daemon wrapper.|Must follow proto contract exactly.|
|`monitor/cli/`|`agent-trace` binary, CLI commands, run helper, launcher,<br>notifications.|Do not move collection logic here.|
|`monitor/server/`|Axum HTTP and SSE server.|Must bind loopback and enforce Host/Origin checks.|
|`monitor/dashboard/`|Dioxus pages, components, data sources, sample fixtures.|Must support live and sample sources.|
|`monitor/api-types/`|JSON types shared by server and UI.|Must mirror daemon API semantics.|
|`monitor/xtask/`|Developer-only sample export/check tasks.|Not shipped in release binary.|
|`proto/`|Shared protobuf contract.|Change only via owner-approved contract protocol.|
|`docs/`|Requirements, architecture, feature specs, reports.|Feature agent edits only paths allowed by Scope Lock.|

## Part 4 — Session and process lifecycle

### 4.1 Why process identity needs two values

A PID alone is not enough because Linux can reuse it. Imagine process A has PID 5000 and exits. Later, process B may receive
PID 5000. If agent-trace used only PID, it could accidentally attach B's events to A's session. Therefore the durable identity is
ProcessRef = (PID, start_time_ticks).

The API start_time_ticks is /proc/<pid>/stat field 22. The daemon derives the equivalent value from the kernel task start time.
The source contract defines how to convert this to wall time using boot_time_unix_ns and sysconf(_SC_CLK_TCK).

### 4.2 Session lifecycle state machine

```text
                 root + all descendants exit
             +------------------------------------+
             |                                    v
[CREATED] -> [ACTIVE] ------------------------> [ENDED]
                 |
                 | user stop / watch Ctrl-C
                 +----------------------------> [STOPPED]
                 |
                 | daemon shutdown / crash
                 +----------------------------> [INTERRUPTED]
```

```text
ENDED / STOPPED / INTERRUPTED are terminal states.
A daemon restart does not resume an interrupted session.
```


<!-- page 9 -->

### 4.3 RUN workflow — sequence

```text
User       agent-trace CLI       Helper process       Daemon
 |                |                    |                 |
 | run -- cmd     |                    |                 |
 |--------------->| resolve PATH       |                 |
 |                | check API status ------------------->|
 |                | open critical alert stream --------->|
 |                | spawn helper       |                 |
 |                |------------------->| wait on go pipe |
 |                | read PID + start time               |
 |                | StartSession(RUN) ------------------>|
 |                |                    |                 | register
 |                |                    |                 | kernel membership
 |                |                    |<----------------|
 |                | write go byte      |                 |
 |                |------------------->| exec command    |
 |                |                    |                 | observe exec
 |                | wait + forward signals               |
 |                |<-------------------| exit status      |
 |                | GetSession / summary ---------------->|
 |<---------------| exit with command code               |
```

Critical safety property: the target command must not execute until the daemon confirms session registration. If the daemon is
unavailable or registration fails, the helper must exit without executing the requested command.

### 4.4 WATCH workflow — attach and race handling

• Verify target process exists and belongs to the caller (unless root).

• Insert the target into the kernel membership map first.

• Walk /proc/<pid>/task/*/children top-down. Insert each discovered child before reading its children.

• Because the fork hook is already active for inserted parents, a child created during discovery is captured by the hook.

• Take attach-time snapshots for each process not already represented: ProcessCreated, ProcessExec when no observed exec
exists, and current regular open files.

• Deduplicate ProcessCreated by ProcessRef. Never discard observed exec or exit events.

• Do not label attach-time snapshots as pre-attach activity. Use existing_at_attach=true and the snapshot read time.

### 4.5 Session membership and re-parenting

Membership follows creation-time lineage. A child remains a member of its original session after its parent exits and Linux
reparents it. Do not recompute membership from the current /proc parent tree after the fact; current parentage is not a reliable
representation of original session ownership.

## Part 5 — Event collection specification

### 5.1 Common event envelope

Every kernel event starts with a common header: type, TGID, TID, process_start_time_ns, time_ns, and kernel session_id. Strings
use fixed-size buffers and carry truncation flags: paths 1,024 bytes, argv 2,048 bytes total, DNS payload 512 bytes. Kernel
session_id is a u32 index mapped in user space to the session UUID.

### 5.2 Process event hooks

|Event|Planned hook|Purpose|
|---|---|---|
|Process create|`sched_process_fork`|Observe child creation and parent relationship.|
|Process exec|`sched_process_exec`|Observe executable path and command change.|
|Process exit|`sched_process_exit`|Observe exit and release process-owned state.|


<!-- page 10 -->

### 5.3 File event hooks

|Activity|Planned hook / syscall|Expected metadata|
|---|---|---|
|Open path|fentry`security_file_open` +`bpf_d_path`; syscall<br>`openat`/`openat2` exit for result|Absolute path, flags, result. Failed open path is best-effort<br>from syscall args and process cwd.|
|I/O|syscall enter/exit: read, write, pread64, pwrite64, readv,<br>writev|Per-open-handle call count, requested bytes, actual<br>bytes, errors.|
|Close|close / close_range|Emit final aggregate for that FD.|
|FD duplication|dup, dup2, dup3, fcntl(F_DUPFD*)|Add duplicated descriptor with same path.|
|Create / delete / rename / truncate|openat(O_CREAT), mkdir, unlinkat, renameat2, truncate,<br>ftruncate|Operation, path(s), result.|
|FD inheritance|fork, exec with O_CLOEXEC, process exit|Inherit parent regular files; drop close-on-exec and<br>process-exit descriptors.|

The exact hook list is a planned approach, not an unconditional guarantee. If a hook does not expose the required data on the
supported kernel baseline, the feature agent must record why, propose an alternative, and report the resulting coverage.

### 5.4 Network event hooks

|Activity|Planned observation|Expected metadata|
|---|---|---|
|TCP|connect/accept4 syscall exits;`sock:inet_sock_set_state` close;<br>tcp_sock counters|Local/peer IPv4 or IPv6 address and port, result, bytes sent/received.|
|UDP|sendto/sendmsg/recvfrom/recvmsg|Per-process/per-peer datagram and byte counters, first/last time.|
|DNS|Plain DNS over UDP/TCP port 53|Query name/type and returned addresses; best-effort association to<br>connections.|
|Unix socket|connect with AF_UNIX|Socket path and result; no payload accounting.|

### 5.5 Event coverage caveats

• TLS is encrypted; agent-trace does not decode TLS plaintext.

• DNS over HTTPS / DNS over TLS is not decoded as plain DNS.

• File modifications through mmap are not guaranteed to be captured as read/write syscalls.

• sendfile, splice, and io_uring are outside the guaranteed file I/O coverage.

• Failed open paths are best-effort because the kernel hook may not provide the fully resolved path.

• Domain association is best-effort; a DNS answer may not uniquely identify a later connection.

• Truncated strings must be marked as truncated; do not silently present them as complete.

## Part 6 — Event processing, alerts, and loss

### 6.1 Processing order

```text
Raw kernel event
  -> decode event type and common header
  -> resolve ProcessRef and session
  -> enrich paths / DNS / domain association
  -> mask argv and command_line
  -> evaluate every matching alert rule
  -> assign monotonically increasing session seq
  -> queue database write
  -> commit SQLite transaction
  -> publish event to streams
```

The monitor should receive committed events, not speculative pre-commit events. This ensures that if the browser disconnects,
the client can reconnect using a sequence cursor and recover the persisted event.

### 6.2 Rule model

Rules are TOML configuration loaded at daemon startup from /etc/agent-trace/rules.toml. Each rule has an ID,
description, severity (info, warn, critical), exactly one event type, and zero or more match fields. All supplied match fields combine
with AND. Each rule match produces an alert linked to the originating event.

|Match field|Meaning / example|
|---|---|
|path glob|Match file path, e.g.`**/.env`.|


<!-- page 11 -->

|Match field|Meaning / example|
|---|---|
|executable glob|Match executable path.|
|argv glob|Match masked command-line text.|
|domain glob|Match resolved DNS domain when known.|
|address|Match remote/local IP address as defined by rule schema.|
|port|Match network port.|
|access mode|Match read/write/open flags.|
|Unix socket path glob|Match Unix-domain socket path.|

Supported glob syntax: *, **, ?, and leading ~ for the session owner's home directory. Invalid configuration prevents daemon
startup and must identify file, line, and reason.

### 6.3 Default sensitive activity rules

|Activity|Severity|Example path / target|
|---|---|---|
|Read sensitive credentials|critical|`~/.ssh/**`, `~/.gnupg/**`, `~/.aws/credentials`, `~/.config/gcloud/**`,<br>`**/.env`|
|Modify shell startup files|warn|Shell startup configuration paths defined by source rules.|
|Connect to Docker socket|critical|`/var/run/docker.sock`|

### 6.4 Data masking

Mask argv and command_line before they are written to SQLite or returned through the API. The built-in patterns cover
Authorization header values, --password, --token, --api-key, --secret in both --option value and --option=value
forms, and AWS access key IDs. Replace matched values with ***. Additional patterns may be configured; disabling masking is
allowed only in /etc/agent-trace/config.toml.

Do not mask paths, domains, and addresses: these are the observed activity and are necessary for review. Protect them with local
database permissions and UID-based API access.

### 6.5 Loss accounting

The BPF ring buffer and aggregation maps are bounded. When the kernel cannot reserve ring-buffer space or update a bounded
map, the daemon must account for the drop per session. Loss becomes a persisted Loss event and contributes to the session's
lost count. Any known loss marks the session incomplete.

Do not confuse a slow browser client with lost collection data. StreamEvents has a bounded per-client buffer; when it fills, the
server returns SLOW_CONSUMER. The client reconnects from the last sequence actually received and replays persisted events.

## Part 7 — API and data contracts

### 7.1 Contract-first implementation

The daemon and monitor are developed in different languages and release artifacts. The protobuf schema is their shared contract.
The agent must read docs/contracts/daemon-api.md and inspect the actual proto/agenttrace/v1/daemon.proto
before implementing any cross-module operation. Generated code is produced at build time and is not committed.


<!-- page 12 -->

### 7.2 RPC catalogue

|RPC|Purpose|Key behavior|
|---|---|---|
|GetDaemonStatus|Report daemon/API readiness.|Version, API version, start/boot time, active caller sessions,<br>tracing availability.|
|StartSession|Register RUN or WATCH process.|Returns only after kernel membership is active; WATCH<br>includes attach snapshots; RUN can join outer session.|
|StopSession|End observation.|Idempotent; never signals processes.|
|ListSessions / GetSession|Read caller-visible session metadata.|UID access rules; paging where specified.|
|ListEvents|Query historical events.|Sequence-based paging/filtering.|
|StreamEvents|Replay then stream live events.|No gaps/duplicates; resumable from seq.|
|ListProcesses|Read process tree.|Process identity and parent references; paged by first_seq.|
|ListOpenFiles|Current open regular files.|Live process state plus attach snapshots.|
|StreamAlerts|Receive alerts.|Critical notification stream; recover missed alerts after<br>reconnect.|

### 7.3 API invariants

• ProcessRef is PID + start_time_ticks.

• Session status values are ACTIVE, ENDED, STOPPED, INTERRUPTED.

• Session IDs are opaque UUIDv7 strings.

• Event seq is strictly increasing per session and starts at 1.

• Loss events are delivered even if the client applies event filters.

• Page size 0 means 500; values above 5,000 are clamped.

• StreamEvents buffers up to 10,000 events per stream. On SLOW_CONSUMER reconnect from the last seq actually received.

• StreamAlerts has no resume cursor; recover missed alerts through ListEvents(alerts_only) and deduplicate by (session_id,
event_seq, rule_id).

• Within v1, changes are additive only. Never reuse protobuf field numbers. Breaking changes require agenttrace.v2.

### 7.4 Error handling

Use standard gRPC status codes plus google.rpc.ErrorInfo with domain agenttrace and a documented reason.
Socket-unavailable errors may not include ErrorInfo. The monitor maps known reasons to stable user-facing messages. Unknown
reasons must be shown as an unexpected daemon error without crashing.

|Reason|User-facing meaning|
|---|---|
|NOT_OWNER|Process or session belongs to another user.|
|PROCESS_NOT_FOUND|No process with requested PID.|
|PROCESS_IDENTITY_MISMATCH|PID now belongs to a different process.|
|PROCESS_IN_SESSION|Process already traced by another session.|
|SESSION_NOT_FOUND|Session ID does not exist or is not visible.|
|TRACING_UNAVAILABLE|Daemon is not running or cannot trace.|
|SLOW_CONSUMER|Stream client is too slow; reconnect and replay.|
|INVALID_ARGUMENT|Invalid request; show safe diagnostic.|


<!-- page 13 -->

## Part 8 — CLI specification

### 8.1 Command inventory

|Command|Purpose|Privilege|
|---|---|---|
|`agent-trace daemon start`|Launch detached daemon and wait for readiness (up to 10 s).|root|
|`agent-trace daemon stop`|Send SIGTERM to daemon PID from PID file.|root|
|`agent-trace daemon status`|Query daemon readiness.|normal user|
|`agent-trace run -- CMD [ARGS...]`|Start command under observation from first instruction.|normal user|
|`agent-trace watch --pid PID [--follow]`|Attach to existing process tree.|normal user|
|`agent-trace stop SESSION_ID`|Stop observing a session.|owner or root|
|`agent-trace monitor [--port PORT]`|Start local dashboard server.|normal user|

### 8.2 Exit code contract

|Command|Exit code|Meaning|
|---|---|---|
|run|wrapped command code|Preserve command result.|
|run|128 + signal|Wrapped command terminated by signal.|
|run|125|agent-trace setup/daemon/session error, including usage.|
|run|126|Command found but not executable.|
|run|127|Command not found.|
|watch|0|Session ended or user pressed Ctrl-C.|
|watch|1|Error after session start.|
|watch|2|Usage error.|
|watch|125|Session could not be started.|
|stop|0 / 1 / 2|Stopped/already ended / operational error / usage error.|
|daemon start|0 / 1|Ready / root or startup/readiness failure.|
|daemon stop|0 / 1 / 3|Stopped / error / not running.|
|daemon status|0 / 3|Running / not running.|
|monitor|0 / 1 / 2|Ctrl-C / port busy or daemon unavailable / usage.|

### 8.3 Output streams

All agent-trace messages use stderr and prefix agent-trace: . Errors use agent-trace: error: . Only watch --follow
writes event lines to stdout. This allows shell pipelines to consume events without parsing status text.

### 8.4 Daemon executable lookup

The monitor searches for agent-traced next to the agent-trace executable, then /usr/local/bin, then /usr/bin. It
starts the daemon in a new session using setsid and polls GetDaemonStatus for up to 10 seconds. std::process::Command is
used for process creation; do not raw-fork inside the multithreaded Tokio runtime.

## Part 9 — Dashboard UX and wireframes

The following are implementation wireframes, not pixel-perfect visual designs. They translate the source-defined pages and
interactions into reviewable layout structures. The source monitor specification identifies Figma frames 1.1–6.2 as the detailed
visual reference; the agent should inspect that design when access is available and must not contradict it.


<!-- page 14 -->

### 9.1 Global application layout

IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I agent-trace     [Daemon: Connected]                    [Theme: I]     I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Sessions   Processes   Files   Alerts                                  I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I                                                                     I
I                         PAGE CONTENT                                I
I                                                                     I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
Desktop browser viewport: local dashboard at 127.0.0.1:8730
The published demo uses the same SPA with bundled SampleSource data.

### 9.2 Session list wireframe

IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Sessions                                      [Refresh] [Status I]   I
I Review recent and active process-tree observations.                  I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Started      I Command  I Status     I Events   I Alerts / Loss      I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I 14:32:08     I codex    I G ACTIVE   I 1,284    I 2 critical         I
I 13:10:44     I npm test I ENDED      I 8,120    I 1 warn             I
I 11:02:01     I cargo... I INTERRUPTEDI 932      I 14 lost · incompleteI
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
Select a row to open session detail. Only caller-owned sessions are shown.

### 9.3 Session detail wireframe

IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I ← Sessions   codex                         G ACTIVE   [Stop observing]I
I Session: <UUIDv7>   Started: <time>   Owner: current user             I
I Events 1,284   Alerts 3 (2 critical)   Processes 8   Loss: none       I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Timeline | Processes | Open Files | Alerts                            I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Filters: [Process I] [Descendants I] [Path __________] [Domain ____] I
I          [Event types I] [Alerts only I]                [Clear]       I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Time         I Process      I Event / Details                         I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I 14:32:09.102 I codex (PID)  I ProcessExec  /usr/bin/codex             I
I 14:32:09.221 I node         I FileOpen     ~/.config/...              I
I 14:32:10.018 I node         I Network      api.example.test:443       I
I 14:32:11.420 I node         I Alert        CRITICAL · sensitive path   I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
Showing N loaded events when filtered; do not imply a global total.

### 9.4 Processes tab

Processes
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Process tree                                                         I
I                                                                     I
I I codex             PID 4100   /usr/bin/codex        ACTIVE          I
I   II node           PID 4120   /usr/bin/node         ACTIVE          I
I   I  II sh          PID 4150   /usr/bin/sh           EXITED           I
I   II git            PID 4200   /usr/bin/git          EXITED           I
I                                                                     I
I Select a process to inspect its metadata and related activity.       I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
Data source: ListProcesses, updated from process events, reconciled every 5 s
and on reconnect. Identity is PID + start_time_ticks, not PID alone.

### 9.5 Open Files tab

Open Files · Current snapshot
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Process       FD     Path                                  Access    I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I codex         0      /dev/pts/3                            read      I
I codex         1      /dev/pts/3                            write     I
I node          7      /home/demo/project/.env               read      I
I node          9      /home/demo/project/output.log          write     I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
Live mode: refresh ListOpenFiles after file open/close or process exit.
Demo mode: show saved snapshot and its captured_at timestamp.


<!-- page 15 -->

### 9.6 Alerts tab

Alerts
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I Severity     Time          Process       Rule / Evidence             I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
I CRITICAL     14:32:11      node          Sensitive credential path   I
I WARN         14:35:02      bash          Shell startup file modified  I
I INFO         14:36:40      codex         Rule description             I
IIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIIII
Alert count summary: critical, warn, info/other = total - critical - warn.

### 9.7 UI interaction and state rules

• Session list refreshes ListSessions every 5 seconds while open.

• Active session header updates immediately from the event stream and reconciles with GetSession every 5 seconds.

• Process tree updates from process events immediately, then reconciles with ListProcesses on reconnect and every 5 seconds.

• Open Files is re-read after file open/close or process exit. The demo shows the captured snapshot timestamp.

• Filters combine with AND. An empty result should explain that no event may satisfy all selected filters.

• Filter state is encoded in the URL query string so refresh and shared links preserve it.

• Filtered timeline labels the number of loaded events, not a total session event count.

• Theme uses CSS variables. First visit follows prefers-color-scheme; explicit choice is stored in localStorage.

### 9.8 Loading, empty, error, and incomplete states

|State|Required UI behavior|
|---|---|
|Daemon unavailable|Show a clear disconnected state and the command to start daemon; do not show stale data as live.|
|Loading|Show page-level loading indicator while initial data is requested.|
|Empty session list|Explain that no visible sessions exist and show how to start`run` or`watch`.|
|Empty filtered timeline|Explain active filters; provide a clear-filters action.|
|Stream reconnecting|Indicate reconnecting; resume from Last-Event-ID / last seq.|
|Session interrupted|Show INTERRUPTED and incomplete status; do not imply collection resumed.|
|Known event loss|Show loss count and incomplete marker prominently.|
|Sample mode|Label the data as sample/demo; never imply connection to a live daemon.|

## Part 10 — Storage, configuration, and security

### 10.1 Runtime paths

|Item|Default path|
|---|---|
|Daemon socket|`/run/agent-trace/agent-trace.sock`|
|Daemon PID file|`/run/agent-trace/agent-traced.pid`|
|Daemon log|`/var/log/agent-trace/agent-traced.log`|
|SQLite database|`/var/lib/agent-trace/agent-trace.db`|
|Main config|`/etc/agent-trace/config.toml`|
|Alert rules|`/etc/agent-trace/rules.toml`|
|Dashboard|`http://127.0.0.1:8730`|


<!-- page 16 -->

### 10.2 Database model — conceptual view

schema_version
II version

sessions (one row per observation)
II id, kind, status, owner_uid
II root process identity, command_line
II start/end time, counters, incomplete
II live_process_count

processes (one row per process identity in a session)
II session_id, pid, start_time
II parent identity, exe, argv, cwd
II first_seq, first_seen, exit metadata

events (ordered event log)
II session_id, seq, time_ns
II pid, start_time, tid, type
II path, domain, payload (protobuf Event.body)

alerts (rule matches)
II session_id, event_seq, rule_id, severity, time_ns

The source schema is an outline; the contract and module specification remain authoritative for field names and exact behavior.
The event payload stores protobuf encoding of the API Event.body so reads do not need a second conversion layer.

### 10.3 Access control

• Daemon obtains caller UID from SO_PEERCRED on the Unix socket.

• Normal users can start sessions only for their own processes.

• Normal users can read, stream, and stop only their own sessions.

• Root may access all sessions.

• Do not accept a claimed user ID in RPC request data as proof of identity.

• Protect the database with mode 0600 and root ownership.

### 10.4 Dashboard web security

• Bind to 127.0.0.1 only.

• Reject unexpected Host values; allow localhost/127.0.0.1 with the configured port.

• POST requests require an Origin matching the local server.

• Do not add a TCP daemon listener or expose a public live dashboard.

• Do not add outbound telemetry, analytics, update checks, or remote services.

## Part 11 — AI agent autonomous development protocol

This is the most important operational part of the PRD. The implementation agent must not assume the project owner can fill in
missing technical decisions. The agent is expected to investigate technical details independently, explain its decisions, and
implement the approved scope. However, it must stop when a product or contract decision is genuinely missing.

### 11.1 The agent's role

The AI agent acts as an implementation engineer responsible for the complete assigned feature. It is not the product owner. It may
research, design, implement, test, document, and prepare a review-ready commit. It may not change product scope, confirmed
requirements, the shared API contract, or security boundaries without owner approval.

### 11.2 Required repository discovery

• Read root CLAUDE.md, module CLAUDE.md, architecture, product, requirements, assigned feature spec, module spec, and contract
documents.

• Inspect the existing repository tree, current branch, git status, build system, CI workflows, tests, generated files, and existing coding
conventions.

• Read the entire relevant source file before editing; do not rely only on search snippets or assumptions.

• Identify exact files allowed by the feature Scope Lock. List any needed out-of-scope file before implementation.


<!-- page 17 -->

• Check toolchain versions and installed dependencies. If missing, report the exact prerequisite and owner command; do not run
privileged installation.

### 11.3 Independent technical research

When a technology or API is unfamiliar, the agent must research it before implementation. Use primary documentation first: Linux
kernel documentation, libbpf documentation, compiler documentation, Rust documentation, crate documentation, gRPC/protobuf
documentation, SQLite documentation, and Dioxus documentation. Confirm the selected version and target platform.

|Research question|Required evidence|
|---|---|
|Does the kernel expose the required hook?|Kernel version/config/BTF evidence and a minimal load/attach test.|
|Does a BPF helper work at this hook?|Official helper documentation and verifier/load test.|
|Does a crate API match the pinned version?|Versioned crate docs or source; compile a minimal usage test.|
|Does the protobuf API preserve compatibility?|`.proto` diff, generated code build, contract tests.|
|Does the UI behavior work in WASM?|Dioxus target build and browser/render test.|
|Does the security boundary hold?|Negative tests for UID, Host, Origin, loopback, and no outbound connections.|

Research results belong in the feature report when they materially affect architecture, compatibility, or implementation. Do not
paste long generic tutorials into the repository; record the decision, source link, verified version, and test evidence.

### 11.4 Feature execution loop

|Phase|Agent actions|Required output / gate|
|---|---|---|
|1. Discover|Read docs, inspect repository, identify scope and prerequisites.|Scope summary, files allowed, dependencies, open questions.|
|2. Plan|Break feature into small implementation tasks; define tests first where<br>practical.|Ordered plan, risks, interface impact.|
|3. Research|Verify unfamiliar kernel/API/library details against primary docs.|Versioned evidence and minimal proof where needed.|
|4. Design|Select internal structures and error handling within approved scope.|Short design note and data/control flow.|
|5. Implement|Code in small increments; maintain buildability; use RAII/ownership<br>and clear boundaries.|Complete in-scope implementation.|
|6. Test|Unit, fake daemon, integration, regression, format, lint, build.|Exact commands and results.|
|7. Review|Inspect diff, secrets, generated outputs, scope, error paths, resource<br>cleanup.|Clean review-ready diff.|
|8. Document|Update allowed docs and usage notes; list limitations.|Docs match actual behavior.|
|9. Report|Fill feature report template and map REQ/NFR to evidence.|`docs/reports/NNN-feature-name.md`.|
|10. Handoff|Commit feature branch and state owner-only actions.|Commit hash, summary, tests, risks, owner checklist.|

### 11.5 Implementation quality rules

• Prefer small, reviewable changes over broad rewrites.

• Keep public interfaces and module responsibilities stable.

• Handle all resource lifetimes: FDs, pipes, threads, channels, SQLite transactions, BPF objects, subscriptions, and child processes.

• Use explicit error types/reason mapping at module boundaries; do not silently swallow errors.

• Never log raw secrets or unmasked argv.

• Treat kernel/user boundaries as untrusted: validate lengths, enum values, pointers, counts, and version assumptions.

• Do not use PID without start time for durable process identity.

• Do not assume events arrive in a perfect order; use documented sequence and lifecycle semantics.

• Add regression tests for every bug found during implementation.

• Do not invent fallback behavior that changes product semantics; report the limitation.

### 11.6 Stop-and-escalate conditions

• Required behavior is absent or contradictory across confirmed documents.

• Implementation needs a breaking protobuf/API change.

• Required files are outside the assigned Scope Lock.


<!-- page 18 -->

• A kernel capability or hook is unavailable on the documented baseline.

• A security boundary cannot be maintained with the proposed approach.

• Tests show an ambiguity that cannot be resolved from source requirements.

• Implementation would require sudo/root, privileged eBPF execution, system package installation, or broad host modification.

Escalation format: (1) exact source references and observed evidence; (2) affected requirement IDs; (3) impact if unresolved; (4)
smallest proposed resolution; (5) alternatives and trade-offs; (6) tests that will prove the decision.

### 11.7 What the agent may decide autonomously

|Agent may decide inside scope|Owner approval required|
|---|---|
|Private helper functions, internal data structures, test fixtures, local refactoring, error<br>propagation, internal naming, implementation algorithm that preserves behavior.|Product behavior, feature scope, supported OS/kernel range, technology stack,<br>public CLI/API, protobuf field semantics, security/privacy policy, data retention<br>defaults, cross-module contract changes.|

### 11.8 Feature report template

• Feature ID, title, module, branch, status, date, commit hash.

• Short summary and important design decisions.

• Requirements implemented, with evidence for each acceptance criterion.

• Files changed and confirmation that all changes remained inside Scope Lock.

• Exact commands run and exact outcomes for build, tests, format, lint, integration, and benchmark checks.

• Privileged tests not run by the agent, with exact owner commands.

• Known limitations, deviations, risks, unresolved questions, and contract/spec proposals.

• Owner review checklist and reproduction instructions.

## Part 12 — Development roadmap and dependency control

|Feature|Scope|Dependency|
|---|---|---|
|FEAT-000|Development environment and README toolchain inventory.|—|
|FEAT-001|Daemon build skeleton, eBPF attach, C++ common library and tests.|FEAT-000|
|FEAT-002|Monitor build skeleton and Rust/Dioxus workspace.|FEAT-001|
|FEAT-003|Process lifecycle capture, built-in argv masking, drops map.|FEAT-001|
|FEAT-004|SQLite schema, migrations, writer and queries.|FEAT-003|
|FEAT-005|gRPC API core, session lifecycle, ownership and restart behavior.|FEAT-004|
|FEAT-006|CLI core and CI contract test against real daemon.|FEAT-002, FEAT-005|
|FEAT-007|WATCH attach discovery and snapshots.|FEAT-006|
|FEAT-008|File events, I/O aggregation, Open Files.|FEAT-005|
|FEAT-009|TCP/UDP/Unix socket events.|FEAT-005|
|FEAT-010|DNS parsing and domain association.|FEAT-009|
|FEAT-011|Loss reporting.|FEAT-005|
|FEAT-012|Config, masking patterns and retention.|FEAT-005|
|FEAT-013|Rules and alerts.|FEAT-012|
|FEAT-014|Desktop notifications and watch --follow.|FEAT-006, FEAT-013|
|FEAT-015|Local web server.|FEAT-006|
|FEAT-016|Dashboard core.|FEAT-015|
|FEAT-017|Open Files, alert and loss views.|FEAT-016|
|FEAT-018|Sanitized static demo and GitHub Pages.|FEAT-017|
|FEAT-019|Release and packaging.|FEAT-018|
|FEAT-020|Performance, loss, memory, storage and privacy verification.|FEAT-019|

Default execution is sequential. Parallel work is allowed only when features belong to separate modules, the shared contract is
confirmed, and their allowed modification paths do not overlap. The facilitator must verify these conditions before parallel


<!-- page 19 -->

assignment.

## Part 13 — Verification and acceptance

### 13.1 Test layers

|Layer|What it proves|Examples|
|---|---|---|
|Unit tests|Small logic behaves correctly without privileged kernel state.|Rule matching, masking, DNS parser, session state, PID reuse,<br>paging, retention, CLI parsing.|
|Fake-daemon tests|Monitor handles API success/failure deterministically.|run handshake, watch, stop, notifications, error mapping.|
|Integration/API tests|Real daemon and monitor agree on the contract.|Every RPC/error reason, UID access, streaming replay, paging.|
|Privileged tests|eBPF actually observes required Linux activity.|Workloads for process/file/network requirements, attach race,<br>re-parenting, loss.|
|UI tests|Dashboard renders expected states and responds to data.|SampleSource render for list, timeline, filters, files, alerts, loss.|
|Performance tests|Quantitative NFR targets are met.|CPU overhead, run latency, event latency, RSS, BPF memory,<br>loss, storage.|
|Release tests|Fresh supported system can build/install/run.|Ubuntu 24.04 x86_64 clean build, binary smoke test, offline<br>demo.|

### 13.2 Required quantitative targets

|Requirement|Target|
|---|---|
|Untraced process overhead|≤ 3% wall-time increase on syscall-heavy benchmark.|
|Traced process overhead|≤ 10% on representative workload (cargo build / npm install).|
|run startup overhead|≤ 200 ms before wrapped command starts.|
|Event-to-dashboard latency|≤ 1 s p95.|
|Daemon RSS|≤ 100 MB.|
|BPF maps + ring buffer|≤ 64 MB total.|
|Event loss|Zero lost events at 1,000 aggregated events/s for 10 minutes.|
|Induced loss accounting|Reported loss exactly equals actual drops.|
|Stored event size|≤ 300 bytes average including indexes.|

Benchmark results must record environment, release/debug mode, workload, duration, raw measurement, median of three runs,
and pass/fail. Do not claim a target is met from a single informal run.

### 13.3 Release acceptance checklist

• Every REQ-* acceptance criterion is implemented and mapped to an automated test or explicit manual verification.

• Every NFR target is measured and recorded.

• Fresh Ubuntu 24.04 x86_64 build and test instructions work.

• Both executables are published on a release tag; static demo publishes from main.

• Demo fixtures contain no real secrets, personal user names/home paths, or non-public addresses; sample checker runs in CI.

• No outbound traffic, AI runtime/build dependency, unintended privilege escalation, or non-loopback dashboard listener exists.

• Documentation accurately describes unsupported event paths and best-effort behavior.

### 13.4 Definition of Done

• Assigned feature spec and REQ/NFR IDs are satisfied.

• Changes remain inside Scope Lock and preserve module boundaries.

• Focused and regression tests pass; relevant full build, format, lint, and tests pass.

• Failure paths, cleanup, access control, masking, and loss semantics are tested where applicable.

• Documentation and feature report are complete and match implementation.

• Diff contains no secrets, unrelated changes, generated outputs, or root-owned artifacts.

• All tests not run are explicitly listed with reasons; owner-only commands are supplied.


<!-- page 20 -->

• Changes are committed on a feature branch and ready for review.

## Part 14 — Open decisions, assumptions, and risk register

The supplied source documents define the confirmed baseline but intentionally leave some details for later feature work. These
must remain visible.

|Item|Current state|Agent instruction|
|---|---|---|
|Exact compiler/tool versions|FEAT-000 finalizes and records them.|Do not invent pinned versions; inspect repository and<br>document the selected versions.|
|Exact crate versions|Pinned in FEAT-002.|Use approved crates; new dependencies require owner<br>approval.|
|Kernel hook availability|Planned hooks may vary by kernel.|Verify on supported baseline; report substitutions and<br>coverage impact.|
|WSL2 desktop notifications|Best-effort; FEAT-014 decision.|Do not promise notification delivery in all WSL2<br>environments.|
|Privileged eBPF tests|Owner/CI action.|Agent must not run sudo/root tests; prepare exact<br>commands.|
|Draft feature specs|Must be reviewed before assignment.|Check status before beginning implementation.|
|Figma visual design|Source monitor doc references frames 1.1–6.2.|Inspect if accessible; wireframes here are structural, not<br>pixel-perfect.|

### 14.1 Risk register

|Risk|Impact|Mitigation / evidence|
|---|---|---|
|Kernel hook not available|Missing event category or degraded coverage.|Kernel capability checks; load tests; explicit capability status<br>and report.|
|PID reuse|Events attributed to wrong process.|PID + start time identity and race tests.|
|Attach race|Existing child missed or duplicated.|Insert-before-walk algorithm; concurrent fork workload test.|
|Ring buffer/map saturation|Incomplete event history.|Per-session exact loss accounting and visible incomplete<br>state.|
|Slow stream consumer|Live UI falls behind.|Bounded buffers, SLOW_CONSUMER, replay from last<br>received seq.|
|Secret in argv|Sensitive data persisted.|Mask before storage/API; tests for both option forms.|
|Unauthorized session access|Cross-user data exposure.|SO_PEERCRED checks on every RPC and negative tests.|
|DNS association ambiguity|Wrong or missing domain label.|Best-effort flag; preserve raw address; avoid claiming<br>certainty.|
|Dashboard DNS rebinding / CSRF|Local data exposure or unintended actions.|Loopback-only bind, Host validation, Origin checks.|
|Demo data leak|Public disclosure of sensitive data.|Dedicated demo user, sample scanner, owner review.|


<!-- page 21 -->

## Appendix A — Glossary

|Term|Definition|
|---|---|
|Agent-agnostic|Observes OS process behavior without an integration specific to one coding agent.|
|Attach|Begin observing a process that is already running.|
|BPF / eBPF|Linux kernel technology for verified instrumentation programs and maps.|
|BTF|Kernel type metadata used by CO-RE.|
|CO-RE|Compile Once – Run Everywhere relocation model for eBPF.|
|Daemon|Background service, here the privileged`agent-traced` collector.|
|Event|One normalized record describing an observed activity or state transition.|
|FD|File descriptor, a process-local handle to an open resource.|
|gRPC|Typed remote procedure call framework.|
|PID / TID / TGID|Process ID / thread ID / thread-group ID.|
|ProcessRef|Durable identity: PID plus start_time_ticks.|
|Ring buffer|Bounded kernel-to-user event transport.|
|RPC|Operation invoked across a process boundary.|
|SSE|Server-Sent Events, a one-way HTTP event stream.|
|Session|Durable grouping of a selected root process and its tracked descendants.|
|Syscall|Request from user-space program to the Linux kernel.|
|WASM|WebAssembly; browser-executable compiled module format.|
|WAL|SQLite Write-Ahead Logging mode.|
|UUIDv7|Time-ordered UUID format used for opaque session IDs.|

## Appendix B — Primary technology documentation

These links are starting points for agent research. The agent must consult version-specific documentation and verify the selected
toolchain before coding.

|Topic|Official documentation|
|---|---|
|Linux BPF|https://docs.kernel.org/bpf/|
|BPF CO-RE|https://docs.kernel.org/bpf/llvm_reloc.html|
|libbpf|https://libbpf.readthedocs.io/|
|Rust|https://doc.rust-lang.org/|
|Cargo workspaces|https://doc.rust-lang.org/cargo/reference/workspaces.html|
|Tokio|https://tokio.rs/|
|Tonic|https://docs.rs/tonic/latest/tonic/|
|Protocol Buffers|https://protobuf.dev/|
|gRPC|https://grpc.io/docs/|
|SQLite|https://www.sqlite.org/docs.html|
|Axum|https://docs.rs/axum/latest/axum/|
|Dioxus|https://dioxuslabs.com/learn/0.6/|

These links do not change the approved technology stack. New frameworks, crates, services, or build dependencies require owner
approval if not already permitted by the source module specifications.


<!-- page 22 -->

## Appendix C — Source document inventory

|Source file|Purpose|
|---|---|
|`docs/architecture.md`|System architecture, boundaries, data flow, build and execution conventions.|
|`docs/product.md`|Product vision, goals, scope, user-facing behavior.|
|`docs/requirements.md`|Functional and non-functional requirement IDs and acceptance.|
|`docs/contracts/daemon-api.md`|Normative daemon/monitor API v1 contract.|
|`docs/modules/daemon.md`|Daemon implementation architecture and tests.|
|`docs/modules/monitor.md`|Monitor, CLI, server, dashboard, demo, and tests.|
|`docs/features/000-development-environment.md`|Initial development environment feature.|
|`docs/features/001-daemon-build-skeleton.md`|Initial daemon skeleton feature.|
|`docs/templates/report.md`|Required feature report structure.|

The following appendices reproduce the supplied Markdown sources as a reference bundle. The main body is an explanatory
implementation guide; source-level details and original status markers remain available below.


<!-- page 23 -->

## Source reference — docs/architecture.md

## agent-trace: Architecture

**Audience:** Project owner; all implementation agents

**Owner:** Project owner (human)

**Implementation responsibility:** Implementation agents, per the module map

**Change responsibility:** Agents may propose; project owner approves

**Status:** confirmed **Last updated:** 2026-12-09

Product scope and behavior: [product.md](product.md).

### System overview

Two processes, two projects, one contract between them. Each module's internals are in its own spec:
[modules/daemon.md](modules/daemon.md), [modules/monitor.md](modules/monitor.md).

```text
flowchart LR
  subgraph USER["Normal user"]
    agent["AI agent<br/>(claude, codex …)<br/>+ descendants"]
    cli["agent-trace<br/>Rust client"]
    browser["Browser<br/>Dioxus SPA"]
  end
  subgraph ROOT["Privileged"]
    daemon["agent-traced<br/>C++ daemon"]
    db[("SQLite")]
  end
  subgraph KERNEL["Kernel"]
    bpf["eBPF probes"]
  end
```

cli -->|"x PID to trace<br/>gRPC · Unix socket<br/>CON-daemon-api"| daemon
daemon -->|"y add PID to<br/>session map"| bpf
agent -.->|"z syscalls"| bpf
bpf -->|"{ events<br/>ring buffer"| daemon
daemon --> db
daemon -->|"| events · alerts"| cli
browser <-->|"HTTP/SSE · 127.0.0.1"| cli
cli -.->|"run only: starts"| agent

Both session types use the same path. With watch --pid the user has already started the agent from their own shell, and the
daemon first checks that the caller may observe it; with run the client starts the agent (dashed edge) only after step y (sequence:
[CON-daemon-api](contracts/daemon-api.md)). In both cases the client sends a PID (x), the daemon registers it in the kernel
session map (y), and from then on the probes record that process and its descendants (z{). The web demo is the dashboard
built statically with bundled sample data; it has no server and no daemon.

Other flows that cross the module boundary:

• **Alerts.** The daemon evaluates rules and stores alerts with events. monitor subscribes to the

alert stream and raises desktop notifications for critical alerts in the user's session.

• **daemon start|stop|status.** start and stop need sudo; status works for any user.

daemon start launches agent-traced detached and returns once the daemon answers GetDaemonStatus; daemon stop
sends SIGTERM to the PID in the daemon's PID file; daemon status calls GetDaemonStatus. The process-level interface
(options, exit codes, files) is part of CON-daemon-api.

### Technology stack

System-wide choices only. Language-level stacks, builds, and tests are in the module specs.

|Area|Choice|Reason|
|---|---|---|
|Platform|Linux, kernel 5.15+ with BTF|LTS; has BTF-based CO-RE, ring buffer, and fentry/fexit|
|daemon|C/C++ with eBPF (see [daemon spec](modules/daemon.md))|Owner's choice; kernel-level collection|
|monitor|Rust with Dioxus (see [monitor spec](modules/monitor.md))|Owner's choice; one client binary and a web UI|
|Contract|gRPC, schema in`proto/` (CON-daemon-api)|Typed contract both sides generate code from|
|Transport|Unix domain socket`/run/agent-trace/agent-trace.sock`|No network port; caller UID via`SO_PEERCRED`|
|Build entry point|Top-level`Makefile` (`make`, `make test`, `make install`) calling<br>each module's own build|One entry point for users|


<!-- page 24 -->

|Area|Choice|Reason|
|---|---|---|
|CI|GitHub Actions on`ubuntu-24.04`: on every push and pull<br>request build, unit tests, and privileged integration tests; on a<br>release tag publish the executables; on`main` publish the web<br>demo|Runners have sudo and a BTF kernel|
|Delivery|GitHub Releases (both executables, built for Ubuntu 24.04<br>x86_64), GitHub Pages (web demo); other distributions build from<br>source|Meets the course requirement with no hosting cost; the daemon<br>links the distro's gRPC/protobuf dynamically|

### Module map

|Module|Responsibility (one line)|Provides contracts|Consumes contracts|Spec|
|---|---|---|---|---|
|daemon|Collect, attribute, evaluate, store, and serve<br>agent activity|CON-daemon-api|—|[modules/daemon.md](modules/daemon.md)|
|monitor|Every user-facing command, the local web<br>server, and the dashboard|—|CON-daemon-api|[modules/monitor.md](modules/monitor.md)|

CON-daemon-api is the only interface between the modules. Interfaces whose both sides live in one module (kernel event structs
inside daemon; the HTTP/SSE API inside monitor) are specified in that module's spec, not as contracts.

### Repository layout

agent-trace/
III Makefile       # build / test / install entry point for both modules
III proto/         # CON-daemon-api: gRPC .proto files (shared contract)
III daemon/        # daemon module (layout: modules/daemon.md)
III monitor/       # monitor module: the whole Rust client (layout: modules/monitor.md)
III packaging/     # optional systemd unit, default rule file
III docs/

### Cross-cutting rules

• **Access control:** the socket is open to every local user; the daemon identifies the caller on

every call (contract) and applies REQ-SESS-6. No passwords.

• **Errors:** the API returns standard gRPC status codes with a machine-readable reason (details in

the contract).

• **Protobuf:** Google protobuf style guide; field numbers never reused; code generated at build

time on each side, never committed.

• **Coding rules** (English everywhere, Conventional Commits, per-language standards) live in the

CLAUDE.md files: root for shared rules, daemon/ and monitor/ for each language.

### Development approach

• **Branching:** main + feature/<NNN>-<slug>. main always builds and passes tests.

• **Merge:** squash merge, only after the owner approves the implementation report.

• **Order:** sequential features with owner review. Parallel work only for features in different

modules whose shared contract is confirmed and whose allowed paths do not overlap.

• **Implementers:** features are implemented by an AI coding agent (Claude Code) under a harness

and a feature spec. The owner runs the implementation agent in a separate session, reviews each change against reference
documentation, and refactors it together with the agent; the facilitator writes specs, verifies, and summarizes reports. This is a
development process only. Each module's harness is its CLAUDE.md (daemon/CLAUDE.md, monitor/CLAUDE.md), with shared
rules in the root CLAUDE.md, so an agent in one module loads only its own language's rules. These files are never read by the
build and are not part of the product.

• **Development environment:** FEAT-000, done by the owner and the facilitator before any

implementation agent starts: installs the packages and tools, records their versions in the README, and checks that proto/
compiles with protoc. Agents never install system packages.

• **Requirement status:** a feature sets the rows it fully covers to implemented (or verified


<!-- page 25 -->

with test links). A row split across features (marked "side" or "part" in the backlog) changes status only in the feature that
completes it.

### Feature backlog

Sequential, in this order. Specs are written just before each feature starts.

|ID|Feature|Module|Implements|Depends on|Status|
|---|---|---|---|---|---|
|FEAT-000|Development environment (owner and<br>facilitator)|—|REQ-BUILD-1 (prerequisite)|—|ready|
|FEAT-001|Daemon build skeleton|daemon|REQ-BUILD-1 (daemon part)|FEAT-000|ready|
|FEAT-002|Monitor build skeleton|monitor|REQ-BUILD-1|FEAT-001|draft|
|FEAT-003|Process lifecycle capture, with built-in argv<br>masking and the`drops` map|daemon|REQ-PROC-1, REQ-PROC-2, REQ-SESS-3,<br>REQ-SESS-7, REQ-STORE-3 (default patterns)|FEAT-001|draft|
|FEAT-004|SQLite store|daemon|REQ-STORE-1, NFR-PRIV-1|FEAT-003|draft|
|FEAT-005|gRPC API core|daemon|REQ-SESS-1 (daemon side), REQ-SESS-4,<br>REQ-SESS-5, REQ-SESS-6, REQ-SESS-8|FEAT-004|draft|
|FEAT-006|CLI core, and the CI contract test against the<br>real daemon|monitor|REQ-CLI-1..6, REQ-SESS-1, REQ-SESS-2<br>(client side)|FEAT-002, FEAT-005|draft|
|FEAT-007|`watch` attach discovery|daemon|REQ-SESS-2 (completes it)|FEAT-006|draft|
|FEAT-008|File events and Open Files, README list of<br>uncovered I/O paths|daemon|REQ-FILE-1..5|FEAT-005|draft|
|FEAT-009|TCP, UDP, and Unix socket events|daemon|REQ-NET-1, REQ-NET-2, REQ-NET-4|FEAT-005|draft|
|FEAT-010|DNS and domain association|daemon|REQ-NET-3|FEAT-009|draft|
|FEAT-011|Loss reporting (`Loss` events, incomplete<br>marker)|daemon|REQ-STORE-4, NFR-LOSS-2|FEAT-005|draft|
|FEAT-012|Config file: masking patterns, retention|daemon|REQ-STORE-2, REQ-STORE-3 (completes it),<br>NFR-PRIV-4, NFR-PRIV-5|FEAT-005|draft|
|FEAT-013|Rules engine and alerts|daemon|REQ-ALERT-1..4|FEAT-012|draft|
|FEAT-014|Desktop notifications and`watch --follow`|monitor|REQ-ALERT-5, REQ-CLI-5 (`--follow`)|FEAT-006, FEAT-013|draft|
|FEAT-015|Local web server|monitor|REQ-CLI-7, NFR-PRIV-2|FEAT-006|draft|
|FEAT-016|Dashboard: sessions, timeline, filters, light and<br>dark themes|monitor|REQ-DASH-1..3, REQ-DASH-6|FEAT-015|draft|
|FEAT-017|Dashboard: Open Files, alert and loss markers|monitor|REQ-DASH-4, REQ-DASH-5|FEAT-016|draft|
|FEAT-018|Web demo|monitor|REQ-DEMO-1, REQ-DEMO-2|FEAT-017|draft|
|FEAT-019|Release and packaging|both<br>(widened<br>scope)|REQ-BUILD-2, REQ-BUILD-3|FEAT-018|draft|
|FEAT-020|Performance and NFR verification|daemon|NFR-PERF-1..4, NFR-MEM-1, NFR-LOSS-1,<br>NFR-STOR-1, NFR-PRIV-3|FEAT-019|draft|

### Open questions

• Desktop notifications on WSL2 (best-effort per REQ-ALERT-5). Decide in FEAT-014.

• Exact compiler and tool versions (clang, clang-tidy, dx, crate versions). Decide in FEAT-000;

record in the README.


<!-- page 26 -->

### Decision log

|Date|Decision|Alternatives considered|Reason / evidence|
|---|---|---|---|
|2026-12-09|Two processes and binaries, gRPC over a Unix<br>socket with per-call UID check: see ADR-001|Single binary with FFI; daemon in foreground<br>only; socket with group permission only;<br>localhost TCP|See ADR-001|
|2026-12-09|Dashboard = Dioxus WASM SPA + axum local<br>server; web demo = same SPA with sample data|Dioxus fullstack (server functions)|Static demo needs no server; API types shared<br>through a crate|
|2026-12-09|Daemon evaluates rules and owns SQLite;<br>clients send desktop notifications|Clients evaluate rules|Alerts are recorded even with no client open; one<br>consistent result; notifications need the user's<br>desktop session|
|2026-12-09|Tracepoints first, fentry/fexit only where needed;<br>minimum kernel 5.15|fentry-centric (6.1+); kprobe-centric (5.8+)|Stable ABI and wider kernel support|
|2026-12-09|Distro packages for gRPC/protobuf/SQLite; libbpf<br>as a submodule|CMake FetchContent source builds;<br>vcpkg/Conan|Fast, simple build documented in the README|
|2026-12-09|Two modules (`daemon/`, `monitor/`) and one<br>contract;`proto/` at the top level|Four modules with three contracts;`proto/`<br>inside`daemon/`|Matches the language/process split; the shared<br>contract belongs to neither side|
|2026-12-09|Release executables target Ubuntu 24.04<br>x86_64; other distributions build from source|`.deb` package; fully static build|Keeps the distro-package build unchanged;<br>matches the development environment|
|2026-12-09|Daemon C++ standard raised to C++23; errors<br>as`std::expected`, no exceptions|Exceptions inside, converted at boundaries<br>(C++20); C++20 with a custom Result type|Failure paths visible in signatures; standard type<br>instead of a home-made one|
|2026-12-09|Privileged eBPF tests are run by the owner<br>during review (and in CI); implementation agents<br>never run root commands|Passwordless sudo for one test script; CI only|No root rights for agents; the owner sees kernel<br>behavior verified before approving|
|2026-12-09|DNS from port-53 payloads of traced processes'<br>socket syscalls; SQLite events in one table with<br>protobuf payload; demo data recorded from a<br>real demo-user session and checked|Packet-level capture, getaddrinfo uprobes;<br>per-type tables, JSON payload; hand-written<br>fixtures|Exact process attribution; compact storage<br>matching the API; realistic demo without<br>personal data|
|2026-12-09|Daemon build uses GNU Make (libbpf-bootstrap<br>style) instead of CMake;`-pedantic -Werror`<br>only for our code, external headers via<br>`-isystem`|CMake|The owner knows Make and reviews the build<br>line by line; libbpf's own examples use Make|
|2026-12-09|bpftool built from a submodule<br>(`daemon/external/bpftool`), like libbpf|Distribution`linux-tools` package|The package is tied to the running kernel and<br>missing on WSL2 and other custom kernels|
|2026-12-09|`.proto` written by the facilitator with the<br>contract, before any implementation|Written in the first feature that needs it|Implementers may not edit`proto/`, and<br>FEAT-002 and FEAT-004 need it before<br>FEAT-005|
|2026-12-09|Process start time in the API as<br>`/proc/<pid>/stat` clock ticks|Nanoseconds since boot|The client can only read ticks from`/proc`; an<br>exact`==` comparison must be possible on both<br>sides; cyclic PID allocation makes reuse within<br>one tick impossible|
|2026-12-09|Error details as`google.rpc.ErrorInfo` with<br>vendored`google/rpc` protos|Reason in trailing metadata|Standard gRPC rich-error model; decoded<br>directly by`tonic-types` and gRPC C++|
|2026-12-09|Socket path overridable<br>(`AGENT_TRACE_SOCKET`, `--socket`)|Fixed path only|Tests need a socket without root|
|2026-12-09|Default argv masking and the`drops` map from<br>the first event-capturing feature|Add them in later features|The contract's masking guarantee and loss<br>counting hold from the start|
|2026-12-09|Development environment as FEAT-000, done<br>by the owner and the facilitator|Agents install packages; README written<br>without installing|Agents never run root commands; versions are<br>recorded only after they are installed and<br>checked|
|2026-12-09|`run` pauses the command in a self-executed<br>helper (`agent-trace __run-helper`)|Child waiting in`pre_exec`; `fork` before the<br>tokio runtime|`spawn()` returns only after`exec`, so`pre_exec`<br>waiting deadlocks; the helper needs no`unsafe`|
|2026-12-09|At attach, processes the walk finds are shown as<br>`/proc` snapshots; one`ProcessCreated` per<br>(PID, start time); observed execs always kept|Pause the session's kernel events during the<br>walk; snapshot exec only for processes started<br>before registration|Simple; holding events would add ring-buffer<br>pressure, and nothing is skipped on purpose<br>(loss is detected and reported); processes<br>created during the walk still show their command|
|2026-12-09|Invalid UTF-8 in system strings escaped as`\xHH`<br>(`\\` for a backslash)|`bytes` fields|Keeps v1 additive and the dashboard simple;<br>exact round trip|
|2026-12-09|Processes found at WATCH attach appear as<br>synthetic`ProcessCreated` and`ProcessExec`<br>events|A separate process-list RPC|One event stream describes the whole tree;<br>additive proto change|
|2026-12-09|Dashboard needs added to v1 from the<br>wireframes:`ListProcesses`, per-severity alert<br>counts, boot time, subtree filter|Client reads all process and alert events|Long sessions stay fast; additive changes only|
|2026-12-09|Web demo Open Files from a snapshot taken<br>during recording|Tab disabled in the demo|The demo shows every dashboard feature|
|2026-12-09|Harnesses are module-level`CLAUDE.md` files<br>plus a root`CLAUDE.md` for shared rules|Harness documents in`docs/harness/`|Claude Code loads them automatically per<br>directory; each agent sees only its own module's<br>rules|


<!-- page 27 -->

|Date|Decision|Alternatives considered|Reason / evidence|
|---|---|---|---|
|2026-12-09|Squash merge; CI runs build, unit, and eBPF<br>integration tests|Merge commits; local-only tests; CI without eBPF<br>tests|One reviewed feature per commit on`main`;<br>kernel regressions caught automatically|

### Architecture decision records

### ADR-001: Split into a privileged C++ daemon and an unprivileged Rust client over gRPC on a Unix socket

• **Status:** accepted

• **Context:** eBPF loading needs privileges; the product requires that only the daemon runs

privileged. The owner fixed C/C++ for collection and Rust for the UI.

• **Decision:** two processes and two projects (daemon/, monitor/), connected only by the

gRPC API in proto/ (CON-daemon-api), served on a Unix socket with per-call caller UID checks.

• **Alternatives:** one binary with FFI (mixes privileged and unprivileged code, complex build);

localhost TCP (no caller identity, needs authentication).

• **Consequences:** every client feature goes through the contract, so API changes follow the

contract change protocol. Each side builds and tests independently. The browser cannot reach the daemon directly, so monitor
needs its own local web server.


<!-- page 28 -->

## Source reference — docs/product.md

## agent-trace: Product Requirements

**Audience:** Project owner; all implementation agents (for context)

**Owner:** Project owner (human)

**Implementation responsibility:** n/a

**Change responsibility:** Project owner proposes and approves

**Status:** confirmed **Last updated:** 2026-12-09

### Overview

When a developer delegates work to an AI coding agent, they cannot easily see what the agent actually does on their machine:
which commands it runs, which files it reads or writes, and which remote hosts it talks to. agent-trace records this for an agent and
the processes it spawns on a Linux host, using eBPF, and shows it in a local web dashboard both live and after the fact. A
read-only web demo with sample data is published so reviewers can see it without installing anything. It works with any CLI agent
(Claude Code, Codex CLI, Gemini CLI, …) because it traces processes, not agent-specific APIs.

agent-trace is a standalone product: it does not use, embed, or depend on any AI agent or AI service at build time or run time.
Agents appear only as the processes it observes. (The project is developed with AI assistance, but that is a development process,
recorded in the architecture document, and not part of the product.)

agent-trace is also the owner's portfolio project: it should demonstrate Linux systems programming (eBPF, a C/C++ daemon, IPC)
and application development (a Rust dashboard).

### Usage

```text
# Start the collection daemon (privileged)
sudo agent-trace daemon start
```

```text
# Open the local web dashboard
agent-trace monitor
```

```text
# Observe a running process and its descendants (--follow also prints events)
agent-trace watch --pid 12345 [--follow]
```

```text
# Run a command and observe it from the start
agent-trace run -- codex
```

```text
# End a session that is still open (e.g. background processes left running)
agent-trace stop <session-id>
```

Only daemon start and daemon stop need sudo. daemon status, monitor, watch, run, and stop run as a normal user
and talk to the daemon. The daemon is written in C/C++; every other command is part of one Rust client.

### Goals

• **Session visibility:** for one agent session, record the supported process, file, and

network events of the agent's process tree, and make any gaps in that record visible.

• **Live and historical views:** watch a session as it runs, and browse or filter past

sessions after the daemon or dashboard restarts.

• **Rule-based alerts:** highlight events that match user-defined rules (e.g. a read of

~/.ssh/*, a connection to an unknown domain).

• **Build and run from source:** anyone can clone the repository, build the binaries with

documented standard tools, and run the commands above directly, with no account, API key, or external service.

• **Portfolio quality:** clear, reviewable code with documented design decisions that the owner

understands line by line and can explain.

### Non-goals

• Blocking or enforcing anything; agent-trace only observes and alerts.


<!-- page 29 -->

• Capturing TLS payloads or any application-layer request/response content.

• Monitoring multiple hosts or a fleet from one place.

• Platforms other than Linux.

• Agent-specific integrations (hooks, prompts, token or cost tracking).

• Managing user accounts, roles, or authentication. (Preventing a normal user from observing

processes they are not allowed to see through the privileged daemon is still required; see REQ-SESS-6.)

• Using the published web demo to connect to a real daemon.

• Processes in containers or other PID namespaces than the host's: watch --pid takes host PIDs,

and only processes in the host PID namespace are supported.

### Target users

• **Linux developers who delegate tasks to local CLI agents:** want to know what the agent did

to their system and network, and to be warned about sensitive actions.

• **Portfolio reviewers and course evaluators:** read the code and docs, run the executables, or

open the web demo to judge the owner's systems and application skills.

### Scope

**In scope (first release):**

*Sessions and process tree*

• Start a session in one of two ways:

• agent-trace run -- <command>: the session covers the launched process and every

descendant from the start.

• agent-trace watch --pid <PID>: the session covers the target process and every descendant

created after the attach. Activity before the attach is not captured. Descendants that already exist at attach time are discovered
and included.

• Session membership is decided by lineage at creation time: a process created inside a session

stays in it even if it later detaches (double fork, re-parented to init or a subreaper). So background processes the agent leaves
behind stay observed.

• A session ends when its root process and every tracked descendant have exited, or when the

user stops it (agent-trace stop <session-id>, the dashboard, or Ctrl-C on watch). Stopping a session ends observation
only; it never signals or kills the observed processes.

• Several sessions can run at the same time, but a process belongs to exactly one session.

watch on a process that is already in a session is refused with the existing session's ID; run started inside a traced process tree
belongs to that outer session.

• Track process lifecycle events: creation (fork/clone), program execution (exec: path, argv,

working directory), and exit (exit code or signal), each with its parent.

• Identify a process by **PID + process start time**, not PID alone, so a reused PID is never

mistaken for an earlier process.

*File monitoring*

• **File Activity** (history): a per-session record of these operations, each with process,

path, time, and result (success or error code):

• open (with access flags) and close;

• read and write, recording both the **requested size** and the **actual result** (bytes

transferred or error);


<!-- page 30 -->

• create, delete (unlink), rename (old and new path), and truncate.

• **Open Files** (current state): for each live process in a session, the files it currently has

open, derived from the open/close events and shown separately from the history.

• File changes made through memory mappings (mmap) are outside the first release's tracking

guarantee. The covered I/O calls are listed in REQ-FILE-5.

*Network monitoring*

• **TCP connections:** connect and accept, local and peer address/port, bytes sent and received,

and close.

• **UDP traffic:** per process and peer address/port, datagrams and bytes sent and received.

• **DNS:** names queried and addresses returned. Linking a connection to the domain name it was

resolved from is **best-effort**: it can be missing or ambiguous (shared or cached addresses, encrypted DNS, resolvers outside
the session).

• No TLS payloads or application-layer content are collected.

*Command-line behavior*

• run and watch print only session information to stderr: the session ID and dashboard

address at start, and a summary at the end (event count, alert count, whether events were lost). They never print into the agent's
own output. watch --follow also prints events one per line.

• run returns as soon as the wrapped command exits, with its exit code, and its summary notes

how many tracked processes are still running. The session itself stays open while they run. agent-trace's own errors use separate
exit codes and happen only before the command starts.

• If the daemon is not running or tracing cannot start, run refuses to start the command,

explains why and how to start the daemon, and exits with an agent-trace error code. A command meant to be observed never runs
unobserved.

*Storage and dashboard*

• Persist sessions and events locally in SQLite.

• Stream events from the daemon to its clients over gRPC.

• agent-trace monitor opens a local web dashboard (Rust + Dioxus): session list, per-session

event timeline, Open Files view, filters by event type / process / path / domain, alert highlights, and a visible marker when a session
lost events.

*Alerts*

• Rules are defined in a local rule file. A rule targets one event type (process, file, or

network) and matches its fields together (AND): path glob, executable and argument pattern, domain / address / port, access
mode. Each rule has a severity: info, warn, or critical.

• A default rule set ships with the product and covers at least credential and key files

(e.g. ~/.ssh/*, cloud credentials, .env) and writes to shell startup files.

• Alerts appear highlighted in the dashboard in real time, in the end-of-session summary of

run/watch, and highlighted in watch --follow output. critical alerts also raise a desktop notification where the
environment supports one.

*Distribution*

• Prebuilt Linux executables (daemon and client) are published as releases, in addition to

building from source.

• A read-only web demo of the dashboard with recorded sample sessions is published on the web.

It does not connect to any daemon.


<!-- page 31 -->

**Later / out of scope:**

• Auto-detecting agent processes by name (explicit run and watch --pid cover the first release).

• Guaranteed tracking of mmap-based file changes.

• TLS plaintext capture via uprobes (fragile with statically linked TLS in Node/Bun; stores secrets).

• Blocking via LSM BPF (risk of false denials; kernel-version limits).

• Multi-host collection.

• Export to JSON or OpenTelemetry.

• Dioxus desktop app and a terminal UI (ratatui; the Dioxus TUI renderer is not maintained).

• A public web dashboard that connects to a real daemon (needs gRPC-Web, authentication, and a

network-exposed endpoint).

• Correlation rules across events (sequences, frequencies).

• Tracing agents that run inside containers (PID-namespace-aware attach and attribution).

### Success criteria

Verified for the supported event types listed in Scope, under normal operating conditions: a supported kernel (see Constraints), the
daemon running before the session starts, and an event rate within the limits set in the non-functional requirements.

• On a clean Linux machine that meets the constraints, a new user can build all binaries from the

repository by following the README alone and run sudo agent-trace daemon start.

• Running a real CLI agent (e.g. Claude Code or Codex CLI) with agent-trace run on a real task

shows its process, file, and network events in the dashboard, live and again after restarting the daemon and the dashboard.

• agent-trace run returns the wrapped command's exit code, and refuses to start the command

when the daemon is not running.

• A background process left behind by the agent, including one that daemonizes itself, is still

observed after the agent exits; run has already returned, and the session ends when that process exits or when the user runs
agent-trace stop.

• agent-trace watch --pid on an already-running agent shows the events of that process and of

the descendants it creates after the attach.

• A reused PID is never attributed to an earlier process in the same session.

• Reading a file under ~/.ssh from a session raises a visible alert with the default rules, and

a critical alert raises a desktop notification on a supported desktop.

• The published web demo opens in a browser without installing anything and shows the sample

sessions.

• When events are dropped (e.g. a full kernel buffer), the loss is detected and reported for the

affected session in the dashboard, with a count when one is available. A session is never shown as complete while known losses
exist.

• The owner can explain each module's design and its key code paths.

### Non-functional requirement areas

Targets are set as NFRs with IDs in stage 3. Each area below must get at least one NFR:

• **Performance overhead:** added latency or CPU cost for traced processes, and daemon CPU use.

• **Memory usage:** daemon (kernel maps and user space) and dashboard.

• **Event loss rate:** acceptable loss under a defined load, and how loss is measured.

• **Storage:** database growth per session or per hour, and retention/cleanup.

• **Privacy:** recorded data (argv, paths, domains) can contain secrets. Data stays on the local


<!-- page 32 -->

machine, the database file is protected by file permissions (no password), and the dashboard listens on the local host only.
Redaction and retention defaults: REQ-STORE-2, REQ-STORE-3.

### Constraints

• **Linux only.**

• **Kernel BTF:** the eBPF programs are built with CO-RE, which needs a kernel that exposes BTF

type information (/sys/kernel/btf/vmlinux). This is a requirement of the chosen approach, not of eBPF in general. The first
release does not need a fallback for kernels without BTF. The minimum kernel version is 5.15. The owner's development
environment (WSL2, kernel 6.18) exposes BTF and enables CONFIG_BPF_SYSCALL, CONFIG_BPF_LSM, and CONFIG_KPROBES.

• **Privileges:** only the collection daemon runs privileged, as root. The CLI (monitor, watch, run) and the dashboard run as

a normal user.

• **Technology chosen by the owner:** collection daemon in C/C++ with eBPF, gRPC, and SQLite;

all other commands in one Rust client, with the dashboard built on Dioxus (web).

• **Course requirement:** the project must be turned into an executable or published on the web

for use. Met by the release executables; the public web demo adds a no-install view.

• **No runtime or build-time dependency on any AI agent or AI service.**

• **Single local user, no passwords:** the dashboard and CLI have no login or password. Access is

limited by the OS instead: the dashboard listens on the local host only, and the daemon's local IPC endpoint is protected by file
permissions and the caller's user ID.

### Open questions

Product questions are settled in [architecture.md](architecture.md), [requirements.md](requirements.md), and the module specs.
Remaining technical questions are tracked in the Open questions of architecture.md.

### Decision log

One row per decision criterion. Details of each choice live in the sections above; this log keeps what they do not say: the
alternatives that were rejected, and why.

|Date|Criterion|Decision|Alternatives considered|Reason|
|---|---|---|---|---|
|2026-12-09|What is traced|Any agent's process tree (agent-agnostic)|Claude Code–specific hooks|Not tied to one agent product|
|2026-12-09|Deployment|Single Linux host|Multi-host fleet|Much larger scope and security surface for<br>a first release|
|2026-12-09|Session start|`run -- <cmd>` and`watch --pid`<br>`<PID>`|Auto-detect by process name|Explicit start has no false matches and is<br>easy to test|
|2026-12-09|Dashboard form|Local web app opened by`agent-trace`<br>`monitor`|Desktop app|One`agent-trace` entry point (owner's<br>choice)|
|2026-12-09|Network depth|TCP/UDP metadata + DNS, no payloads|TLS plaintext via uprobes|See "Later / out of scope"|
|2026-12-09|Response to events|Observe and alert|Observe only; block via LSM BPF|Alerts add much value at low cost;<br>blocking: see "Later / out of scope"|
|2026-12-09|Completeness promise|Detect and report event loss|Guarantee no loss|Kernel buffers can overflow under load; a<br>no-loss promise cannot be verified,<br>reported loss can|
|2026-12-09|Process identity|PID + process start time|PID only|PID reuse (see Scope)|
|2026-12-09|File change coverage|`mmap` writes outside the guarantee|Track`mmap` writes|They bypass the read/write path and are<br>costly to track reliably|
|2026-12-09|Session end|Root and all tracked descendants exited<br>(`watch`: also Ctrl-C)|Root process exit; root exit plus a<br>grace period|Agents leave background processes; their<br>activity must not be lost|
|2026-12-09|Detached descendants|Stay in the session (lineage at creation<br>time)|Follow the current parent; drop<br>when re-parented|Daemonizing must not be a way to escape<br>observation|
|2026-12-09|`run` return vs. session<br>end|`run` returns when the wrapped command<br>exits; the session continues;`stop` ends it|`run` waits for all descendants|Scripts are not blocked by long-lived<br>background processes|
|2026-12-09|Concurrent sessions|Allowed; each process in exactly one<br>session|Overlapping membership; one<br>session at a time|Every event has one owner, which keeps<br>storage and display simple|
|2026-12-09|CLI output|Session info on stderr; events only with<br>`watch --follow`|Always print events|`run` shares the terminal with interactive<br>agents|


<!-- page 33 -->

|Date|Criterion|Decision|Alternatives considered|Reason|
|---|---|---|---|---|
|2026-12-09|`run` exit code|Wrapped command's exit code|Reflect alerts or loss|`run` can wrap commands in scripts without<br>changing their behavior|
|2026-12-09|Daemon unavailable|`run` refuses to start the command|Warn and run untraced; refuse<br>unless forced|A command meant to be observed must<br>never run unobserved|
|2026-12-09|Client language|One Rust client for all non-daemon<br>commands|Separate CLI and dashboard<br>programs|Shares the gRPC client and event model;<br>clear C/C++ daemon vs. Rust client<br>boundary|
|2026-12-09|Delivery form|Release executables + public read-only<br>web demo|Public web connected to a<br>daemon (loopback or any IP:port);<br>desktop app; executables only|Meets the course requirement without<br>exposing the privileged daemon to the<br>network|
|2026-12-09|Rule model|One event type, fields matched with AND,<br>severity|Correlation rules; path/domain lists<br>only|Enough for common checks (including<br>command patterns) while staying simple to<br>build and test|
|2026-12-09|Alert display|Dashboard, CLI summary and`--follow`,<br>desktop notification for`critical`|Dashboard only; no desktop<br>notification|Critical alerts must reach the user even<br>when the dashboard is closed|
|2026-12-09|PID namespaces|Host PID namespace only|Namespace-aware tracing of<br>containerized agents|PIDs differ inside containers; supporting<br>them needs namespace-aware attach and<br>attribution|
|2026-12-09|Product boundary|No AI agent or AI service in the product|—|Anyone must be able to build and run it<br>from the repository alone|


<!-- page 34 -->

## Source reference — docs/requirements.md

## agent-trace: Requirements

**Audience:** Implementation agents for daemon and monitor; project owner

**Owner:** Project owner (human)

**Implementation responsibility:** Per the Module column (daemon, monitor, or both)

**Change responsibility:** Agents may propose; project owner approves

**Status:** confirmed **Last updated:** 2026-12-09

Checkable requirements derived from [product.md](product.md) and [architecture.md](architecture.md). Requirements that cross
the module boundary are realized through [CON-daemon-api](contracts/daemon-api.md). Row status: draft → confirmed →
implemented → verified. The Test(s) column is filled in on the feature branch before review.

Terms: a **session** is one traced process tree; a **process** is identified by PID + process start time; **own** means the caller's
UID equals the process or session owner's UID (root owns everything).

### Functional requirements

### Sessions (SESS)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-SESS-1|both|`run` traces the launched process from its first<br>instruction: the command is executed only after<br>the daemon has registered its PID.|A command that opens a file immediately at<br>startup has that open recorded, and its exec event<br>is the session's first process event.||confirmed|
|REQ-SESS-2|both|`watch --pid` traces the target and every<br>descendant created after the attach; descendants<br>existing at attach time are discovered and<br>included.|For a tree with an existing child, both the child's<br>and a newly created grandchild's later activity are<br>recorded; activity before the attach is not.||confirmed|
|REQ-SESS-3|daemon|Membership follows lineage at creation time and<br>survives re-parenting.|A process that double-forks and is re-parented to<br>init keeps being recorded after the session's root<br>exits.||confirmed|
|REQ-SESS-4|both|A session ends when its root and every tracked<br>descendant have exited, or when the user stops it<br>(`stop`, dashboard, Ctrl-C on`watch`). Stopping<br>never signals or kills observed processes.|After`stop`, no further events are recorded and the<br>observed processes are still running.||confirmed|
|REQ-SESS-5|daemon|A process belongs to at most one session.`watch`<br>on a process already in a session is refused with<br>that session's ID;`run` started inside a traced tree<br>belongs to the outer session.|Both cases behave as stated; no event appears in<br>two sessions.||confirmed|
|REQ-SESS-6|daemon|A normal user can start sessions only for own<br>processes and can list, read, stream, and stop<br>only own sessions; root can do all.|`watch` on another user's PID fails with a<br>permission error; another user's sessions are<br>invisible.||confirmed|
|REQ-SESS-7|daemon|Processes are identified by PID + start time; a<br>reused PID is never attributed to an earlier<br>process.|In a test that forces PID reuse inside a session,<br>the two processes appear as distinct processes.||confirmed|
|REQ-SESS-8|daemon|Sessions still active when the daemon stops are<br>ended with status`interrupted` and are not<br>resumed after restart.|After a daemon restart, an earlier active session<br>shows`interrupted` and is marked incomplete.||confirmed|

### Process events (PROC)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-PROC-1|daemon|Record process creation (fork/clone of a new<br>process; new threads are not processes), exec<br>(path, argv after masking, working directory), and<br>exit (exit code or terminating signal), each with the<br>parent process.|A scripted tree of fork, exec, and exits with codes<br>and signals is recorded exactly.||confirmed|
|REQ-PROC-2|daemon|Every event carries the process identity and the<br>thread ID (TID) of the acting thread. Views and<br>rules work per process.|Events from two threads of one process share the<br>process identity and show different TIDs.||confirmed|


<!-- page 35 -->

### File events (FILE)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-FILE-1|daemon|Record open (absolute path, access flags, result)<br>and close for every file opened in a session.|Opens of existing, missing, and permission-denied<br>files are recorded with the right result.||confirmed|
|REQ-FILE-2|daemon|For regular files, aggregate reads and writes per<br>open handle: call count, requested bytes, actual<br>bytes, and error count, separately for read and<br>write. A summary is emitted at close and at least<br>every 2 seconds while the handle has new activity.|Reading 10 × 4096 bytes from a 30 000-byte file<br>reports 10 calls, 40 960 requested, 30 000 actual.||confirmed|
|REQ-FILE-3|daemon|Record create, delete (unlink), rename (old and<br>new path), and truncate, each with its result.|Each operation, successful and failing, is recorded<br>once with correct paths.||confirmed|
|REQ-FILE-4|both|Keep the Open Files state of each live process<br>from open/close events; for`watch`, include files<br>already open at attach time.|The Open Files view matches`/proc/<pid>/fd`<br>for regular files at a sampled moment.||confirmed|
|REQ-FILE-5|daemon|Covered I/O calls:`read`, `write`, `pread64`,<br>`pwrite64`, `readv`, `writev`. Not covered:<br>memory-mapped I/O,`sendfile`, `splice`,<br>`io_uring`. The uncovered paths are listed in the<br>user documentation.|Covered calls are aggregated; the README lists<br>the uncovered paths.||confirmed|

### Network events (NET)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-NET-1|daemon|Record TCP connect and accept (local and peer<br>address and port, IPv4 and IPv6, result), bytes<br>sent and received, and close.|A connection to a local test server over IPv4 and<br>IPv6 is recorded with correct addresses and byte<br>counts.||confirmed|
|REQ-NET-2|daemon|Record UDP traffic per (process, peer address and<br>port): datagrams and bytes in each direction, first<br>and last time.|Sending 5 datagrams to one peer produces one<br>flow with 5 datagrams and the right byte count.||confirmed|
|REQ-NET-3|daemon|Record plain DNS (UDP/TCP port 53) queries and<br>answers: name, type, returned addresses. Link<br>connections to names by address within the<br>session, marked as best-effort. Encrypted DNS is<br>not decoded.|Resolving a name and connecting to the result<br>shows the connection with that name, flagged<br>best-effort.||confirmed|
|REQ-NET-4|daemon|Record Unix domain socket connects: socket path<br>and result (no traffic accounting).|A connect to a test socket path is recorded with its<br>path.||confirmed|

### Command line (CLI)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-CLI-1|monitor|`daemon start` requires root, starts<br>`agent-traced` detached, and returns 0 once the<br>daemon answers`GetDaemonStatus`; it fails with<br>a clear message if the daemon is already running<br>or does not become ready within 10 s.`daemon`<br>`stop` stops it gracefully;`daemon status` prints<br>whether it is running, its version, and active<br>session count.|Each command behaves as stated, including the<br>already-running and not-root cases.||confirmed|
|REQ-CLI-2|monitor|`run` and`watch` print to stderr only: session ID<br>and dashboard address at start; at the end,<br>events, alerts, loss status, and (for`run`)<br>processes still running. They never write to the<br>traced command's stdout.|Output of`agent-trace run -- echo hi` on<br>stdout is exactly`hi\n`.||confirmed|
|REQ-CLI-3|monitor|`run` exits with the wrapped command's exit code<br>(128 + signal number if it was killed by a signal).<br>agent-trace's own failures before the command<br>starts use 125 (agent-trace error), 126 (command<br>not executable), and 127 (command not found).|`run -- sh -c 'exit 3'` exits 3; a missing<br>command exits 127.||confirmed|
|REQ-CLI-4|monitor|If the daemon is unreachable or refuses the<br>session,`run` does not execute the command,<br>explains why and how to start the daemon, and<br>exits 125.|With the daemon stopped, a`run` of a command<br>that creates a file exits 125 and the file does not<br>exist.||confirmed|
|REQ-CLI-5|monitor|`watch` runs until its session ends or Ctrl-C (which<br>stops the session).`--follow` also prints one line<br>per event to stdout, with alerts highlighted.|Both end conditions and the`--follow` output<br>work as stated.||confirmed|
|REQ-CLI-6|monitor|`stop <session-id>` ends an own session.|Stopping an own session succeeds; another<br>user's session fails with a permission error.||confirmed|
|REQ-CLI-7|monitor|`monitor` starts the local server on 127.0.0.1<br>(default port 8730,`--port` to change), prints the<br>URL, and opens the browser when possible. A<br>busy port is reported clearly.|The dashboard loads from the printed URL; a<br>busy port gives a clear error.||confirmed|


<!-- page 36 -->

### Alerts (ALERT)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-ALERT-1|daemon|Rules are read from<br>`/etc/agent-trace/rules.toml`. A rule has<br>an ID, description, severity (`info`, `warn`,<br>`critical`), one event type, and match fields<br>combined with AND: path glob, executable glob,<br>argv glob, domain glob, address, port, access<br>mode, socket path glob. Globs support`*`, `**`, `?`,<br>and a leading`~` meaning the session owner's<br>home.|Each match field is covered by a test rule that<br>matches and one that does not.||confirmed|
|REQ-ALERT-2|daemon|Rules are loaded at daemon start. An invalid rule<br>file stops the start with the file, line, and reason.|A rule file with a syntax error makes`daemon`<br>`start` fail and report the line.||confirmed|
|REQ-ALERT-3|daemon|Every event is evaluated before storage;<br>matching alerts are stored linked to the event and<br>published to subscribed clients.|An event matching two rules has two alerts,<br>stored and streamed.||confirmed|
|REQ-ALERT-4|daemon|A default rule file ships in`packaging/` and<br>covers at least: reads of`~/.ssh/**`,<br>`~/.gnupg/**`, `~/.aws/credentials`,<br>`~/.config/gcloud/**`, `**/.env` (critical);<br>writes to`~/.bashrc`, `~/.zshrc`, `~/.profile`<br>(warn); connects to`/var/run/docker.sock`<br>(critical).|Each default rule fires in a scripted scenario.||confirmed|
|REQ-ALERT-5|monitor|`run`, `watch`, and`monitor` raise a desktop<br>notification (freedesktop notifications) for each<br>`critical` alert of the user's sessions. Where<br>notifications are unavailable, they warn once and<br>continue.|A critical alert produces a notification on a<br>desktop session; on a headless system the<br>command still works.||confirmed|

### Storage and loss (STORE)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-STORE-1|daemon|Sessions, events, alerts, and loss records are<br>stored in<br>`/var/lib/agent-trace/agent-trace.db`<br>and survive daemon restarts.|After a restart, an earlier session and all its events<br>are readable through the API.||confirmed|
|REQ-STORE-2|daemon|Sessions that ended more than<br>`retention_days` ago (config, default 30; 0<br>keeps everything) are deleted at start and once a<br>day.|With retention 1 and a session ended 2 days ago,<br>the session is gone after the next cleanup.||confirmed|
|REQ-STORE-3|daemon|argv is masked before storage with default<br>patterns (values of`Authorization:` headers,<br>`--password`, `--token`, `--api-key`, `--secret`<br>options in`--opt value` and`--opt=value`<br>form, AWS access key IDs). Patterns can be<br>added or masking disabled in<br>`/etc/agent-trace/config.toml`. Masked<br>text is replaced with`***`.|`curl -H "Authorization: Bearer abc"`<br>`--token=xyz` is stored as`curl -H`<br>`"Authorization: ***" --token=***`.||confirmed|
|REQ-STORE-4|daemon|Events dropped in the kernel are counted per<br>session and stored as loss records; a session with<br>any known loss or interruption is marked<br>incomplete.|Under induced overload, the session is marked<br>incomplete with a non-zero loss count.||confirmed|

### Dashboard (DASH)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-DASH-1|monitor|Session list of own sessions: start and end time,<br>root command, status, event count, alert count,<br>incomplete marker.|The list matches the API data for a set of test<br>sessions.||confirmed|
|REQ-DASH-2|monitor|Session timeline that updates live for active<br>sessions and shows full history for ended ones.|A new event appears in an open timeline without<br>reload.||confirmed|
|REQ-DASH-3|monitor|Filters by event type, process, path, and domain.|Each filter narrows the timeline to matching<br>events only.||confirmed|
|REQ-DASH-4|monitor|Open Files view for the live processes of a<br>session.|The view updates when a traced process opens<br>and closes a file.||confirmed|
|REQ-DASH-5|monitor|Alerts are highlighted by severity; incomplete<br>sessions show a visible loss marker with the<br>count when known.|Highlight and marker appear for test data with<br>alerts and loss.||confirmed|
|REQ-DASH-6|monitor|Light and dark themes. The first visit follows the<br>operating system setting; a theme chosen with the<br>header button is stored in the browser and<br>reused. The web demo behaves the same.|With the OS in dark mode the dashboard opens<br>dark; after choosing light it stays light on reload.||confirmed|


<!-- page 37 -->

### Web demo (DEMO)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-DEMO-1|monitor|A static build of the dashboard with bundled<br>sample sessions, with no daemon or server<br>connection. Sample data contains no real secrets,<br>user names, or personal paths.|The demo works offline from static files; a review<br>of the sample data finds no personal data.||confirmed|
|REQ-DEMO-2|monitor|CI publishes the demo to GitHub Pages from<br>`main`.|After a push to`main`, the Pages site shows the<br>new build.||confirmed|

### Build and delivery (BUILD)

|ID|Module|Requirement|Acceptance criteria|Test(s)|Status|
|---|---|---|---|---|---|
|REQ-BUILD-1|both|On a clean Ubuntu 24.04 x86_64 system, the<br>README's package install command plus`make`<br>builds both executables, and`make test` runs all<br>unprivileged tests.|CI job on a fresh runner follows the README<br>steps and succeeds.||confirmed|
|REQ-BUILD-2|both|A release tag publishes`agent-traced` and<br>`agent-trace` for Ubuntu 24.04 x86_64 on<br>GitHub Releases.|Executables from a release run on a fresh Ubuntu<br>24.04 with only the documented runtime<br>packages.||confirmed|
|REQ-BUILD-3|both|No build or runtime dependency on any AI agent<br>or AI service.|Review of build files and dependency lists.||confirmed|

### Non-functional requirements

Initial targets; adjust through a requirement change when measurements give evidence.

Measurement conditions for PERF, MEM, LOSS, and STOR rows: release build; the owner's machine (WSL2) or a CI
ubuntu-24.04 runner, recorded with the result; median of 3 runs. The load test generates, per second after aggregation, 50 %
file events (open, close, I/O summaries), 20 % process events (fork, exec, exit), and 30 % network events (TCP connect and close,
UDP, DNS). The syscall-heavy benchmark repeats open, read, close on /dev/null. Load generators and scripts are defined
in FEAT-020.

|ID|Requirement|Measure / threshold|How verified|Status|
|---|---|---|---|---|
|NFR-PERF-1|Overhead on untraced processes|≤ 3 % wall-time increase on a syscall-heavy<br>benchmark|Benchmark with the daemon running vs.<br>stopped|confirmed|
|NFR-PERF-2|Overhead on traced processes|≤ 10 % wall-time increase on a real workload<br>(e.g.`cargo build`, `npm install`)|Benchmark traced vs. untraced|confirmed|
|NFR-PERF-3|`run` start latency|≤ 200 ms added before the command starts|Timestamped test|confirmed|
|NFR-PERF-4|Live display latency|≤ 1 s from event to dashboard (p95)|Instrumented end-to-end test|confirmed|
|NFR-MEM-1|Daemon memory|User-space RSS≤ 100 MB; BPF maps and<br>ring buffer≤ 64 MB total|`ps` and`bpftool` during the load test|confirmed|
|NFR-LOSS-1|Loss under normal load|0 lost events at 1 000 events/s (after<br>aggregation) sustained for 10 min|Load test|confirmed|
|NFR-LOSS-2|Loss reporting accuracy|Reported loss count equals events actually<br>dropped|Induced-overload test|confirmed|
|NFR-STOR-1|Storage efficiency|≤ 300 B per stored event on average, including<br>indexes|Database size ÷ event count after the load test|confirmed|
|NFR-PRIV-1|Database protection|Database file mode 0600, owner root|Integration test|confirmed|
|NFR-PRIV-2|Local-only dashboard|Server binds only to 127.0.0.1 and rejects<br>requests whose Host is not`localhost` or<br>`127.0.0.1` with the configured port|Integration test|confirmed|
|NFR-PRIV-3|No outbound traffic|Neither executable opens network connections<br>other than the local socket and the local<br>dashboard server|Integration test under tracing|confirmed|
|NFR-PRIV-4|Masking by default|REQ-STORE-3 masking is on in the default<br>configuration|Configuration test|confirmed|
|NFR-PRIV-5|Data handling by kind|argv and`command_line` are masked by the<br>same rules; paths, domains, and addresses<br>are stored unmasked (they are what the user<br>observes) and protected by NFR-PRIV-1 and<br>REQ-SESS-6; masking can be turned off only<br>in`config.toml`|Configuration test; API test that<br>`command_line` is masked|confirmed|


<!-- page 38 -->

## Source reference — docs/contracts/daemon-api.md

## CON-daemon-api v1: daemon ↔ monitor

**Audience:** Agents implementing daemon and monitor; project owner

**Owner:** Project owner (human)

**Implementation responsibility:** daemon implements; monitor consumes

**Change responsibility:** Any affected module may propose via the change protocol; project owner approves

**Status:** confirmed **Last updated:** 2026-12-09

### Purpose

The only interface between the privileged daemon and the user-facing client: starting and stopping sessions, reading stored data,
and streaming live events and alerts. Everything the monitor needs from the daemon goes through this API.

### Transport and identity

• gRPC over the Unix domain socket /run/agent-trace/agent-trace.sock (gRPC target

unix:///run/agent-trace/agent-trace.sock). No TCP listener. The path can be overridden on both sides, for tests and
development: the client reads the environment variable AGENT_TRACE_SOCKET, the daemon takes --socket <path>.

• The caller is identified by the socket peer credentials (UID, PID); requests carry no user

identity fields. Access rules: REQ-SESS-6. A process is "own" when its real UID equals the caller's peer UID; root (UID 0) may act
on every process and session.

• Schema: proto/agenttrace/v1/daemon.proto, package agenttrace.v1, service DaemonService.

The .proto file is the normative source for names and field numbers; this document fixes the operations, semantics, errors, and
guarantees. Error details use the unmodified googleapis files in proto/google/rpc/. Both sides generate code from proto/ at
build time.

• **Process identity:** ProcessRef = PID + start_time_ticks, the start time in clock ticks

since boot exactly as field 22 of /proc/<pid>/stat (host PID namespace). The client reads it from /proc; the daemon derives
the same value from the kernel's boot-based start time, so the two compare with ==. Wall time: boot_time_unix_ns +
start_time_ticks × 10I / sysconf(_SC_CLK_TCK) (DaemonStatus; client and daemon share the host). Tick resolution
(10 ms) still identifies processes uniquely: the kernel allocates PIDs cyclically, so reusing a PID within one tick would need
pid_max (4 194 304 by default) process creations in 10 ms.


<!-- page 39 -->

### Interface

### Operations

|RPC|Input|Output|Errors|Notes|
|---|---|---|---|---|
|`GetDaemonStat`<br>`us`|—|`DaemonStatus`|—|Version, API version (`"v1"`), start time,<br>boot time (to convert<br>`start_time_ticks` to wall time),<br>active own sessions, whether tracing is<br>available. Used by`daemon status`<br>and as the readiness probe.|
|`StartSession`|`StartSessionRequest` (`kind` RUN<br>or WATCH,`pid`,<br>`expected_start_time_ticks`,<br>`command_line`: for RUN the wrapped<br>argv, for WATCH the target's<br>`/proc/<pid>/cmdline`, both<br>shell-quoted)|`Session`|`NOT_OWNER`, `PROCESS_NOT_FOUND`,<br>`PROCESS_IDENTITY_MISMATCH`,<br>`PROCESS_IN_SESSION`,<br>`TRACING_UNAVAILABLE`|Returns only after the process is<br>registered in the kernel: all its activity<br>after the response is traced. For<br>WATCH, existing descendants and<br>open files are included before the<br>response, and the session starts with a<br>synthetic`ProcessCreated` and<br>`ProcessExec`<br>(`existing_at_attach = true`) for<br>the target and each existing<br>descendant, parents first; they describe<br>the`/proc` state read during the attach<br>walk (event time = read time), not<br>earlier activity.`existing_at_attach`<br>`= true` marks a snapshot read from<br>`/proc`, not an observed event;<br>snapshots are emitted for every<br>process the attach walk inserts that the<br>fork hook has not already recorded.<br>Each process (PID + start time) has one<br>`ProcessCreated` per session,<br>observed or snapshot, whichever<br>comes first. Every exec after a process<br>is registered is recorded as an<br>observed`ProcessExec` and never<br>dropped; a snapshot`ProcessExec` is<br>not emitted for a process whose<br>observed exec is already recorded. For<br>RUN inside a traced tree: returns the<br>outer session with`joined_existing`<br>`= true`.|
|`StopSession`|`session_id`|`Session`|`NOT_OWNER`, `SESSION_NOT_FOUND`|Idempotent: stopping an ended session<br>returns it unchanged. Never signals<br>processes. The returned<br>`live_process_count` stays frozen at<br>the stop.|
|`ListSessions`|statuses, start-time range,`page_size`,<br>`page_token`|`ListSessionsResp`<br>`onse`|—|Own sessions only (all for root), newest<br>first.|
|`GetSession`|`session_id`|`Session`|`NOT_OWNER`, `SESSION_NOT_FOUND`||
|`ListEvents`|`session_id`, `EventFilter`,<br>`after_seq`, `page_size`|`ListEventsRespon`<br>`se`|`NOT_OWNER`, `SESSION_NOT_FOUND`|Stored events in`seq` order.|
|`StreamEvents`|`session_id`, `EventFilter`,<br>`after_seq`|stream`Event`|`NOT_OWNER`, `SESSION_NOT_FOUND`,<br>`SLOW_CONSUMER`|Sends stored events with`seq >`<br>`after_seq`, then live events, with no<br>gap or duplicate. Completes with OK<br>after the session's last event once it<br>ends.|
|`ListProcesses`|`session_id`, `page_size`,<br>`page_token`|`ListProcessesRes`<br>`ponse`|`NOT_OWNER`, `SESSION_NOT_FOUND`|Every process of the session with<br>parent, latest exec, and exit, ordered by<br>`first_seq` (the session`seq` of the<br>event that first recorded the process);<br>includes attach snapshots. The page<br>token holds the last`first_seq`<br>returned, so processes added while<br>paging appear on later pages, never<br>twice.|
|`ListOpenFiles`|`session_id`|`ListOpenFilesRes`<br>`ponse`|`NOT_OWNER`, `SESSION_NOT_FOUND`|Current state for live processes<br>(REQ-FILE-4).|


<!-- page 40 -->

|RPC|Input|Output|Errors|Notes|
|---|---|---|---|---|
|`StreamAlerts`|`min_severity`|stream`Alert`|`SLOW_CONSUMER`|Live alerts from all own sessions, from<br>the time of the call. Used for desktop<br>notifications. No resume cursor: after a<br>reconnect, recover missed alerts with<br>`ListEvents(alerts_only,`<br>`after_seq = last event_seq`<br>`seen`−` 1, or 0 if none was`<br>`seen for that session)` for every<br>own session that was active at the<br>disconnect or started since<br>(`ListSessions` by start time),<br>including sessions that ended<br>meanwhile; deduplicate alerts by<br>`(session_id, event_seq,`<br>`rule_id)`.|

### Daemon process interface

daemon start|stop|status manage the daemon as a process; only status uses the API.

• **Executable:** agent-traced, run as root. It stays in the foreground and never daemonizes;

the caller detaches it. Options: --version (prints agent-traced <version>, exits 0, no root needed), --socket <path>.
Other options are daemon-internal.

• **Startup:** on success it creates /run/agent-trace/ (0755), the socket (0666; access is

checked per call), and the PID file /run/agent-trace/agent-traced.pid. Ready means GetDaemonStatus answers.

• **Startup failure:** it exits before creating the socket, with exit code 1 (invalid config or

rules, probes cannot load), 2 (bad usage), or 3 (already running), after one stderr line agent-traced: error: <message>;
rule errors name the file and line (/etc/agent-trace/rules.toml:12: <reason>). A socket or PID file left by a dead
daemon is removed at startup.

• **Logs:** stderr only. daemon start redirects stdout and stderr to

/var/log/agent-trace/agent-traced.log (append) and shows its new lines if the daemon exits before it is ready.

• **Stop:** SIGTERM or SIGINT to the PID in the PID file (root only). The daemon marks active

sessions INTERRUPTED, flushes, removes the socket and PID file, and exits 0.

### Data types

Abridged excerpt: some fields and messages are omitted. The .proto is authoritative; read it for the complete types. Enum
values carry their type prefix there (e.g. SESSION_KIND_RUN); prefixes are omitted here.

```text
message ProcessRef {
  uint32 pid = 1;
  uint64 start_time_ticks = 2;  // /proc/<pid>/stat field 22; pid + this = identity
}
```

```text
enum SessionKind   { UNSPECIFIED = 0; RUN = 1; WATCH = 2; }
enum SessionStatus { UNSPECIFIED = 0; ACTIVE = 1; ENDED = 2; STOPPED = 3; INTERRUPTED = 4; }
```

```text
message Session {
  string id = 1;                       // opaque, unique
  SessionKind kind = 2;
  SessionStatus status = 3;
  uint32 owner_uid = 4;
  ProcessRef root = 5;
  string command_line = 6;             // masked
  int64 started_at_unix_ns = 7;
  int64 ended_at_unix_ns = 8;          // 0 while ACTIVE
  uint64 event_count = 9;
  uint64 alert_count = 10;
  uint64 lost_event_count = 11;
  bool incomplete = 12;                // any known loss or INTERRUPTED
  uint32 live_process_count = 13;
  bool joined_existing = 14;           // StartSession(RUN) joined an outer session
}
```

```text
message Event {
  string session_id = 1;
  uint64 seq = 2;                      // per session, strictly increasing, starts at 1
  int64 time_unix_ns = 3;
  ProcessRef process = 4;
  uint32 tid = 5;
  repeated Alert alerts = 6;
  oneof body {
    ProcessCreated process_created = 10;   // parent ProcessRef
```


<!-- page 41 -->

```text
    ProcessExec    process_exec    = 11;   // path, argv (masked), cwd
    ProcessExit    process_exit    = 12;   // exit_code or signal
    FileOpen       file_open       = 20;   // path, flags, result (0 or -errno), fd
    FileClose      file_close      = 21;   // path, fd
    FileIoSummary  file_io         = 22;   // path, fd, read/write: calls, requested, actual, errors; final flag
    FileChange     file_change     = 23;   // CREATE | UNLINK | RENAME | TRUNCATE, path, new_path, result
    TcpEvent       tcp             = 30;   // CONNECT | ACCEPT | CLOSE, local/peer addr+port, bytes, result,
domain, domain_best_effort
    UdpFlow        udp             = 31;   // peer addr+port, datagrams/bytes sent+received, first/last time,
domain
    DnsQuery       dns             = 32;   // name, type, answers
    UnixConnect    unix_connect    = 33;   // path, result
    Loss           loss            = 40;   // dropped count since previous Loss event
  }
}
```

```text
message Alert {
  string rule_id = 1;
  string description = 2;
  Severity severity = 3;               // INFO | WARN | CRITICAL
  string session_id = 4;
  uint64 event_seq = 5;
  int64 time_unix_ns = 6;
}
```

```text
message EventFilter {                  // set fields combine with AND; values within `types` with OR; empty =
everything
  repeated EventType types = 1;
  ProcessRef process = 2;
  string path_glob = 3;
  string domain_glob = 4;
  bool alerts_only = 5;
}
```

Addresses are carried as raw bytes (4 or 16) plus port. Byte strings from the system (paths, argv, cwd, Unix socket paths, DNS
names, command_line) are UTF-8 strings: each byte that is not part of valid UTF-8 becomes \xHH (two uppercase hex digits)
and a literal backslash becomes \\, so the original bytes can be restored exactly. Globs in filters and rules match the escaped
form. The body messages are defined in the .proto.

### Error contract

Every error is a standard gRPC status whose details (grpc-status-details-bin, a google.rpc.Status) contain one
google.rpc.ErrorInfo: domain = "agenttrace", reason from this table, and metadata as listed. The status message is
a human-readable English sentence.

|Reason|gRPC code|Meaning|Caller action|
|---|---|---|---|
|`NOT_OWNER`|PERMISSION_DENIED|Process or session belongs to another user|Report; do not retry|
|`PROCESS_NOT_FOUND`|NOT_FOUND|No such PID|Report|
|`PROCESS_IDENTITY_MISMATCH`|FAILED_PRECONDITION|PID exists but its start time differs (reused PID)|Report; for RUN, do not execute the command|
|`PROCESS_IN_SESSION`|ALREADY_EXISTS|Process already traced<br>(`metadata.session_id`)|`watch`: report the existing session ID|
|`SESSION_NOT_FOUND`|NOT_FOUND|Unknown or deleted session|Report|
|`TRACING_UNAVAILABLE`|UNAVAILABLE|Probes not loaded or daemon shutting down|`run`: do not execute; exit 125|
|`SLOW_CONSUMER`|RESOURCE_EXHAUSTED|Stream buffer for this client overflowed<br>(`metadata.last_seq` = last`seq` sent on this<br>stream, informational)|`StreamEvents`: reconnect with`after_seq` = the<br>last`seq` the client received (0 if none).<br>`StreamAlerts`: reconnect and recover as<br>described in its row above|
|`INVALID_ARGUMENT`|INVALID_ARGUMENT|Malformed request: unspecified`kind`, PID 0,<br>malformed session ID or page token, invalid glob|Bug: fix the caller|

A socket that cannot be reached (daemon not running) surfaces as gRPC UNAVAILABLE without ErrorInfo; run treats it like
TRACING_UNAVAILABLE.

### Sequence: run

```text
sequenceDiagram
  participant M as monitor (agent-trace run)
  participant C as child (paused)
  participant D as daemon
  M->>D: GetDaemonStatus; open StreamAlerts(CRITICAL)
  M->>C: spawn helper; it waits on a pipe
  M->>D: StartSession(RUN, child pid, start time ticks)
  D-->>M: Session (child registered in kernel)
  M->>C: release pipe
  C->>C: exec command (same PID and start time)
  D-->>M: alerts of the session (while it runs)
  M->>D: GetSession for the summary when the command exits
```


<!-- page 42 -->

If StartSession fails, monitor closes the pipe with a failure byte and the child exits without executing the command.

### Guarantees and limits

• **Registration:** after a successful StartSession, every later action of the process and its

descendants is traced (subject to loss, which is reported).

• **Ordering:** within a session, seq is strictly increasing in delivery order. Without a

filter, ListEvents and StreamEvents deliver seq without gaps; a gap never means loss, because loss is reported only by Loss
events. With a filter, gaps are expected, and Loss events are always delivered whatever the filter. time_unix_ns is close to but
not guaranteed monotonic across CPUs.

• **Streams:** the daemon buffers up to 10 000 events per stream; beyond that it ends the stream

with SLOW_CONSUMER. Clients resume from the last seq they received; events that were buffered but not received, and events a
filter skipped, are evaluated again, so nothing is missed or duplicated.

• **Paging:** page_size 0 means 500; values above 5 000 are clamped to 5 000.

• **Loss:** an event is lost when the kernel side cannot record it: a failed ring-buffer

reservation, or a full aggregation map (file_io, udp_flows, tcp_socks, pending) that forces an update to be dropped. Every
lost event is counted per session and reported in Loss events and Session.lost_event_count. User space never drops
events: when storage falls behind, the poll thread waits, and the kernel side then counts loss. SLOW_CONSUMER is not loss: the
events are stored and can be read again.

• **Filter fields:** path_glob matches file paths (FileOpen, FileClose, FileIoSummary,

FileChange.path and new_path), ProcessExec.path, and UnixConnect.path; domain_glob matches
DnsQuery.name and the domain of TCP and UDP events. An event without the field does not match. include_descendants
with process widens the process filter to the process and all its descendants in the session.

• **Visibility:** a non-root caller never receives data of another user, including through

filters, counts, or alerts.

• **Compatibility:** within v1, changes are additive only (new fields, new enum values, new

RPCs); clients ignore unknown fields and treat unknown enum values as "other". Field numbers are never reused. A breaking
change requires agenttrace.v2.

• **Masking:** all argv and command-line strings are already masked (REQ-STORE-3).

• **Restart:** sessions active when the daemon stopped or crashed are INTERRUPTED and

incomplete after the next start (REQ-SESS-8).

### Change protocol

Implementers never edit this document or proto/. An implementer who finds the contract wrong or insufficient stops and
describes the needed change, with evidence, in the feature report. The owner decides; on approval the facilitator updates this
document, the .proto, and the changelog in their own commit, and affected feature specs are updated before work continues.
Within v1 only additive changes are allowed (see Compatibility).

### Verification

• daemon: unit tests for request validation and access rules; integration tests over the real

socket for every RPC and error reason.

• monitor: tests against a fake server generated from the same .proto.

• Contract test in CI: monitor's client against the real daemon (start session, stream events,

error reasons, SLOW_CONSUMER resume).


<!-- page 43 -->

### Changelog

|Version|Date|Change (mark breaking changes "(breaking)")|Approved by|
|---|---|---|---|
|v1|2026-12-09|Initial|Project owner|
|v1|2026-12-09|Before any implementation:`.proto` written; start time as`/proc` clock ticks;<br>socket override; daemon process interface; ownership rule; vendored<br>`google/rpc`|Project owner|
|v1|2026-12-09|`existing_at_attach` on`ProcessCreated` and`ProcessExec` (additive);<br>`types` filter is OR; alert recovery after reconnect|Project owner|
|v1|2026-12-09|Clarified: one record per process at attach, string escaping, alert recovery<br>cursor|Project owner|
|v1|2026-12-09|Clarified:`existing_at_attach` means a`/proc` snapshot;`SLOW_CONSUMER`<br>recovery per stream|Project owner|
|v1|2026-12-09|For the dashboard:`ListProcesses`; per-severity alert counts;<br>`boot_time_unix_ns`; `include_descendants`; filter-field scope; frozen<br>`live_process_count` after stop; WATCH`command_line` (all additive)|Project owner|
|v1|2026-12-09|Clarified: snapshot time is the walk's read time; alert recovery starts at 0 for<br>sessions without a seen alert|Project owner|
|v1|2026-12-09|`ProcessInfo.first_seq` as the`ListProcesses` sort and page key<br>(additive); wall-time formula for`start_time_ticks`|Project owner|


<!-- page 44 -->

## Source reference — docs/modules/daemon.md

## Module: daemon

**Audience:** Agent implementing daemon; project owner

**Owner:** Project owner (human)

**Implementation responsibility:** Agent assigned to daemon

**Change responsibility:** Module agent may change internals within feature scope; external changes via contract protocol; project owner approves spec
changes

**Status:** confirmed **Last updated:** 2026-12-09

### Role in the project

The privileged half of agent-trace (agent-traced). It turns kernel activity of traced process trees into recorded, rule-checked
sessions and serves them to clients through CON-daemon-api. System context: [architecture.md](../architecture.md). Product
behavior: [product.md](../product.md). Requirements: [requirements.md](../requirements.md) (all rows with Module daemon or
both).

### Responsibilities

• Load and attach the eBPF probes; keep the kernel session membership map.

• Start, track, and end sessions; identify processes by PID + start time.

• Decode kernel events, enrich them (paths, DNS names), mask argv, and attribute them to sessions.

• Count and record event loss per session.

• Evaluate alert rules on each event.

• Own the SQLite database (only writer); apply retention.

• Serve CON-daemon-api on the Unix socket, enforcing per-caller UID access.

### Non-goals

• Any user interface, terminal output for users, or desktop notifications (monitor).

• Starting the traced command for run (monitor starts it; the daemon only registers its PID).

• Detaching itself: agent-traced runs in the foreground; agent-trace daemon start detaches it.

### Interfaces

• Provides: [CON-daemon-api](../contracts/daemon-api.md)

• Consumes: none

• Internal: the kernel ABI header shared by eBPF programs and user space (below).

### Technology stack

### Kernel collection (eBPF C)

|Item|Choice|Reason|
|---|---|---|
|Instrumentation|eBPF in C, CO-RE, libbpf|Portable across BTF kernels without per-kernel builds|
|Hook types|Tracepoints first (`sched`, `syscalls`, `sock`); fentry/fexit only<br>where no tracepoint gives the data|Tracepoints are a stable kernel ABI; syscall enter/exit gives<br>requested size and actual result|
|Kernel→ user transport|BPF ring buffer|Ordered, memory-efficient; reservation failures are countable<br>as loss|
|Build|`clang -target bpf`; `vmlinux.h` and skeleton headers<br>generated by`bpftool`, driven by`daemon/Makefile`|Skeletons give type-safe loading from C++|
|Delivery|Compiled into`agent-traced` through the skeleton|No separate files to ship|


<!-- page 45 -->

### User space (C++)

|Item|Choice|Reason|
|---|---|---|
|Language|C++23 (compiler versions in the README); errors as<br>`std::expected`, no exceptions|Failure paths visible in signatures; same model as Rust`Result`|
|Storage|SQLite (WAL mode)|Single writer, embedded, no server|
|Config and rules|TOML via toml++ (header-only, exceptions disabled)|Simple format; matches the no-exceptions rule|
|API code|Generated from`proto/` at build time with`protoc` +<br>`grpc_cpp_plugin` (Makefile pattern rules)|Always matches the contract|
|Build|GNU Make (`daemon/Makefile`, modeled on libbpf-bootstrap):<br>libraries found with`pkg-config`; Ubuntu 24.04 packages for<br>gRPC, protobuf, SQLite, toml++, GoogleTest; libbpf and bpftool as<br>git submodules in`external/`, each built with its own Makefile<br>(libbpf with`BUILD_STATIC_ONLY=1`, statically linked); header<br>dependencies tracked with`-MMD -MP`;<br>`compile_commands.json` for clang-tidy generated with`bear`|A build the owner can read and review line by line; libbpf version<br>pinned|
|Delivery|`agent-traced` executable in GitHub Releases||

### Directory layout

daemon/
III Makefile
III external/            # third-party code: libbpf and bpftool (git submodules)
III lib/                 # owner-written libraries, each a static library with unit tests
I   III kernel_abi/      # kernel_events.h: event structs shared with src/bpf (C, no C++)
I   III session/         # session registry, process table, lifecycle, attach discovery, open files
I   III enrich/          # path resolution, DNS parsing and address→name map, argv masking
I   III rules/           # rule file loading, glob matching, evaluation
I   III store/           # SQLite schema, migrations, batched writer, queries, retention
I   III config/          # config.toml loading
I   III common/          # Error type, logging, RAII helpers
III src/
I   III bpf/             # *.bpf.c programs
I   III probes/          # skeleton loading, attach, ring buffer polling, map access; built as a
I   I                    # static library linked by main and by tests/privileged
I   III api/             # gRPC service, peer credentials, stream buffers
I   III main.cpp         # startup, signal handling, PID file, shutdown
III tests/
III unit/            # GoogleTest, unprivileged
III privileged/      # load probes, run workloads, assert events (root)
III workloads/       # small programs/scripts that generate known activity

### Runtime files

• Socket, PID file, log file, options, exit codes: CON-daemon-api, "Daemon process interface"

• Database: /var/lib/agent-trace/agent-trace.db (mode 0600, root)

• Config: /etc/agent-trace/config.toml (retention_days, masking patterns, enable flag)

• Rules: /etc/agent-trace/rules.toml; default copy in packaging/rules.toml

• Logs: stderr with levels (journald under systemd)

### Internal architecture

### Data flow and threads

```text
flowchart LR
  rb["ring buffer"] --> poll["poll thread<br/>decode · attribute · enrich<br/>mask · rules · assign seq"]
  maps["kernel maps<br/>(io aggregates, drops)"] -->|"every 2 s"| poll
  poll -->|queue| writer["writer thread<br/>batched SQLite tx"]
  writer -->|"after commit"| pub["publisher<br/>stream buffers"]
  api["gRPC server<br/>(thread pool)"] --> writer
  pub --> api
```

• One **poll thread** owns all session state (no locks on the hot path). API requests that change

sessions (StartSession, StopSession) are posted to it and answered when applied.

• One **writer thread** commits in batches (every 100 ms or 1 000 events, whichever first). The

queue to it is bounded; when it is full the poll thread waits, so user space never drops events (the ring buffer then fills and the
kernel side counts loss).

• Events are published to streams **only after commit**, so StreamEvents can switch from


<!-- page 46 -->

stored to live events at a seq boundary without gaps or duplicates.

• Startup: sessions still ACTIVE in the database (left by a crash) are set to INTERRUPTED and

incomplete before the API opens.

• Shutdown (SIGTERM/SIGINT): detach probes, mark active sessions INTERRUPTED, flush, remove the

PID file and socket.

### Kernel side

Maps:

|Map|Type|Key → value|Purpose|
|---|---|---|---|
|`members`|hash|tgid→ session_id|Membership; copied to the child in`sched_process_fork`|
|`pending`|hash|tid→ syscall args|Pair syscall enter with exit|
|`file_io`|hash|(tgid, fd)→ read/write aggregates|REQ-FILE-2; only regular files are inserted (checked at<br>open)|
|`udp_flows`|hash|(tgid, peer)→ counters|REQ-NET-2|
|`tcp_socks`|hash|sock pointer→ (session, tgid)|Attribute TCP close and byte counts|
|`drops`|per-CPU hash|session_id→ dropped count|REQ-STORE-4; incremented from the first ring-buffer use,<br>for every lost event as defined in the contract ("Loss")|
|`events`|ring buffer (16 MB)|—|Event transport|

Planned hooks (adjust during implementation if a hook does not give the data; record why in the report):

|Event|Hook|
|---|---|
|Process create / exec / exit|tracepoints`sched_process_fork`, `sched_process_exec`,<br>`sched_process_exit`|
|File open path and result|fentry`security_file_open` with`bpf_d_path` for the absolute path; syscall<br>`openat`/`openat2` exit for the result (failed opens: path from the syscall argument,<br>resolved in user space against the process cwd, best-effort)|
|Read / write aggregates|syscall enter/exit of`read`, `write`, `pread64`, `pwrite64`, `readv`, `writev`|
|Close|syscall`close` and`close_range` (emit the final`file_io` aggregate)|
|Descriptor lifecycle (Open Files state, no events of their own)|syscall exits of`dup`, `dup2`, `dup3`, `fcntl(F_DUPFD*)` add the new fd with the same<br>path; a fork child inherits the parent's open regular files; successful`execve` drops<br>`O_CLOEXEC` fds;`sched_process_exit` drops all fds of the process (final`file_io`<br>aggregates are emitted for regular files)|
|Create / unlink / rename / truncate|syscall enter/exit of`openat(O_CREAT)`, `mkdir`, `unlinkat`, `renameat2`,<br>`truncate`, `ftruncate`|
|TCP|syscall`connect`/`accept4` exits; tracepoint`sock:inet_sock_set_state` for<br>close with byte counters from`tcp_sock`|
|UDP and DNS|syscall enter/exit of`sendto`, `sendmsg`, `recvfrom`, `recvmsg`; port 53 payloads<br>copied for DNS parsing|
|Unix socket connect|syscall`connect` with`AF_UNIX`|

Kernel ABI (lib/kernel_abi/kernel_events.h): every event starts with a common header {type, tgid, tid,
process_start_time_ns, time_ns, session_id}. Strings are fixed-size with a truncation flag: paths 1 024 B, argv 2 048
B total, DNS payload 512 B. process_start_time_ns is the task's start_boottime; the API's start_time_ticks is this
value divided by 1e9 / sysconf(_SC_CLK_TCK), which equals /proc/<pid>/stat field 22. The kernel session_id is a
u32 index; user space maps it to the session's UUID. This header is internal; changing it needs no contract change, only matching
BPF and decoder changes in one feature.

### User space components

• **session:** session registry and lifecycle (ACTIVE → ENDED | STOPPED | INTERRUPTED),

process table keyed by (pid, start_time), live-process count for session end, Open Files state.

• **Attach discovery (watch --pid):** insert the target into members first, then walk

/proc/<pid>/task/*/children top-down, inserting each child before reading its children. A child forked after its parent was
inserted is covered by the fork hook, so no descendant is missed. For each inserted process not yet in the session's process table,
emit a snapshot (existing_at_attach = true, event time = read time): ProcessCreated (parent from
/proc/<pid>/stat) and, unless an observed exec of that process is already recorded, ProcessExec (exe, masked cmdline,
cwd from /proc), and read its open files from /proc/<pid>/fd. The process table, keyed by (pid, start_time), deduplicates only
ProcessCreated: a fork-hook event for a process already snapshotted is dropped, and the walk skips processes the hook


<!-- page 47 -->

already recorded. Observed exec and exit events are never dropped. Tests: a workload that forks continuously during attach yields
one ProcessCreated per process; a child that forks and then execs several times during attach has every exec after its
registration recorded as an observed event. Tests and REQ-PROC-1 count observed events only.

• **enrich:** absolute paths; DNS message parsing; per-session address → name map used to set

domain (flagged best-effort) on TCP/UDP events; argv masking (REQ-STORE-3) with built-in default patterns, extended or
disabled by config.toml.

• **rules:** load and validate rules.toml at start (error with file, line, reason); glob

matching with *, **, ?, leading ~ (session owner's home); evaluate every event.

• **store:** schema below, migrations by schema_version, batched writes, paged queries,

retention at start and every 24 h.

• **api:** gRPC service per the contract (sync API on gRPC's own thread pool); caller UID from

SO_PEERCRED, ownership as defined in the contract; per-stream buffer up to the contract's stream limit, then SLOW_CONSUMER.

### Storage schema (outline)

```text
schema_version(version)
sessions(id PK, kind, status, owner_uid, root_pid, root_start_time, command_line,
         started_at, ended_at, event_count, alert_count, critical_alert_count,
         warn_alert_count, lost_count, incomplete, live_process_count)
processes(session_id, pid, start_time, parent_pid, parent_start_time, exe, argv, cwd,
          existing_at_attach, first_seq, first_seen, exited, exit_code, signal, exited_at,
          PK(session_id, pid, start_time))   -- serves ListProcesses
events(session_id, seq, time_ns, pid, start_time, tid, type, path, domain, payload BLOB,
       PK(session_id, seq)) WITHOUT ROWID;  index (session_id, type)
alerts(session_id, event_seq, rule_id, severity, time_ns)
```

payload is the protobuf encoding of the API Event.body, so reads need no conversion. Loss is stored as Loss events. Session
IDs are UUIDv7 strings (time-ordered).

### Code conventions

Defined once in the harness: [daemon/CLAUDE.md](../../daemon/CLAUDE.md).

### Testing requirements

• **Unit (unprivileged, make test-daemon):** glob matching and rule evaluation, rule-file

errors, masking patterns, DNS parsing, session lifecycle and end detection, PID-reuse identity, attach ordering logic (with a fake
/proc), store queries, paging, retention, access checks.

• **Privileged (sudo make test-privileged):** for each REQ-PROC/FILE/NET row, a workload in

tests/workloads/ and a test asserting the recorded events; re-parenting (REQ-SESS-3); attach to an existing tree
(REQ-SESS-2); induced overload with exact loss count (NFR-LOSS-2).

• **API:** every RPC and every error reason over the real socket, including non-owner access.

• **Benchmarks (tests/bench, run before release):** NFR-PERF-1/2/3, NFR-MEM-1, NFR-LOSS-1,

NFR-STOR-1.

### Harness

• Execution rules: [daemon/CLAUDE.md](../../daemon/CLAUDE.md) (shared rules: [CLAUDE.md](../../CLAUDE.md))


<!-- page 48 -->

## Source reference — docs/modules/monitor.md

## Module: monitor

**Audience:** Agent implementing monitor; project owner

**Owner:** Project owner (human)

**Implementation responsibility:** Agent assigned to monitor

**Change responsibility:** Module agent may change internals within feature scope; external changes via contract protocol; project owner approves spec
changes

**Status:** confirmed **Last updated:** 2026-12-09

### Role in the project

The user-facing half of agent-trace: the agent-trace executable with every user command, the local web dashboard, and the
published web demo. It talks to the daemon only through CON-daemon-api and needs no knowledge of how the daemon is built.
System context: [architecture.md](../architecture.md). Product behavior: [product.md](../product.md). Requirements:
[requirements.md](../requirements.md) (all rows with Module monitor or both).

### Responsibilities

• CLI: run -- <command>, watch --pid <PID> [--follow], stop <session-id>,

monitor [--port <port>], daemon start|stop|status.

• run: start the command in a paused child, register its PID through the API, then let it

exec; refuse to run it if registration fails; return the command's exit code.

• daemon start|stop|status: per the contract's "Daemon process interface". agent-traced is

looked up next to the agent-trace executable, then in /usr/local/bin, then /usr/bin; it is started in a new session
(setsid) and polled with GetDaemonStatus for up to 10 s.

• monitor: run the local web server and open the dashboard.

• Desktop notifications for critical alerts received from StreamAlerts; after a reconnect,

missed alerts are recovered as the contract describes, without notifying twice.

• Dashboard SPA with two data sources: live (local server) and sample (web demo).

### Non-goals

• Collecting events, evaluating rules, masking, or storing data (daemon, behind CON-daemon-api).

• Connecting the published web demo to any daemon.

### Interfaces

• Provides: none

• Consumes: [CON-daemon-api](../contracts/daemon-api.md)

• Internal: the HTTP JSON/SSE API between server/ and dashboard/ (below).


<!-- page 49 -->

### Technology stack

|Item|Choice|Reason|
|---|---|---|
|Language|Rust (stable, edition 2024)|Owner's choice (architecture)|
|CLI|`clap`|De facto standard; derives help and validation from types|
|Async runtime and API client|`tokio`, `tonic`, `prost`; code generated from`proto/` at<br>build time; Unix-socket connector via`hyper-util` and<br>`tower`; `ErrorInfo` decoded with`tonic-types`|Always matches the contract|
|Process control|`std::process::Command` only: the`run` pause is a<br>self-executed helper (below);`pre_exec` only for the<br>daemon's`setsid`; `nix` for pipes and signals|No raw`fork` inside the multi-threaded tokio runtime;<br>`spawn()` returns only after the child's`exec`, so a child<br>cannot wait inside`pre_exec`|
|Local web server|`axum` on 127.0.0.1 with Host and Origin checks; SPA assets<br>embedded with`rust-embed`|Single executable; blocks DNS rebinding and cross-site<br>requests|
|Dashboard|Dioxus web (WASM SPA)|Same code serves the local dashboard and the static web<br>demo|
|Notifications|`notify-rust` (freedesktop D-Bus)|Standard Linux desktop notifications|
|Build|cargo workspace with<br>`CARGO_TARGET_DIR=build/monitor/target`; `make`<br>`monitor` copies the binary to<br>`build/monitor/agent-trace`; SPA built with`dx`<br>(dioxus-cli) before the`cli` crate embeds it|`monitor` works from a single executable|
|Approved crates|The crates named in this table plus`serde`, `serde_json`,<br>`thiserror`, `anyhow`, `shlex`, `webbrowser`; exact versions<br>pinned in FEAT-002|Anything else needs the owner's approval|
|Delivery|`agent-trace` executable in GitHub Releases; demo build<br>on GitHub Pages||

### Directory layout

monitor/
III Cargo.toml          # workspace
III daemon-client/      # tonic code generation, typed client, error-reason mapping
III cli/                # `agent-trace` binary: commands, run handshake, daemon launcher, notifications
III server/             # axum server used by `agent-trace monitor`
III dashboard/          # Dioxus SPA: pages, components, data sources
I   III sample/         # recorded, sanitized sample sessions (JSON) for the demo
III api-types/          # serde types of the internal HTTP API, shared by server and dashboard
III xtask/              # developer-only tasks: export-sample, check-sample (not shipped)

The directory holds the entire Rust client, not only the monitor subcommand.

### Internal architecture

### run handshake

Resolve the command in PATH; not found → 127, not executable → 126, without contacting the

daemon. Check GetDaemonStatus (unreachable or api_version ≠ "v1" → 125). Open StreamAlerts(CRITICAL) now,
before any session exists, so no alert of the new session can be missed; keep alerts whose session_id is the session returned
in step 3. watch does the same before its StartSession.

Spawn a helper: agent-trace re-executes itself (std::env::current_exe()) with the hidden

subcommand __run-helper -- <command> [args], with two pipes:

• go pipe: the parent keeps the write end (close-on-exec); the helper inherits the read end;

• err pipe: the parent keeps the read end (close-on-exec); the helper inherits the write end.

Only the two helper ends are created without close-on-exec; their fd numbers are passed in
AGENT_TRACE_RUN_FDS=<go_read>,<err_write>, so no pre_exec is needed. Right after spawn() the parent closes its
copies of the helper ends. The helper inherits stdin, stdout, stderr, and the terminal's foreground process group, and blocks reading
the go pipe. spawn() returns as soon as the helper has started.

Read the helper's start time from /proc/<pid>/stat field 22 and call

StartSession(RUN, pid, ticks, command_line); command_line is the argv shell-quoted (shlex).

On success write a go byte; the helper closes the go read end, sets close-on-exec on the err

write end, removes AGENT_TRACE_RUN_FDS from its environment, and execs the command, which keeps the helper's PID and
start time, so the registration stays valid and the command's exec is the session's first process event. If exec fails, the helper


<!-- page 50 -->

writes the errno to the err pipe and exits 126/127; the parent reports it and calls StopSession. On failure write a stop byte (or
close the pipe); the helper exits without executing; print the reason and exit 125. With joined_existing, print that the command
joined that session.

While waiting, ignore SIGINT and SIGQUIT (the terminal already delivers them to the child) and

forward SIGTERM and SIGHUP. Print the summary (if GetSession fails, warn; the exit code is unchanged) and exit with the
child's code (128 + signal if killed).

### CLI output and exit codes

All agent-trace messages go to stderr with the prefix agent-trace: ; errors use agent-trace: error: . Only watch
--follow writes to stdout (line format: FEAT-014).

At start of run and watch:

```text
agent-trace: session <id> started (dashboard: http://127.0.0.1:8730/#/sessions/<id>, run 'agent-trace monitor')
```

At the end:

```text
agent-trace: session <id> <ended|stopped|interrupted>: <N> events, <A> alerts (<C> critical), loss: <none|N events,
 incomplete>
agent-trace: <K> processes still running; stop with 'agent-trace stop <id>'   (run only, if K > 0)
```

|Command|0|Other exit codes|
|---|---|---|
|`run`|—|the command's code; 128 + signal; 125 agent-trace error (incl. usage); 126;<br>127 (REQ-CLI-3)|
|`watch`|session ended or Ctrl-C|1 error after start; 2 usage; 125 session not started|
|`stop`|stopped (or already ended)|1 error; 2 usage|
|`daemon start`|ready|1 not root, already running, daemon exited, or not ready in 10 s|
|`daemon stop`|stopped|1 not root or failed; 3 not running|
|`daemon status`|running|3 not running|
|`monitor`|Ctrl-C|1 port busy or daemon unreachable; 2 usage|

Error reasons (contract) → message after agent-trace: error: :

|Reason|Message|Col3|
|---|---|---|
|`NOT_OWNER`|`<process <pid>\|session <id>> belongs to another user`|
|`PROCESS_NOT_FOUND`|`no process with PID <pid>`||
|`PROCESS_IDENTITY_MISMATCH`|`PID <pid> now belongs to a different`<br>`process`||
|`PROCESS_IN_SESSION`|`process <pid> is already traced in session`<br>`<id>`||
|`SESSION_NOT_FOUND`|`no session <id>`||
|`TRACING_UNAVAILABLE`, unreachable socket|`daemon is not running or cannot trace;`<br>`start it with 'sudo agent-trace daemon`<br>`start'`||
|`SLOW_CONSUMER`|not shown:`StreamEvents` reconnects from the last<br>received`seq`; `StreamAlerts` reconnects and recovers<br>missed alerts per session as the contract describes,<br>without notifying twice||
|`INVALID_ARGUMENT`, unknown|`unexpected daemon error: <status message>`||

### Internal HTTP API (server ↔ dashboard)

JSON mirrors the contract's messages (api-types). Errors are {reason, message} with an HTTP status mapped from the
gRPC code; when the daemon cannot be reached the server answers 503 with reason DAEMON_UNAVAILABLE.

|Method and path|Contract RPC|
|---|---|
|`GET /api/status`|`GetDaemonStatus`|
|`GET /api/sessions?status=&page_token=`|`ListSessions`|
|`GET /api/sessions/{id}`|`GetSession`|
|`POST /api/sessions/{id}/stop`|`StopSession`|
|`GET /api/sessions/{id}/events?after_seq=&types=&pid=&descendants=&path=&domain=&aler`<br>`ts_only=`|`ListEvents`|


<!-- page 51 -->

|Method and path|Contract RPC|
|---|---|
|`GET /api/sessions/{id}/events/stream?after_seq=…` (SSE; event`id` =`seq`, resumable with<br>`Last-Event-ID`)|`StreamEvents`|
|`GET /api/sessions/{id}/processes?page_token=`|`ListProcesses`|
|`GET /api/sessions/{id}/open-files`|`ListOpenFiles`|

Security: bind 127.0.0.1 only; reject a Host other than localhost/127.0.0.1 with the server's port (NFR-PRIV-2); POST
requires an Origin matching the server.

### Dashboard

• A DataSource trait with LiveSource (HTTP + EventSource) and SampleSource (embedded JSON

from dashboard/sample/), chosen at build time by a cargo feature (demo).

• Pages: session list (REQ-DASH-1); session detail with timeline, filters, Open Files, alert

highlights, and loss marker (REQ-DASH-2..5). Wireframes: Figma file https://www.figma.com/design/vwLQtAPBhMDllUsUNzeBFz
(frames 1.1–6.2, mapped to REQ IDs).

• Data policies:

• filter fields combine with AND as in the contract; an empty result explains why (e.g. no

event has both a path and a domain);

• Open Files is re-read with ListOpenFiles when a file open/close or a process exit arrives;

• the header of an active session updates from the event stream at once and is reconciled

with GetSession every 5 s;

• filtered timelines show "N loaded", not a total count;

• the process tree comes from ListProcesses; start times use the contract's wall-time formula

(boot_time_unix_ns and the local sysconf(_SC_CLK_TCK)).

• the Processes tab updates from process events in the stream at once and is reconciled with

ListProcesses on reconnect and every 5 s;

• the session list re-reads ListSessions every 5 s while it is open;

• filter state is kept in the URL (/#/sessions/<id>?process=&descendants=&path=&domain=&types=&alerts_only=),

so reload and shared links keep it;

• alert counts show critical, warn, and "info/other" = alert_count − critical − warn;

• themes (REQ-DASH-6): CSS variables for light and dark, prefers-color-scheme on first visit,

the user's choice stored in localStorage.

• Demo: the Open Files tab shows the snapshot recorded with the sample, labeled with its

captured_at_unix_ns (stored in the fixture by xtask snapshot-open-files, not in the API).

### Web demo sample data

Record a scripted scenario as a dedicated demo user (home /home/demo) so no personal paths

appear.

While the scenario is still running, cargo xtask snapshot-open-files <session-id> saves the

ListOpenFiles result; after it ends, cargo xtask export-sample <session-id> writes the session, its events,
processes, and that snapshot as JSON fixtures.

cargo xtask check-sample fails on anything that looks like a secret, a non-demo user name or

home path, or a non-public address; CI runs it on every change to dashboard/sample/.

The owner reviews the fixtures before they are committed.


<!-- page 52 -->

### Code conventions

Defined once in the harness: [monitor/CLAUDE.md](../../monitor/CLAUDE.md).

### Testing requirements

• **Unit:** argument parsing, exit-code mapping, gRPC error-reason mapping, summary and message

formatting, API JSON round-trips.

• **With a fake daemon:** a tonic server generated from the same .proto, in daemon-client

behind a test-support cargo feature, listening on a temporary socket that tests pass through AGENT_TRACE_SOCKET. Cases:
run handshake success and failure (the command must not run on failure, REQ-CLI-4), watch end conditions, stop, daemon
status, notifications triggered by critical alerts (notification backend mocked).

• **Server:** every route, SSE resume with Last-Event-ID, Host and Origin rejection.

• **Dashboard:** components rendered with SampleSource (server-side render to string) for list,

timeline filters, Open Files, alert and loss markers.

• **Contract tests (CI, real daemon):** listed in the contract's Verification section.

### Harness

• Execution rules: [monitor/CLAUDE.md](../../monitor/CLAUDE.md) (shared rules: [CLAUDE.md](../../CLAUDE.md))


<!-- page 53 -->

## Source reference — docs/features/000-development-environment.md

## FEAT-000: Development environment

**Audience:** Project owner and facilitator (done together, not by an implementation agent)

**Owner:** Project owner (human)

**Implementation responsibility:** Project owner runs the root commands; the facilitator writes

the README section and runs the checks

**Change responsibility:** Project owner

**Status:** see the backlog row in architecture.md **Last updated:** 2026-12-09

• **Branch:** feature/000-development-environment

• **Module:** none (repository level)

• **Implements:** prerequisite of REQ-BUILD-1 (the README's package install command)

### Goal

Every tool and library the daemon and monitor features use is installed on the owner's machine, listed with its version in the
README, and checked to work, so implementation agents never have to install or guess anything.

### Scope

• **Decide** the open tool questions in architecture.md: C/C++ compiler and clang versions

(Ubuntu 24.04 packages unless a feature needs newer), Rust toolchain, dx version, and the major versions of the approved crates
in docs/modules/monitor.md.

• **Install** (owner, with sudo), at least:

• daemon: make, g++, clang, llvm, clang-format, clang-tidy, bear, pkg-config,

libelf-dev, zlib1g-dev, libcap-dev (bpftool build), libgrpc++-dev, protobuf-compiler-grpc, libprotobuf-dev,
protobuf-compiler, libsqlite3-dev, libtomlplusplus-dev (or vendoring decided here if the package is unsuitable),
libgtest-dev;

• monitor: Rust stable via rustup, target wasm32-unknown-unknown, dioxus-cli with

cargo install --locked at the chosen version.

• **README "Development environment" section:** supported platform, the single apt command, the

Rust and dx install commands, and a version table.

• **Checks** (no root needed), with their output summarized in the report:

• every tool in the version table prints the expected version;

• pkg-config --exists grpc++ protobuf sqlite3 gtest_main succeeds;

• /sys/kernel/btf/vmlinux exists;

• `protoc -I proto --descriptor_set_out=/dev/null proto/agenttrace/v1/daemon.proto

proto/google/rpc/status.proto proto/google/rpc/error_details.proto` succeeds.

### Non-scope

• Any build files, code, CI, or submodules (FEAT-001 and FEAT-002).

### Allowed modification paths (Scope Lock)

• README.md ("Development environment" section only)

• Docs to sync: docs/architecture.md (close the tool-version open question, decision log);

docs/modules/monitor.md (crate versions); the report docs/reports/000-development-environment.md


<!-- page 54 -->

• If protoc rejects the schema, the facilitator fixes proto/ through the contract's change

protocol before this feature is done.

### Dependencies

• Contracts: CON-daemon-api (schema check only).

• Features: none.

### Acceptance criteria

• [ ] All checks above pass on the owner's machine.

• [ ] The README section lists every tool and package with its version, and its apt command

installs everything the daemon needs on a fresh Ubuntu 24.04.

• [ ] architecture.md has no open question about tool versions.


<!-- page 55 -->

## Source reference — docs/features/001-daemon-build-skeleton.md

## FEAT-001: Daemon build skeleton

**Audience:** Agent implementing this feature; project owner (reviewer)

**Owner:** Project owner (human)

**Implementation responsibility:** Agent assigned to daemon

**Change responsibility:** Project owner approves scope changes

**Status:** see the backlog row in architecture.md **Last updated:** 2026-12-09

• **Branch:** feature/001-daemon-build-skeleton

• **Module:** daemon (spec: [modules/daemon.md](../modules/daemon.md), harness: daemon/CLAUDE.md)

• **Implements:** REQ-BUILD-1, daemon part only (completed by FEAT-002; do not change its status)

### Goal

A fresh clone builds and tests the daemon with one documented make command: a minimal agent-traced loads and attaches
one eBPF program, and the unit-test, privileged-test, format, lint, and CI paths all work. Every later daemon feature only adds code
to this skeleton.

### Prerequisites

• FEAT-000 is done: every tool and package this feature uses is installed, and the README's

"Development environment" section lists them with versions. If something is missing, stop and report it.

### Scope

• **Submodules** (new dependencies, approved by this spec): daemon/external/libbpf and

daemon/external/bpftool, each pinned to its latest release tag (record the tags in the report). bpftool brings its own libbpf as
a nested submodule and builds against it, as in libbpf-bootstrap; our code links only daemon/external/libbpf.

• **daemon/Makefile** (modeled on libbpf-bootstrap), all output under build/daemon/:

• builds libbpf (BUILD_STATIC_ONLY=1) and bpftool with $(MAKE) --silent -C …, with our flag

variables cleared on the command line;

• generates vmlinux.h with bpftool from /sys/kernel/btf/vmlinux;

• compiles src/bpf/*.bpf.c with clang -target bpf -Wall and generates skeleton headers;

• compiles our C++23 code with -Wall -Wextra -Werror -pedantic, external and generated headers

via -isystem, dependencies via -MMD -MP; lib/common and src/probes are static libraries;

• targets: all, test (build and run unit tests), build-tests (also builds privileged

tests), test-privileged, fmt, fmt-check, lint, compile-db, clean.

• test-privileged only runs binaries built by build-tests and builds nothing, so sudo

never creates root-owned files; if they are missing or older than their sources, it fails with "run 'make build-tests' first".

• compile-db writes build/daemon/compile_commands.json with bear; lint depends on it and

runs clang-tidy -p build/daemon on our sources only.

• **Minimal program:** src/bpf/exec_count.bpf.c counts sched_process_exec events per TGID in a

hash map. agent-traced (src/main.cpp) loads and attaches it through src/probes, logs agent-traced: info:
probes attached, and exits 0 on SIGINT or SIGTERM.

• --version prints agent-traced <version> and exits 0 without root. The version is

git describe --tags --always --dirty at build time (fallback 0.0.0-dev), injected by the Makefile.

• Any other argument: usage message, exit 2. Load or attach failure (including not running as


<!-- page 56 -->

root): agent-traced: error: <message>, exit 1. This matches the contract's "Daemon process interface"; --socket, the
PID file, and the socket come with FEAT-005.

• **lib/common:**

• Error: an error category enum (at least io, invalid_argument, bpf, internal), the

errno value (0 if none), and a context message; Error::from_errno(int, std::string); to_string() gives
"<context>: <strerror(errno)>" or "<context>".

• Expected<T> = std::expected<T, Error>.

• Logging: log_info, log_warn, log_error write agent-traced: <level>: <message> lines to

stderr.

• **Tests** (GoogleTest from apt via pkg-config gtest_main):

• unit tests in tests/unit/ for lib/common;

• a privileged test in tests/privileged/ that loads the skeleton through src/probes, runs

/bin/true as a child, and asserts the child's TGID has an exec count of exactly 1.

• **Tool config:** daemon/.clang-format (BasedOnStyle: Google, ColumnLimit: 100);

daemon/.clang-tidy with bugprone-*, performance-*, modernize-*, readability-*, minus
modernize-use-trailing-return-type, readability-magic-numbers, readability-identifier-length;
warnings as errors; header filter limited to lib/ and src/.

• **Top-level Makefile:** targets daemon, test (= test-daemon until FEAT-002),

test-daemon, build-tests, test-privileged, fmt-daemon, fmt-check-daemon, lint-daemon, clean; make alone
builds the daemon.

• **README.md:** a "Build" section after "Development environment": submodule init,

make, make test, make build-tests, sudo make test-privileged.

• **CI:** .github/workflows/ci.yml on ubuntu-24.04: checkout with submodules, the README's

apt command, make, make test, make fmt-check-daemon, make lint-daemon, make build-tests, sudo make
test-privileged.

• .gitignore: build/.

### Non-scope

• Any real event collection, sessions, SQLite, gRPC, proto/ code generation, rules, or

configuration.

• The monitor module, release jobs, packaging, and installation.

• README sections other than "Build".

### Allowed modification paths (Scope Lock)

• daemon/** (including adding the two submodules under daemon/external/)

• .gitmodules, .gitignore, Makefile, .github/workflows/ci.yml, the "Build" section of

```text
README.md
```

• Docs to sync: docs/modules/daemon.md if the directory layout or build description changes;

the report docs/reports/001-daemon-build-skeleton.md

### Dependencies

• Contracts: none (the process-interface rules above are taken from CON-daemon-api).

• Features: FEAT-000.

### Acceptance criteria

• [ ] On a fresh clone with the README's packages installed: `git submodule update --init


<!-- page 57 -->

--recursive and make produce build/daemon/agent-traced` with no compiler warnings.

• [ ] make test passes and runs the lib/common tests.

• [ ] make build-tests builds the privileged test; the owner's sudo make test-privileged

passes; after it, find build -user root prints nothing.

• [ ] sudo build/daemon/agent-traced logs probes attached and exits 0 on Ctrl-C; as a normal

user it exits 1 with an error line; build/daemon/agent-traced --version works as a normal user.

• [ ] Touching a header rebuilds only the objects that include it; a second make with no

changes rebuilds nothing.

• [ ] Our code is compiled with -pedantic -Werror; external and generated headers are included

only with -isystem; libbpf and bpftool build with their own flags.

• [ ] All build outputs, including vmlinux.h and skeletons, are under build/ and ignored by git.

• [ ] make fmt-check-daemon and make lint-daemon pass.

• [ ] The CI workflow runs exactly the README commands. Its first run is checked by the owner once

a GitHub remote exists; until then this criterion is reviewed by reading the workflow.

### Testing requirements

• Unit: Error construction and to_string() with and without errno; Expected success and

error paths.

• Privileged: the exec count test above, built by make build-tests, run by the owner. State in

the report that you did not run it.

• Must pass before review: make test, make build-tests, make fmt-check-daemon,

make lint-daemon.


<!-- page 58 -->

## Source reference — docs/templates/report.md

<!-- Write this document in English, regardless of conversation language. Delete sections that do not apply. -->

## Implementation report: FEAT-<NNN> <title>

**Audience:** Project owner (reviewer)

**Owner:** Implementing agent (author); project owner (approval)

**Implementation responsibility:** <agent/module>

**Change responsibility:** Implementing agent updates until approval

**Status:** in review | approved | changes requested **Last updated:** YYYY-MM-DD

• **Branch:** feature/<NNN>-<slug>

• **Requirements addressed:** REQ-<...>

### Summary

<What now works, in 2–3 sentences.>

### Existing code analyzed

<What already existed in the module, and what this change extends rather than rewrites.>

### Changed files

File
Change

### Important logic

<Explain the key algorithm/flow in plain terms so the reviewer understands the code.>

### Design decisions

• <Decision made within scope> because <reason>

### Test results

• Command: <command> → <passed>/<total>

• Tests added: <list>

• Tests changed (approved contract/requirement change, or user-approved test fix, with reason): <list or none>

### Docs updated

• <requirements status/test links, module spec sections>

### Deviations from spec or harness

• <None / what and why>

### Unresolved issues and suggestions

• <Open risks, follow-ups, refactoring suggestions not applied>
