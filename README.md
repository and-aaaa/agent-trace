# agent-trace

Linux에서 명령 하나와 그 자식 프로세스들이 실제로 한 일을 로컬에서 기록하고 보여 주는 도구다. 명령(예: AI 코딩 에이전트)을 `agent-trace run`으로 실행하면, 그 명령이 어떤 프로그램을 시작했고 어떤 파일을 열고 읽었는지, 그중 어떤 동작이 위험 규칙에 걸렸는지를 로컬 대시보드에서 볼 수 있다. 이벤트는 root로 실행되는 데몬(`agent-traced`)이 eBPF로 수집해 SQLite에 저장하고, 대시보드는 `127.0.0.1`에서만 열린다.

`PRD.md`를 바탕으로 만든 과제용 프로토타입이다. 지금 되는 것과 빠진 것은 [구현 현황](#구현-현황)에 정리했다.

> **포트폴리오 요약:** 문제·구조·기술적 해결·검증 결과는 [`PORTFOLIO.md`](PORTFOLIO.md)에 정리했다. 설치 없이 보는 공개 데모: https://and-aaaa.github.io/agent-trace-demo/

![민감 파일을 실제로 읽은 경우의 경고 카드](docs/images/alert-read.png)

관련 문서: `PRD.md`(제공된 PRD를 PDF에서 변환한 원문, 수정하지 않음), `DECISION.md`(PRD의 빈칸·해석, 사용자 결정, Claude의 가정), `docs/DEV_LOG.md`(실행한 모든 명령과 결과), `CLAUDE.md`(이 과제의 작업 규칙).

---

## 제출 파일과 공개 데모

- **메인 제출물:** 최종 검증 커밋의 소스 ZIP(`agent-trace-<커밋>-source.zip`). 저장소 전체 소스, 서브모듈 소스(libbpf v1.8.0, bpftool v7.8.1, bpftool 안의 libbpf v1.8.0), 문서(`README.md`, `PRD.md`, `DECISION.md`, `CLAUDE.md`, `docs/`)가 들어 있고, 기준 커밋은 ZIP 안의 `SOURCE-<커밋>.txt`에 있다.
- **공개 데모:** https://and-aaaa.github.io/agent-trace-demo/ — 브라우저만으로 보는 정적 대시보드다. 예시 데이터(검증 때 기록한 테스트 세션 5개)를 담았고 데몬에 연결되지 않는다. 별도 세션에서 만들어 배포했으며, 공개 저장소에는 빌드 결과물만 있다.
- **`agent-trace-deliverables/agent-trace-ec9ef7c-source.zip`은 데모 재빌드용이다.** 데모의 기준 커밋 `ec9ef7c`(`verified/final`) 소스이고, 데모 변경(`handoff/demo-7cef3b1.patch`)을 얹어 `handoff/rebuild-demo.sh`로 다시 만든다(같은 폴더의 `HANDOFF-demo.md`). 메인 제출물이 아니며, 메인 제출물보다 이전 시점이다(Open Files 수정·`stop` 검증·보존 기간 이전).

## 처음 실행하기

아래 명령은 모두 개발 PC(WSL 2 Ubuntu 24.04)에서 실제로 실행해 확인한 것이다.
`sudo`가 붙은 명령은 관리자 권한이 필요하다. 처음 한 번은 [개발 환경](#개발-환경)의 패키지 설치가 필요하다.

0. 새 PC 준비 (한 번만). [개발 환경](#개발-환경)의 apt 패키지를 설치한 뒤, 대시보드 빌드 도구를 일반 권한으로 설치하고 제출 ZIP을 푼다:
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

## 구현 현황

상태 표기: **verified(검증됨)** = 개발 PC에서 실제 커널 이벤트로 실행해 결과를 확인함(근거는 `docs/DEV_LOG.md`), **unit-tested(단위 테스트)** = 특권 없는 테스트로 로직만 확인함, **not implemented(미구현)**.

의뢰인의 목적에 대한 사용자의 해석(AI 에이전트에게 일을 맡긴 뒤 그 컴퓨터에서 실제로 무슨 일이 있었는지 확인)은 PRD 요구사항과 따로 `DECISION.md` DEC-040에 기록했다. 경고 검증 기준(프로그램·시간·파일·동작·이유가 보일 것, 열기와 읽기를 구분할 것, 수집 범위 밖의 동작을 "문제없음"으로 오해하지 않게 할 것)은 이 해석에서 정했다.

| 요구사항 | 상태 | 근거 / 빠진 것 |
|---|---|---|
| REQ-SESS(RUN 세션), REQ-PROC(fork/exec/exit), REQ-STORE-1/3(SQLite, 마스킹) | 검증됨 | DEV_LOG 2026-12-09 "DEC-017 E2E"와 2026-12-10 실행: 실제 `run` 세션, `--token=***` 마스킹, 종료 코드 전달, 데몬 재시작 후 다시 열림 |
| REQ-SESS-4 `stop`(CLI와 대시보드 버튼) | RUN에서 `agent-trace stop`으로 검증됨 | 실제 세션(데몬 `7594263`): `run -- sh -c '20회 반복(tick 기록, cat notes.txt, sleep 1); exit 7'`, tick 5에서 `stop` → 상태 `stopped`, 종료 시각 = 중지 시각, 명령이 tick 20까지 계속 실행되는 동안 저장된 이벤트는 682개 그대로; `run`은 기다렸다가 명령의 종료 코드 7을 돌려줌; 두 번째 `stop`도 exit 0(멱등). 대시보드: **Stop session** 버튼을 누르면 확인창("Stop observing this session?", "Only recording stops. The running program keeps running.")이 뜨고, **Cancel**은 세션을 `active`로 유지, **Stop**은 기록만 끝내고 명령은 계속 실행(브라우저, 병합 `7ca7f15`). (브라우저 첫 시도에서는 예전 대시보드가 캐시되어 확인창 없이 중지됨; "바꾸고 싶을 때 어디서 시작하나"의 Ctrl+Shift+R 안내 참고) |
| REQ-FILE-1 open/close의 경로·플래그·결과 | 작업 폴더 기준 상대 경로와 절대 경로는 검증됨; 예외는 아래 | 특권 테스트 `OpenOnlyAndReadAreRecordedAndAlerted`, `FailedOpensInTwoDirectoriesAreDistinguished`(ENOENT, EACCES, 실패한 생성; 두 폴더의 같은 상대 경로); 브라우저: 실패마다 폴더와 이유가 보임. **예외(DEC-043):** 상대 경로는 호출 시점에 읽은 작업 폴더로만 절대 경로로 만든다. 기준 폴더를 모르면 — 디렉터리 fd 기준 경로(`openat(dirfd, …)`, `unlinkat(dirfd, …)`)이거나 작업 폴더를 읽지 못한 경우 — 경로를 추정하지 않고 상대 경로로 저장하며 화면에 "relative path only; base directory unknown"으로 표시한다. 디렉터리 fd 경우는 실제 커널에서 확인, 작업 폴더를 읽지 못한 경우는 단위 테스트로만 확인 |
| REQ-FILE-2 열린 파일별 읽기/쓰기 합계 | 검증됨 | `FileProbeTest.ReadsAreAggregatedPerHandle`: 30 000 B 파일에서 10 × 4096 B → 10회, 요청 40 960, 실제 30 000 |
| REQ-FILE-3 create/unlink/rename/truncate | 검증됨 | 특권 테스트 `ChangesAreRecordedOnce`, `SameRelativeDeleteInTwoDirectoriesIsDistinguished`, `FailedOpensInTwoDirectoriesAreDistinguished`(8/8); 브라우저: 두 폴더의 `rm target.txt`가 서로 다른 절대 경로 두 줄로 보임; 실패한 생성은 폴더와 ENOENT로 보임 |
| REQ-FILE-4 Open Files(열린 파일) | RUN의 일반적인 열기·닫기 흐름은 검증됨; 남은 범위는 아래 | 특권 테스트 `OpenFilesListsAFileOnlyWhileItIsOpen`, `MappedFileLeavesOpenFilesWhenItsFdCloses`(9/9). 같은 시각의 `/proc/<pid>/fd`와 비교한 브라우저 확인: `sh -c 'exec 3< notes.txt; sleep 20; exec 3<&-; sleep 45'`에서 열려 있는 동안 `notes.txt`(fd 3)만 보이고, 닫은 뒤 "No files opened by this session are open now"; `close()` 뒤 메모리 매핑만 남은 라이브러리·로케일 파일은 표시되지 않음(DEC-045). **남은 범위(미검증·미처리):** 상속된 fd(자식의 사본은 별도 행이 아님), `dup`/`dup2` 사본(별도 행이 아니고, 사본을 닫아도 행이 남음), 특수한 닫기 — `close_range`, `dup2`로 덮어쓴 fd, close-on-exec — 는 마지막 닫기나 세션 종료 때에야 행이 빠짐, WATCH 조건(attach 시점에 이미 열린 파일)은 미구현 |
| REQ-FILE-5 다루는 I/O 호출 | read/readv는 검증됨; 아래 목록 | 미수집: mmap, sendfile, splice, io_uring |
| REQ-ALERT-1/2 규칙 파일, 잘못된 파일이면 시작 중단 | 검증됨 | DEV_LOG 2026-12-10: `file:line: reason`, exit 1; 파일이 없으면 "risk alerts are disabled"; 기본 경로 검증: 규칙을 `/etc/agent-trace/rules.toml`에 설치하고 `--rules` 없이 데몬 시작 → `9 rule(s) loaded from /etc/agent-trace/rules.toml`(최종 재현) |
| REQ-ALERT-3 저장 전에 평가, 이벤트와 함께 저장 | 검증됨 | 실제 `run` 세션: 경고가 저장·표시되고 재시작 뒤에도 다시 보임; 규칙 두 개가 걸리는 경우는 단위 테스트 |
| REQ-ALERT-4 기본 규칙 | 파일 규칙은 `.env`로 검증됨; 나머지는 단위 테스트 | `RulesDefault.PackagedRulesParse`; `docker.sock` 규칙은 읽히지만 걸릴 수 없음(unix_connect 미수집) |
| REQ-ALERT-5 데스크톱 알림 | 호출 경로는 검증됨; WSL에서는 팝업이 뜨지 않음 | `run`은 자기 세션의 critical 경고마다 `notify-send`를 한 번 호출하고, `monitor`는 run 세션을 다시 알리지 않음(가짜 알림 프로그램: run 1회, monitor 0회); 알림 서비스가 없으면 경고 한 줄을 출력하고 계속함(DEV_LOG 2026-12-10). WSLg에는 `org.freedesktop.Notifications` 서비스가 없어 팝업이 뜨지 않음 — Linux 데스크톱에서 확인 필요. 알림의 대시보드 링크는 포트 8730을 가정 |
| REQ-DASH-1/2/3 목록, 타임라인, 필터 | 도메인 필터를 빼고 검증됨 | 브라우저: Type 필터(File change), Path 필터(`/tmp/agent-trace-demo-failed/**`), Process 필터 있음, 다크/라이트 테마 전환(**Dark theme** / **Light theme** 버튼). 경로 필터의 빈 상태와 **Clear** 초기화는 별도 세션에서 확인(DEV_LOG). 도메인 필터는 미구현(네트워크 이벤트 없음, REQ-NET) |
| REQ-DASH-4 Open Files 화면 | RUN의 일반적인 열기·닫기 흐름은 검증됨 | 브라우저, 진행 중인 RUN 세션: 파일을 열면 나타나고 fd를 닫으면 사라짐; 남은 범위는 REQ-FILE-4와 같음 |
| REQ-DASH-5 심각도 강조, 손실 표시 | 경고 강조는 검증됨(critical, warn) | 손실 표시는 단위 테스트와 가짜 데이터로 본 화면만 |
| REQ-NET-1..4 네트워크 | 미구현 | |
| REQ-WATCH, REQ-CLI `watch`, `daemon start/stop` | 미구현 | 데몬은 `sudo build/daemon/agent-traced`로 직접 시작 |
| REQ-STORE-2 보존 기간 | 검증됨(`retention_days`만) | `/etc/agent-trace/config.toml`(또는 `--config <path>`)의 `retention_days`: 기본 30, 0이면 모두 보존; 그보다 먼저 끝난 세션을 이벤트·경고와 함께 시작 시와 24시간마다 삭제; 진행 중 세션은 지우지 않음; 잘못된 값이면 `file:line`과 함께 시작 중단(DEC-046). 단위 테스트 `RetentionDeletesOnlySessionsEndedBeforeTheCutoff`, `StoreRetention.ConfigValues`. 실제 데몬 `3c56b72`, 별도 테스트 DB `retention-test.db`, `retention_days = 1`: 실제 세션 두 개 중 하나를 테스트 DB에서 이틀 전으로 옮김; 재시작 시 `retention: deleted 1 session(s) …`; 오래된 세션과 그 이벤트는 API 404, 최근 세션은 이벤트 13개와 함께 유지; 브라우저 목록에도 최근 세션만. 24시간 반복은 기다려 확인하지 않음. 다른 설정 키(마스킹 패턴, enable 플래그)는 미구현이며 무시됨 |
| REQ-DEMO-1 정적 데모 | 별도 세션에서 배포됨 | https://and-aaaa.github.io/agent-trace-demo/ (예시 데이터, `ec9ef7c` + 데모 패치로 빌드; 그곳에서 로그인하지 않은 브라우저로 확인, `agent-trace-deliverables/HANDOFF-demo.md` 참고); 이 저장소의 기록에서는 다시 확인하지 않음 |
| REQ-DEMO-2 `main`에서 CI가 데모를 Pages에 게시 | 미구현 | 데모는 CI가 아니라 수동으로 게시함 |
| REQ-BUILD-2 릴리스 태그로 실행 파일 게시 | 미구현 | 릴리스 없음 |
| REQ-BUILD-3 빌드·실행에 AI 에이전트/서비스 의존성 없음 | 검토로 검증됨 | `src/monitor/Cargo.lock`(crate 417개): AI 서비스 crate 없음; 추적 중인 소스·빌드 파일에 AI 서비스 주소 없음; 데몬 빌드는 README의 apt 패키지와 libbpf/bpftool 서브모듈만 사용(DEV_LOG 2026-12-10). (커밋 trailer에 코드를 쓴 어시스턴트 이름이 있지만 의존성은 아님) |
| NFR-PRIV-1 DB 파일 모드 0600, 소유자 root | 검증됨(테스트에 쓴 파일 기준) | `/var/lib/agent-trace`에 `sudo stat`: 폴더 `drwx------ root root`; 사용 중인 테스트 DB(`retention-test.db`와 `-wal`, `-shm`)와 그 폴더의 다른 테스트 DB 모두 `600 root:root` |
| NFR-PRIV-2 대시보드는 로컬에서만 | 검증됨 | `127.0.0.1:8730`에서만 수신(WSL 주소로는 연결 불가); Host `127.0.0.1:8730`/`localhost:8730` → 200; `evil.example:8730`, `127.0.0.1:9999`, `localhost.evil.example:8730` → 403 |
| NFR-PRIV-3 외부로 나가는 통신 없음 | 미검증 | 네트워크 수집(REQ-NET)이 필요하나 미구현 |
| NFR-PRIV-4/5 기본 마스킹, argv와 `command_line`을 같은 규칙으로 마스킹 | 검증됨(기본값 켜짐) | `run -- /bin/true --token=… --password …` → `command_line`과 argv 모두 `--token=***`, `--password '***'`, API에 원래 값 0회. `config.toml`로 마스킹을 끄거나 패턴을 바꾸는 기능은 미구현 |
| NFR-PERF-3 `run` 시작 지연 ≤ 200 ms | 검증됨(상한값) | `run -- /bin/true` 20회: 전체 실행 시간 중앙값 116 ms, 최대 149 ms(세션 종료와 요약 포함) |
| NFR-MEM-1 데몬 메모리 | 미검증 | 유휴 상태만: 데몬 RSS 45 MB; 링 버퍼 설정 16 MB. BPF 맵 합계는 얻지 못했고(`bpftool -j` 합계 명령 실패) 부하 시험도 하지 않음 |
| NFR-PERF-1/2/4, NFR-LOSS-1/2, NFR-STOR-1 | 미검증 | 벤치마크·부하 시험이 필요하나 실행하지 않음 |
| NFR 측정 | 측정하지 않음 | |
| CI(`.github/workflows/ci.yml`) | 작성만 함, 실행한 적 없음 | 원격 push 없음 |
| `make lint-daemon` | 도구는 설치됨; lint는 실패 | clang-tidy-19 19.1.1을 2026-12-10에 설치. `make lint-daemon`: exit 2, 지적 47건, 대부분 이전 단계 코드(`service.cpp`의 designated initializer, `main.cpp`의 헤더와 복잡도); 마감 전에 고치지 않음(DEC-041) |

다음에 이어서 할 일(권장 순서): REQ-NET, WATCH, 그다음 Linux 데스크톱에서 알림 확인. PRD 작성자나 사용자의 결정을 기다리는 항목은 `DECISION.md`에 "결정 대기"로 표시했다.

Git: `feature/001-daemon-build-skeleton` 브랜치가 제출본이다. 로컬 브랜치 `verified/*`는 검증을 마친 시점마다 남긴 표시다. 예: `verified/file-alerts`는 2026-12-10 파일 이벤트와 경고를 검증한 상태(당시 제출 사본에서 특권 테스트 5/5), `verified/stage1-run`은 그 전의 RUN 전용 검증 상태, `verified/submission-*`는 제출 후보 커밋.

## 저장소 구성

모든 소스 코드는 `src/` 아래에 있다(DEC-021):

| 경로 | 내용 |
|---|---|
| `src/daemon/` | `agent-traced`(C++23, eBPF): `src/` 프로그램과 BPF 코드, `lib/` 라이브러리(rules, session, store), `tests/`, `external/` 서브모듈 libbpf v1.8.0과 bpftool v7.8.1 |
| `src/monitor/` | Rust workspace: `cli`(`agent-trace`), `server`(로컬 HTTP API, 경고 근거 계산), `dashboard`(Dioxus 웹), `daemon-client`, `api-types` |
| `src/proto/` | CON-daemon-api 계약 `agenttrace/v1/daemon.proto`와 함께 넣은 `google/rpc` proto |
| `src/packaging/` | 기본 규칙 파일 `rules.toml`(REQ-ALERT-4) |
| `build/` | 빌드 결과물(추적하지 않음) |
| `docs/` | `DEV_LOG.md`, `PROTO_RECONSTRUCTION.md`, 이전 기록 `DECISIONS.md` |

## 개발 환경

지원 환경: BTF(`/sys/kernel/btf/vmlinux`)를 제공하는 커널 5.15 이상의 Ubuntu 24.04 x86_64. WSL 2(Ubuntu 24.04.5, 커널 6.18.58.1-microsoft-standard-WSL2)에서 확인했다.

패키지 설치(sudo 필요):

```sh
sudo apt-get update
sudo apt-get install -y make g++ clang llvm clang-format clang-tidy clang-tidy-19 bear \
  pkg-config libelf-dev zlib1g-dev libcap-dev libgrpc++-dev protobuf-compiler-grpc \
  libprotobuf-dev protobuf-compiler libsqlite3-dev libtomlplusplus-dev libgtest-dev
```

`clang-tidy-19`가 목록에 있는 이유는 clang-tidy 18이 libstdc++의 `<expected>`를 해석하지 못하기 때문이다(DEC-006). 개발 PC에는 2026-12-10에 설치했다(19.1.1). 설치와 lint 통과는 별개다: `make lint-daemon`은 실행되지만 실패한다(아래 참고).

모니터 빌드 도구(DEC-019), sudo 없이 사용자별로 설치: rustup으로 설치한 Rust 1.100.1과 `wasm32-unknown-unknown` target, `dx` 0.7.11(crate `dioxus-cli` 0.7.11, `cargo install --list`로 확인). `dx`는 첫 release 빌드 때 `wasm-opt`를 GitHub에서 받아 자체 캐시에 둔다.

개발 PC에서 확인한 버전:

| 도구 / 라이브러리 | 버전 |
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
| libbpf / bpftool(서브모듈) | v1.8.0 / v7.8.1 |

## 빌드와 테스트 명령

저장소 폴더에서 일반 사용자로 실행한다. 아래 결과는 최종 제출 ZIP을 새 폴더에 풀고 이 README대로 빌드한 것이다(`.git`이 없어 `make clean`은 불필요; DEV_LOG 2026-12-10 마지막 항목):

```sh
make clean            # exit 0 (git 체크아웃에서)
make                  # exit 0: build/daemon/agent-traced, build/monitor/agent-trace (대시보드 포함)
make test             # exit 0: 데몬 단위 테스트 64개, 모니터 Rust 테스트 26개
make build-tests      # exit 0, 특권 테스트도 빌드
make lint-monitor     # exit 0 (clippy -D warnings)
make -C src/monitor fmt-check   # exit 0
make -C src/daemon fmt-check    # exit 0
make lint-daemon      # clang-tidy-19 설치됨; exit 2, 지적 47건 (고치지 않음, DEC-041)
```

sudo로(`make build-tests` 뒤에):

```sh
sudo make test-privileged   # [  PASSED  ] 9 tests (exec 횟수, RUN 프로세스 트리, 경고가 붙는 파일 open/read/없는 파일, 10×4096 읽기 합계, 파일 변경, 두 폴더의 같은 상대 경로 삭제, 두 폴더의 실패한 열기, Open Files, close(fd) 뒤 매핑만 남은 파일)
```

`sudo make test-privileged`는 테스트 바이너리가 소스보다 오래됐으면 "run 'make build-tests' first"를 출력하고 멈춘다. 그래서 sudo가 `build/` 아래에 root 소유 파일을 만들지 않는다.

데몬 옵션: `--socket <path>`(기본 `/run/agent-trace/agent-trace.sock`), `--db <path>`(기본 `/var/lib/agent-trace/agent-trace.db`), `--rules <path>`(기본 `/etc/agent-trace/rules.toml`), `--config <path>`(기본 `/etc/agent-trace/config.toml`; `retention_days`만 읽음, 예: `retention_days = 30`; 파일이 없으면 30일). 기본 규칙을 PRD 경로에 설치하려면(최종 재현에서 확인):

```sh
sudo install -D -m 0644 src/packaging/rules.toml /etc/agent-trace/rules.toml
```

이전 빌드가 만든 DB(스키마 1)는 처음 열 때 스키마 2로 바뀐다. 그 뒤에는 이전 데몬이 그 DB를 거부한다. 이전 DB를 그대로 두려면 `--db`로 새 경로를 준다.

## 이 빌드가 기록하지 않는 것

네트워크 활동; 메모리 매핑, `sendfile`, `splice`, `io_uring`으로 옮긴 데이터(REQ-FILE-5). 자식 프로세스가 상속받은 파일 디스크립터로 읽은 것은 그 파일을 연 프로세스의 합계에 들어간다(DEC-039). 파일 변경과 실패한 열기(실패한 생성 포함)의 경로는 시스템 호출 인자를, 호출 시점에 프로브가 읽은 작업 폴더로 절대 경로로 만든 것이다. 그 폴더를 읽지 못했거나 경로가 다른 디렉터리 fd 기준이면 기준 폴더를 추정하지 않고 상대 경로로 두며, 대시보드에 "relative path only; base directory unknown"으로 표시한다(DEC-043).
