# agent-trace

Local observability for a command and its child processes on Linux. Run a
command (for example an AI coding agent) under `agent-trace run`, and see in a
local dashboard which programs it started, which files they opened and read,
and which of those actions matched a risk rule. Events are collected with
eBPF by a root daemon (`agent-traced`), stored in SQLite, and shown by a local
web dashboard on `127.0.0.1` only.

This is an assignment prototype built from `PRD.md`. What works today and what
is missing is listed under [Implementation status](#implementation-status).

Related documents: `PRD.md` (the supplied PRD, converted from PDF; not
edited), `DECISION.md` (gaps, interpretations, user decisions and Claude's
assumptions), `docs/DEV_LOG.md` (every command run and its result),
`CLAUDE.md` (working rules for this assignment).

---

## 제출 파일과 공개 데모

- **메인 제출물:** 최종 검증 커밋의 소스 ZIP(`agent-trace-<커밋>-source.zip`). 저장소 전체 소스, 서브모듈 소스(libbpf v1.8.0, bpftool v7.8.1, bpftool 안의 libbpf v1.8.0), 문서(`README.md`, `PRD.md`, `DECISION.md`, `CLAUDE.md`, `docs/`)가 들어 있고, 기준 커밋은 ZIP 안의 `SOURCE-<커밋>.txt`에 있다.
- **공개 데모:** https://and-aaaa.github.io/agent-trace-demo/ — 브라우저만으로 보는 정적 대시보드다. 예시 데이터(검증 때 기록한 테스트 세션 5개)를 담았고 데몬에 연결되지 않는다. 별도 세션에서 만들어 배포했으며, 공개 저장소에는 빌드 결과물만 있다.
- **`agent-trace-deliverables/agent-trace-ec9ef7c-source.zip`은 데모 재빌드용이다.** 데모의 기준 커밋 `ec9ef7c`(`verified/final`) 소스이고, 데모 변경(`handoff/demo-7cef3b1.patch`)을 얹어 `handoff/rebuild-demo.sh`로 다시 만든다(같은 폴더의 `HANDOFF-demo.md`). 메인 제출물이 아니며, 메인 제출물보다 이전 시점이다(Open Files 수정·`stop` 검증·보존 기간 이전).

## 처음 실행하기

아래 명령은 모두 개발 PC(WSL 2 Ubuntu 24.04)에서 실제로 실행해 확인한 것이다.
`sudo`가 붙은 명령은 관리자 권한이 필요하다. 처음 한 번은 [Development environment](#development-environment)의 패키지 설치가 필요하다.

0. 새 PC 준비 (한 번만). [Development environment](#development-environment)의 apt 패키지를 설치한 뒤, 대시보드 빌드 도구를 일반 권한으로 설치하고 제출 ZIP을 푼다:
   ```sh
   curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y --default-toolchain 1.100.1
   source ~/.cargo/env
   rustup target add wasm32-unknown-unknown
   cargo install dioxus-cli --version 0.7.11 --locked   # dx 명령
   sudo apt-get install -y unzip
   unzip agent-trace-<커밋>-source.zip && cd agent-trace-<커밋>
   ```
   검증 범위: 이 도구들(Rust 1.100.1, wasm32 target, dx 0.7.11)은 개발 PC에 이미 설치된 상태에서 빌드를 확인했다. 새 PC에서 위 설치 명령 자체를 처음부터 실행해 보지는 않았다. ZIP은 개발 PC에서 Python `zipfile`로 풀어 빌드를 재현했고 `unzip` 명령으로는 확인하지 않았다. `make`가 대시보드를 빌드할 때 `dx`가 dx와 dioxus 버전이 맞지 않는다는 경고를 낼 수 있다(dx 0.7.11, dioxus 0.7.10). 이 조합에서 빌드는 성공했다.

1. 빌드 (일반 권한, 저장소 폴더에서):
   ```sh
   git submodule update --init --recursive
   make
   make build-tests
   ```
   소스 ZIP에서 시작했다면 서브모듈 소스가 이미 들어 있으므로 `git submodule update` 줄은 건너뛴다(`.git`이 없어 실행되지 않는다). 이때 `agent-traced --version`은 `0.0.0-dev`로 나오고, 기준 커밋은 `SOURCE-<커밋>.txt`에서 확인한다.
   끝에 오류 없이 프롬프트로 돌아오면 된다. 결과물은 `build/daemon/agent-traced`(수집 데몬)와 `build/monitor/agent-trace`(명령과 대시보드)다.

2. 수집 데몬 시작 (터미널 1, 관리자 권한). 기본 규칙을 저장소에서 바로 읽게 한다(`sudo install -D -m 0644 src/packaging/rules.toml /etc/agent-trace/rules.toml`로 설치했다면 `--rules` 없이 시작해도 그 파일을 읽는다):
   ```sh
   sudo build/daemon/agent-traced --rules src/packaging/rules.toml
   ```
   `9 rule(s) loaded`와 `probes attached; listening on /run/agent-trace/agent-trace.sock`가 보이면 준비된 것이다. 이 창은 켜 둔다. 끝낼 때는 Ctrl+C.

3. 대시보드 시작 (터미널 2, 일반 권한):
   ```sh
   build/monitor/agent-trace monitor
   ```
   `dashboard at http://127.0.0.1:8730/`가 나오면 브라우저에서 그 주소를 연다.

4. 명령 하나를 기록해 보기 (터미널 3, 일반 권한). 가짜 값만 들어 있는 테스트 파일을 만든다:
   ```sh
   mkdir -p /tmp/agent-trace-demo && cd /tmp/agent-trace-demo
   printf 'API_KEY=fake-value-for-agent-trace-demo\n' > .env
   ~/agent-trace/build/monitor/agent-trace run -- sh -c 'cat .env > /dev/null; /bin/true --token=fake-secret-value; exit 3'
   ```
   (`~/agent-trace`는 이 저장소 위치로 바꾼다.) 마지막 줄에 `ended: … events, 1 alerts (1 critical), loss: none`이 나오고, 종료 코드는 명령과 같은 3이다.

5. 브라우저에서 확인:
   - 세션 목록 맨 위에 방금 명령이 있고 Alerts 칸이 1이다. 누르면 상세 화면이 열린다.
   - **Alerts**에 빨간 카드 "Sensitive file read": 파일 `/tmp/agent-trace-demo/.env`, 프로그램 `/usr/bin/cat`, 읽은 바이트 수, 이유(규칙 `secret-dotenv`).
   - "Show event #N in the timeline"을 누르면 타임라인의 그 줄로 이동한다.
   - 타임라인의 `/bin/true` 줄에는 인자가 `--token=***`로 가려져 있다.
   - 데몬을 Ctrl+C로 끄고 2번으로 다시 켠 뒤 같은 주소를 새로고침해도 같은 기록이 보인다.

critical 경고가 생기면 데스크톱 알림(`notify-send`, 패키지 `libnotify-bin`)을 띄우려고 한다. `run`으로 시작한 세션은 `run`이 한 번만 알리고 `monitor`는 같은 경고를 다시 알리지 않는다. 알림을 띄울 수 없는 환경(WSL 포함)에서는 `warning: desktop notifications are unavailable (…)` 한 줄을 출력하고 그대로 계속한다. 이 경고는 정상이며 기록과 대시보드 경고에는 영향이 없다.

화면 위쪽 "What this record covers — and what it does not"에 이 빌드가 기록하지 않는 것(네트워크, 메모리 매핑으로 옮긴 파일 데이터 등)이 적혀 있다. **경고가 0건이라고 위험한 일이 없었다는 뜻은 아니다.** 규칙 파일 없이 데몬을 켜면 시작할 때 `risk alerts are disabled`가 출력되고 경고가 만들어지지 않는다.

## 이벤트 한 건이 화면에 뜨기까지

`cat .env` 한 번이 화면의 경고 카드가 되는 경로:

1. **커널에서 관측** — `cat`이 `.env`를 열면 eBPF 프로그램이 절대 경로·열기 모드·결과를 잡고, 읽을 때마다 그 열린 파일의 읽기 횟수·바이트를 센다. 닫을 때 합계를 낸다. (`src/daemon/src/bpf/process.bpf.c`)
2. **세션에 귀속** — 데몬이 이벤트를 `agent-trace run`이 등록한 세션의 프로세스와 연결하고 순번(seq)을 붙인다. (`src/daemon/lib/session/registry.cpp`)
3. **규칙 평가** — 저장 전에 모든 이벤트를 규칙과 비교한다. `.env`를 읽기 모드로 열었으므로 `secret-dotenv`가 맞고 경고가 이벤트에 붙는다. (`src/daemon/lib/rules/rules.cpp`, 규칙은 `src/packaging/rules.toml`)
4. **저장** — 이벤트와 경고를 SQLite(`/var/lib/agent-trace/agent-trace.db`)에 저장한다. 데몬을 다시 켜도 남는다. (`src/daemon/lib/store/store.cpp`)
5. **조회** — 대시보드 서버(`agent-trace monitor`)가 데몬의 Unix 소켓 API로 기록을 읽는다. 경고마다 같은 열린 파일의 읽기 합계를 찾아 "열기만 함(Sensitive file opened)"인지 "실제로 읽음(Sensitive file read)"인지 판정한다. (`src/monitor/server/src/evidence.rs`)
6. **표시** — 브라우저가 1초마다 새 기록을 가져와 경고 카드와 타임라인을 그린다. (`src/monitor/dashboard/src/main.rs`)

## 바꾸고 싶을 때 어디서 시작하나

| 바꿀 것 | 시작 파일 | 바꾼 뒤 |
|---|---|---|
| 경고 규칙(무엇을 위험으로 볼지) | `src/packaging/rules.toml` (형식 설명이 파일 맨 위에 있다) | 데몬을 다시 시작. 빌드 불필요 |
| 규칙 엔진(새 조건, 일치 방식) | `src/daemon/lib/rules/rules.cpp`, `rules.h`, 테스트 `src/daemon/tests/unit/rules_test.cpp` | `make`, `make test`, 데몬 재시작 |
| 화면 문구·배치 | `src/monitor/dashboard/src/main.rs`(화면), `src/monitor/dashboard/src/format.rs`(문장), `src/monitor/dashboard/assets/style.css`(색) | `make`, 모니터 재시작, 브라우저에서 **Ctrl+Shift+R**(강력 새로고침: `dashboard_bg.wasm`은 이름에 해시가 없어 일반 새로고침으로는 예전 화면이 남을 수 있다) |
| 경고 근거 판정(opened/read) | `src/monitor/server/src/evidence.rs` | `make`, `make test`, 모니터 재시작 |
| 수집기(무엇을 관측할지) | `src/daemon/src/bpf/process.bpf.c`(커널 쪽), `src/daemon/lib/kernel_abi/kernel_events.h`(커널↔데몬 구조체), `src/daemon/src/probes/process_probe.cpp`(읽기), `src/daemon/lib/session/registry.cpp`(이벤트 생성) | `make`, `make build-tests`, `sudo make test-privileged`, 데몬 재시작 |
| 데몬↔모니터 계약 | `src/proto/agenttrace/v1/daemon.proto` (필드 추가만 허용, DEC-004) | `make` |

### 새 이벤트 종류를 추가할 때 (후속 개발)

이 순서로 확인한다. 한 곳이라도 빠지면 이벤트가 저장되지 않거나 화면에 "unknown"으로 나온다.

1. **계약** — `src/proto/agenttrace/v1/daemon.proto`의 `Event.body`에 메시지를 추가한다(필드 추가만, DEC-004).
2. **수집** — `src/daemon/src/bpf/process.bpf.c`(훅) → `src/daemon/lib/kernel_abi/kernel_events.h`(커널↔데몬 구조체, 이벤트 번호) → `src/daemon/src/probes/process_probe.{h,cpp}`(분기) → `src/daemon/src/main.cpp`와 `src/daemon/tests/privileged/*_test.cpp`의 handler 연결.
3. **저장** — `src/daemon/lib/session/registry.cpp`(Event 생성, 규칙 평가), `src/daemon/lib/store/store.cpp`(검색용 `type`·`path`·`domain` 열).
4. **모니터 변환** — `src/monitor/server/src/convert.rs`(이벤트 이름, body → JSON).
5. **화면** — `src/monitor/dashboard/src/format.rs`(한 줄 설명), `src/monitor/dashboard/src/main.rs`(Type 필터 목록). 확인은 Ctrl+Shift+R 후.

시작점:
- **WATCH**(`watch --pid`): `src/daemon/src/api/service.cpp`의 `StartSession`이 WATCH를 `UNIMPLEMENTED`로 돌려준다(DEC-024). 세션 멤버 등록은 `src/daemon/lib/session/registry.cpp`, 커널 쪽 멤버 표는 `src/daemon/src/bpf/process.bpf.c`의 `members` map, CLI 명령은 `src/monitor/cli/src/main.rs`(파일 첫 주석에 미구현 명령 목록).
- **네트워크**(REQ-NET): 훅은 `src/daemon/src/bpf/process.bpf.c`에 추가, 이벤트 body는 계약 `src/proto/agenttrace/v1/daemon.proto`, 저장소에는 이미 `domain` 열이 있다(`src/daemon/lib/store/store.cpp`). 도메인 필터는 `src/monitor/dashboard/src/main.rs`의 Timeline 필터 옆에.

## 테스트 규칙 추가 예시

`/tmp/agent-trace-demo/notes.txt`를 읽으면 warn 경고가 뜨게 하는 규칙 하나를 더해 본다. `/etc`는 건드리지 않는다.

1. 기본 규칙을 복사하고 규칙 하나를 덧붙인다 (일반 권한):
   ```sh
   cp src/packaging/rules.toml /tmp/agent-trace-demo/my-rules.toml
   cat >> /tmp/agent-trace-demo/my-rules.toml <<'EOF'

   [[rule]]
   id = "demo-notes"
   description = "Demo: notes.txt in /tmp/agent-trace-demo opened for reading"
   severity = "warn"
   event = "file_open"
   path = "/tmp/agent-trace-demo/notes.txt"
   access = "read"
   EOF
   printf 'fake note for the agent-trace demo\n' > /tmp/agent-trace-demo/notes.txt
   ```
2. 데몬 창에서 Ctrl+C 후, 이 규칙 파일로 다시 시작한다:
   ```sh
   sudo build/daemon/agent-traced --rules /tmp/agent-trace-demo/my-rules.toml
   ```
   `10 rule(s) loaded from /tmp/agent-trace-demo/my-rules.toml`이 나와야 한다. 규칙에 오타가 있으면 `invalid rules: <파일>:<줄>: <이유>`를 출력하고 시작하지 않는다.
3. 실행하고 확인한다:
   ```sh
   cd /tmp/agent-trace-demo && ~/agent-trace/build/monitor/agent-trace run -- cat notes.txt
   ```
   마지막 줄이 `… 1 alerts (0 critical) …`(warn은 critical이 아니다)이고, 상세 화면 Alerts에 주황색 카드가 생긴다. 규칙 `demo-notes`, 프로그램 `/usr/bin/cat`, 35 bytes를 읽었다고 나온다.

참고: 카드 제목은 기본 제공 비밀 파일 규칙(rule id가 `secret-`로 시작)이면 "Sensitive file read/opened", 그 밖의 규칙이면 "File access alert"이다. 카드의 Why 줄에 규칙 id와 그 규칙의 `description`이 그대로 나오고, Observed 줄에 실제로 읽었는지가 나온다. `secret-` 접두사는 기본 제공 규칙의 화면 문구만 정한다 — 직접 만드는 규칙은 아무 id나 써도 똑같이 일치하고 경고가 만들어진다(DEC-044).

---

## Implementation status

Status words: **verified** = run on the development machine, real kernel
events, result checked (evidence in `docs/DEV_LOG.md`); **unit-tested** =
logic covered by unprivileged tests only; **not implemented**.

The user's reading of the client's goal (see what actually happened on the
machine after delegating work to an AI agent) is recorded separately from the
PRD requirements in `DECISION.md` DEC-040; it set the verification bar for
alerts (program, time, file, action, and reason visible; opened vs read told
apart; out-of-scope actions not mistaken for "clean").

| Requirement | Status | Evidence / what is missing |
|---|---|---|
| REQ-SESS (RUN sessions), REQ-PROC (fork/exec/exit), REQ-STORE-1/3 (SQLite, masking) | verified | DEV_LOG 2026-12-09 "DEC-017 E2E" and 2026-12-10 runs: real `run` sessions, masking `--token=***`, exit code passed through, reopened after daemon restart |
| REQ-SESS-4 `stop` (CLI and dashboard button) | verified for RUN via `agent-trace stop` | real session (daemon `7594263`): `run -- sh -c 'loop 20 × (write tick, cat notes.txt, sleep 1); exit 7'`, `stop` at tick 5 → status `stopped`, ended time = stop time, stored events stay at 682 while the command keeps running to tick 20; `run` waits and returns the command's exit code 7; a second `stop` also exits 0 (idempotent). Dashboard: "Stop session" opens a confirmation ("Only recording stops. The running program keeps running."); Cancel keeps the session active, Stop ends recording while the command keeps running (browser, merge `7ca7f15`). (first browser try stopped without the dialog because the old dashboard was cached; see the Ctrl+Shift+R tip under "바꾸고 싶을 때 어디서 시작하나") |
| REQ-FILE-1 open/close with path, flags, result | verified for paths relative to the working directory or absolute; exception below | privileged tests `OpenOnlyAndReadAreRecordedAndAlerted`, `FailedOpensInTwoDirectoriesAreDistinguished` (ENOENT, EACCES, failed create; same relative path in two folders); browser: each failure shown with its folder and reason. **Exception (DEC-043):** a relative path is made absolute only with the working directory read at the call. When that base is unknown — a path relative to a directory fd (`openat(dirfd, …)`, `unlinkat(dirfd, …)`), or the directory could not be read — the path is not guessed: it is stored relative and shown as "relative path only; base directory unknown". Seen on a real kernel for the dir-fd case; the unreadable-directory case is unit-tested only |
| REQ-FILE-2 per-handle read/write totals | verified | `FileProbeTest.ReadsAreAggregatedPerHandle`: 10 × 4096 B from 30 000 B → 10 calls, 40 960 requested, 30 000 actual |
| REQ-FILE-3 create/unlink/rename/truncate | verified | privileged tests `ChangesAreRecordedOnce`, `SameRelativeDeleteInTwoDirectoriesIsDistinguished`, `FailedOpensInTwoDirectoriesAreDistinguished` (8/8); browser: `rm target.txt` in two folders shown as two absolute paths; failed creates shown with folder and ENOENT |
| REQ-FILE-4 Open Files | verified for the usual RUN open/close flow; remaining scope below | privileged tests `OpenFilesListsAFileOnlyWhileItIsOpen`, `MappedFileLeavesOpenFilesWhenItsFdCloses` (9/9). Browser with `/proc/<pid>/fd` at the same moments: `sh -c 'exec 3< notes.txt; sleep 20; exec 3<&-; sleep 45'` lists only `notes.txt` (fd 3) while it is open, then "No files opened by this session are open now"; libraries and locale files still mapped after `close()` are not listed (DEC-045). **Remaining scope (not verified / not handled):** inherited fds (a child's copy is not a separate row); `dup`/`dup2` copies (not separate rows; closing a copy does not remove the row); special closes — `close_range`, an fd replaced by `dup2`, close-on-exec — remove the row only at the handle's last close or session end; WATCH condition (files already open at attach) not implemented |
| REQ-FILE-5 covered I/O calls | verified for read/readv; listed below | not covered: mmap, sendfile, splice, io_uring |
| REQ-ALERT-1/2 rules file, invalid file stops start | verified | DEV_LOG 2026-12-10: `file:line: reason`, exit 1; missing file → "risk alerts are disabled"; default path verified: rules installed to `/etc/agent-trace/rules.toml`, daemon started without `--rules` → `9 rule(s) loaded from /etc/agent-trace/rules.toml` (final reproduction) |
| REQ-ALERT-3 evaluated before storage, stored with the event | verified | real `run` sessions: alerts stored, shown, and shown again after restart; two-rule case unit-tested |
| REQ-ALERT-4 default rules | file rules verified for `.env`; others unit-tested | `RulesDefault.PackagedRulesParse`; `docker.sock` rule loads but cannot fire (unix_connect not collected) |
| REQ-ALERT-5 desktop notifications | call path verified; popup not shown on WSL | `run` calls `notify-send` once per critical alert of its session and `monitor` does not repeat run sessions (fake notifier: run 1 call, monitor 0); without a notification service they print one warning and continue (DEV_LOG 2026-12-10). WSLg has no `org.freedesktop.Notifications` service, so no popup appears there; check on a Linux desktop. Dashboard link in the notification assumes port 8730 |
| REQ-DASH-1/2/3 list, timeline, filters | verified except the domain filter | browser: Type filter (File change), Path filter (`/tmp/agent-trace-demo-failed/**`), Process filter present, dark/light theme switch. Domain filter not implemented (no network events, REQ-NET) |
| REQ-DASH-4 Open Files view | verified for the usual RUN open/close flow | browser, live RUN session: the file appears when opened and disappears when its fd is closed; same remaining scope as REQ-FILE-4 |
| REQ-DASH-5 severity highlight, loss marker | alert highlight verified (critical, warn) | loss marker only unit/visual with fake data |
| REQ-NET-1..4 network | not implemented | |
| REQ-WATCH, REQ-CLI `watch`, `daemon start/stop` | not implemented | start the daemon with `sudo build/daemon/agent-traced` |
| REQ-STORE-2 retention | verified (`retention_days` only) | `retention_days` in `/etc/agent-trace/config.toml` (or `--config <path>`): default 30, 0 keeps everything; sessions that ended earlier are deleted with their events and alerts at start and every 24 h; active sessions are never deleted; an invalid value stops the start with `file:line` (DEC-046). Unit tests `RetentionDeletesOnlySessionsEndedBeforeTheCutoff`, `StoreRetention.ConfigValues`. Real daemon `3c56b72`, separate test DB `retention-test.db`, `retention_days = 1`: of two real sessions, one was moved 2 days back in the test DB; at restart `retention: deleted 1 session(s) …`; API 404 for the old session and its events, the recent one kept with its 13 events; browser list shows only the recent one. The 24 h repeat was not waited for. Other config keys (masking patterns, enable flag) are not implemented and are ignored |
| REQ-DEMO-1 static demo | deployed by a separate session | https://and-aaaa.github.io/agent-trace-demo/ (example data, built from `ec9ef7c` + demo patch; checked there in a signed-out browser, see `agent-trace-deliverables/HANDOFF-demo.md`); not re-checked in this repository's records |
| REQ-DEMO-2 CI publishes the demo to Pages from `main` | not implemented | the demo was published by hand, not by CI |
| REQ-BUILD-2 release tag publishes executables | not implemented | no release |
| REQ-BUILD-3 no AI agent/service dependency in build or runtime | verified by review | `src/monitor/Cargo.lock` (417 crates): no AI-service crates; no AI-service endpoints in tracked source or build files; daemon build uses the README's apt packages and the libbpf/bpftool submodules only (DEV_LOG 2026-12-10). (Commit trailers name the assistant that wrote the code; that is not a dependency) |
| NFR-PRIV-1 database file mode 0600, owner root | verified (files used in the tests) | `sudo stat` on `/var/lib/agent-trace`: the folder is `drwx------ root root`; the test DB in use (`retention-test.db` and its `-wal`, `-shm`) and every other test DB there are `600 root:root` |
| NFR-PRIV-2 dashboard local only | verified | listens on `127.0.0.1:8730` only (not reachable on the WSL address); Host `127.0.0.1:8730`/`localhost:8730` → 200; `evil.example:8730`, `127.0.0.1:9999`, `localhost.evil.example:8730` → 403 |
| NFR-PRIV-3 no outbound traffic | not verified | needs network collection (REQ-NET), not implemented |
| NFR-PRIV-4/5 masking on by default; argv and `command_line` masked alike | verified (default on) | `run -- /bin/true --token=… --password …` → `command_line` and argv both `--token=***`, `--password '***'`, raw values 0 times in the API. Turning masking off or custom patterns in `config.toml` not implemented |
| NFR-PERF-3 `run` start ≤ 200 ms | verified (upper bound) | 20 × `run -- /bin/true`: whole run median 116 ms, max 149 ms (includes session end and summary) |
| NFR-MEM-1 daemon memory | not verified | idle only: daemon RSS 45 MB; ring buffer configured at 16 MB. The BPF map total was not obtained (the `bpftool -j` summary command failed), and no load test was run |
| NFR-PERF-1/2/4, NFR-LOSS-1/2, NFR-STOR-1 | not verified | need benchmark/load tests, not run |
| NFR measurements | not measured | |
| CI (`.github/workflows/ci.yml`) | written, never run | no remote push |
| `make lint-daemon` | tool installed; lint failing | clang-tidy-19 19.1.1 installed 2026-12-10. `make lint-daemon`: exit 2, 47 findings, mostly in code from earlier stages (`service.cpp` designated initializers, `main.cpp` headers and complexity); not fixed before the deadline (DEC-041) |

Where to continue (suggested order): REQ-NET, WATCH, then a desktop check of
notifications. Open decisions waiting for the PRD author or
the user are marked "결정 대기" in `DECISION.md`.

Git: the branch `feature/001-daemon-build-skeleton` is the submission. The local
branch `verified/file-alerts` marks the state verified on 2026-12-10 (file
events and alerts, privileged tests 5/5 in the submission checkout). The
local branch `verified/stage1-run` marks the earlier verified RUN-only state.

## Repository layout

All source code is under `src/` (DEC-021):

| Path | Contents |
|---|---|
| `src/daemon/` | `agent-traced` (C++23, eBPF): `src/` program and BPF code, `lib/` libraries (rules, session, store), `tests/`, `external/` submodules libbpf v1.8.0 and bpftool v7.8.1 |
| `src/monitor/` | Rust workspace: `cli` (`agent-trace`), `server` (local HTTP API, alert evidence), `dashboard` (Dioxus web), `daemon-client`, `api-types` |
| `src/proto/` | CON-daemon-api contract `agenttrace/v1/daemon.proto` and vendored `google/rpc` protos |
| `src/packaging/` | default rule file `rules.toml` (REQ-ALERT-4) |
| `build/` | build outputs (not tracked) |
| `docs/` | `DEV_LOG.md`, `PROTO_RECONSTRUCTION.md`, superseded `DECISIONS.md` |

## Development environment

Supported platform: Ubuntu 24.04 x86_64 with a kernel ≥ 5.15 that exposes BTF
(`/sys/kernel/btf/vmlinux`). Checked on WSL 2 (Ubuntu 24.04.5, kernel
6.18.58.1-microsoft-standard-WSL2).

Install the packages (needs sudo):

```sh
sudo apt-get update
sudo apt-get install -y make g++ clang llvm clang-format clang-tidy clang-tidy-19 bear \
  pkg-config libelf-dev zlib1g-dev libcap-dev libgrpc++-dev protobuf-compiler-grpc \
  libprotobuf-dev protobuf-compiler libsqlite3-dev libtomlplusplus-dev libgtest-dev
```

`clang-tidy-19` is listed because clang-tidy 18 cannot parse libstdc++'s
`<expected>` (DEC-006). Installed on the development machine on 2026-12-10
(19.1.1). Installing it and passing lint are separate: `make lint-daemon`
runs but fails (see below).

Monitor toolchain (DEC-019), installed per user without sudo: Rust 1.100.1 via
rustup with the `wasm32-unknown-unknown` target, and `dx` 0.7.11 (crate
`dioxus-cli` 0.7.11, listed by `cargo install --list`). On its first release build `dx`
downloads `wasm-opt` from GitHub into its own cache.

Versions checked on the development machine:

| Tool / library | Version |
|---|---|
| GNU Make | 4.3 |
| g++ | 13.3.0 |
| clang, clang-format, llvm-strip | 18.1.3 |
| bear | 3.1.3 |
| protoc / libprotobuf | 3.21.12 |
| gRPC C++ | 1.51.1 |
| SQLite | 3.45.1 |
| GoogleTest | 1.14.0 |
| toml++ | 3.4.0 |
| libbpf / bpftool (submodules) | v1.8.0 / v7.8.1 |

## Build and test reference

Run as a normal user in the repository. Results below: the final submission
ZIP unpacked into a new folder and built per this README (no `.git`, so no
`make clean` needed), DEV_LOG 2026-12-10 last entry:

```sh
make clean            # exit 0 (in a git checkout)
make                  # exit 0: build/daemon/agent-traced, build/monitor/agent-trace (dashboard embedded)
make test             # exit 0: daemon 64 unit tests, monitor 26 Rust tests
make build-tests      # exit 0, also builds the privileged tests
make lint-monitor     # exit 0 (clippy -D warnings)
make -C src/monitor fmt-check   # exit 0
make -C src/daemon fmt-check    # exit 0
make lint-daemon      # clang-tidy-19 installed; exit 2, 47 findings (not fixed, DEC-041)
```

With sudo (after `make build-tests`):

```sh
sudo make test-privileged   # [  PASSED  ] 9 tests (exec count, RUN process tree, file open/read/missing with alerts, 10×4096 read totals, file changes, same relative delete in two folders, failed opens in two folders, Open Files, mapped file after close(fd))
```

`sudo make test-privileged` stops with "run 'make build-tests' first" if its
binary is older than the sources, so sudo never creates root-owned files under
`build/`.

Daemon options: `--socket <path>` (default
`/run/agent-trace/agent-trace.sock`), `--db <path>` (default
`/var/lib/agent-trace/agent-trace.db`), `--rules <path>` (default
`/etc/agent-trace/rules.toml`), `--config <path>` (default
`/etc/agent-trace/config.toml`; only `retention_days` is read, e.g.
`retention_days = 30`; a missing file means 30 days). To install the default
rules at the PRD path (verified in the final reproduction):

```sh
sudo install -D -m 0644 src/packaging/rules.toml /etc/agent-trace/rules.toml
```

A database created by an older build (schema 1) is migrated to schema 2 on
first open; an older daemon then refuses that database. Use `--db` with a new
path to keep an older database untouched.

## Not recorded by this build

Network activity; data moved by memory mapping, `sendfile`, `splice`, or `io_uring` (REQ-FILE-5). Reads by
a child process through an inherited file descriptor count toward the handle
of the process that opened it (DEC-039). File change paths are the syscall
arguments made absolute with the working directory read by the probe at the
call. When that directory cannot be read, or the path is relative to another
directory fd, the path is kept relative and the dashboard marks it
"relative path only; base directory unknown" instead of guessing a base
(DEC-043). Failed opens (including failed creates) still resolve a relative
path with `/proc/<pid>/cwd` read later.
