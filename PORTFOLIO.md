# agent-trace — AI 에이전트가 내 컴퓨터에서 실제로 한 일을 커널에서 기록하는 도구

> **수업 과제** · 주어진 PRD(요구사항 명세)를 2일(2026-12-09 ~ 12-10) 안에 동작하는 프로토타입으로 구현 · Linux eBPF · C++23 · Rust/WebAssembly
>
> **공개 데모**(설치 없이 예시 데이터로 보기): https://and-aaaa.github.io/agent-trace-demo/

![민감 파일을 실제로 읽은 경우의 경고 카드](docs/images/alert-read.png)

## 한 줄 요약

AI 코딩 에이전트 같은 명령을 `agent-trace run -- <명령>`으로 실행하면, 그 명령과 자식 프로세스가 **어떤 프로그램을 실행하고 어떤 파일을 열고 읽었는지**를 커널(eBPF)에서 기록하고, `.env` 같은 민감 파일에 접근하면 **"열기만 함"과 "실제로 읽음"을 구분한 경고와 근거 이벤트**를 로컬 대시보드에 보여 준다.

## 풀려고 한 문제

AI 에이전트에게 작업을 맡기면 에이전트가 무엇을 실행하고 어떤 파일을 건드렸는지 사람이 알기 어렵다. 에이전트가 남기는 로그는 에이전트 자신의 말일 뿐이다. 그래서 **에이전트 바깥, 운영체제 커널에서** 관측하고, 사람이 판단할 수 있는 형태(누가, 언제, 어떤 파일에, 무엇을, 왜 경고인지)로 보여 주는 것을 목표로 했다.

## 구조

```mermaid
flowchart TB
  subgraph U["일반 사용자 권한"]
    direction LR
    WEB["대시보드<br/>Dioxus · WebAssembly"] -->|"HTTP · Host 검사"| MON["agent-trace monitor<br/>axum · 127.0.0.1 전용"]
    CLI["agent-trace run · stop<br/>Rust CLI"]
  end
  subgraph R["root 권한"]
    direction LR
    D["agent-traced<br/>C++23 데몬"] -->|"규칙 평가 후 저장"| DB[("SQLite<br/>0600 root")]
  end
  K["Linux 커널<br/>eBPF CO-RE"]
  CLI -->|"gRPC · Unix 소켓<br/>세션 시작·중지"| D
  MON -->|"gRPC · Unix 소켓<br/>조회"| D
  K -->|"ring buffer"| D
```

- **수집**: fentry/fexit·BTF tracepoint 훅 24개(`sched_process_fork/exec/exit`, `do_sys_openat2`, `vfs_read/readv/write`, `do_unlinkat`, `do_renameat2`, `truncate` 등). 세션에 속한 프로세스만 커널 안에서 걸러 낸다.
- **데몬**: 이벤트를 세션에 귀속하고 순번을 붙이고, 저장 **전에** 위험 규칙(TOML)을 평가해 경고를 이벤트와 함께 저장한다.
- **모니터·대시보드**: 경고마다 같은 열린 파일의 읽기 합계를 찾아 근거를 계산하고, 1초마다 새 기록을 가져와 보여 준다.

## 기술적으로 어려웠던 점과 해결

### 1. "열었다"와 "읽었다"를 구분하기

파일을 연 것만으로 경고를 내면 오탐이 많고, 읽기마다 이벤트를 내면 이벤트가 폭증한다. 열린 파일 핸들별로 읽기 횟수·바이트를 **커널 안에서 합산**해 닫을 때 한 번만 내보내고, 모니터가 경고와 그 합계를 연결해 `Sensitive file opened` / `Sensitive file read`(예: "Read 40 bytes in 2 read calls")를 가른다.

| 열기만 한 경우 | 실제로 읽은 경우 |
|---|---|
| ![열기만 함](docs/images/alert-opened.png) | ![실제로 읽음](docs/images/alert-read.png) |

### 2. 경로를 추정하지 않기

상대 경로를 나중에 `/proc/<pid>/cwd`로 풀면, 그 사이 프로세스가 폴더를 옮기거나 끝나서 **틀린 파일**을 가리킬 수 있다. 시스템 호출 시점에 커널에서 작업 폴더를 읽어 절대 경로로 만들고, 기준 폴더를 알 수 없는 경우(`openat(dirfd, …)` 등)는 추측하지 않고 "relative path only; base directory unknown"으로 표시했다. 같은 이름의 파일을 두 폴더에서 지우는 특권 테스트로 확인했다.

### 3. 이미 닫힌 파일이 "열린 파일" 목록에 남는 버그

라이브러리처럼 `mmap` 후 fd를 닫은 파일은 커널의 마지막 해제(`__fput`)가 늦게 와서 목록에 계속 남았다. `close` 시스템 호출에 fentry를 걸고 `task->files->fdt->fd[fd]`로 실제 파일 객체를 찾아 fd 단위로 닫힘을 기록해 해결했다. `/proc/<pid>/fd`와 같은 순간을 비교해 브라우저에서 확인했다(매핑만 남은 라이브러리 17개가 더 이상 표시되지 않음).

### 4. 관찰 도구가 대상을 망가뜨리지 않기

세션 중지는 **기록만** 멈추고 실행 중인 프로그램은 건드리지 않는다. 대시보드의 Stop 버튼은 확인창을 거친다. 중지 뒤에도 명령은 계속 실행되고 저장된 이벤트 수는 변하지 않는 것을 확인했다.

### 5. 권한 분리와 개인정보

- root는 수집 데몬만. CLI와 대시보드는 일반 사용자. DB는 `0600 root`.
- 대시보드는 `127.0.0.1`에만 열고, `Host` 헤더를 검사해 다른 이름으로 들어오는 요청(DNS 리바인딩 등)은 403.
- 명령줄의 `--token=…`, `--password …` 같은 값은 저장 전에 `***`로 마스킹(argv와 command_line 모두).

## 검증 방식

"빌드 성공", "커널에 eBPF 부착", "실제 이벤트 관측"을 **따로** 보고하고, 직접 만든 예시 데이터는 검증으로 세지 않는 규칙으로 진행했다.

| 항목 | 결과 |
|---|---|
| 단위 테스트 | 데몬 64개(GoogleTest), 모니터 26개(Rust) 통과 |
| 특권(root) 테스트 | 실제 커널에서 9개 통과 — 프로세스 트리, 열기·읽기 합계, 파일 변경, 실패한 열기, Open Files 등 |
| 실제 세션 | `.env` 경고, 데몬 재시작 후 기록 유지, 중지, 보존 기간 삭제를 실제 데몬과 브라우저로 확인 |
| `run` 시작 지연 (요구 ≤ 200 ms) | 20회 중앙값 116 ms, 최대 149 ms |
| 재현성 | 제출 소스 ZIP을 빈 폴더에 풀어 README대로 빌드·테스트 재현 |

검증하지 못한 것도 그대로 남겼다: 네트워크 수집과 WATCH(이미 실행 중인 프로세스에 붙기)는 미구현, 메모리·부하 등 비기능 요구사항은 대부분 미측정, 데스크톱 알림 팝업은 WSL에서 확인 불가.

## 작업 방식

- **주어진 PRD를 해석해 구현했다.** 명세의 빈칸·모호한 부분과 기술 제약으로 생긴 판단 46건을 근거와 함께 결정하고([`DECISION.md`](DECISION.md), DEC-001~046), 결정마다 누가 정했는지(사용자/에이전트 가정)와 검증 여부를 분리해 기록했다.
- **검증 범위를 구분해 보고했다.** 실제 커널 테스트로 확인한 것, 단위 테스트로만 확인한 것, 미구현·미측정인 것을 요구사항 ID별로 나눠 [`README.md`](README.md)의 구현 현황에 정리했다.
- **AI 코딩 에이전트(Claude Code)와 협업**했다. 구현은 에이전트가, 요구사항 해석·PRD 빈칸에 대한 결정·root 권한 테스트 실행·검증 기준은 내가 맡았다.
- 모든 명령과 결과(종료 코드 포함)는 [`docs/DEV_LOG.md`](docs/DEV_LOG.md)에 남겼다.

## 기술 스택

| 영역 | 사용 기술 |
|---|---|
| 커널 수집 | eBPF CO-RE, libbpf 1.8, bpftool (fentry/fexit, BTF tracepoint, ring buffer) |
| 데몬 | C++23 (`std::expected`), gRPC/protobuf (Unix 소켓), SQLite(WAL), toml++, GoogleTest |
| CLI·서버 | Rust, axum, tonic |
| 대시보드 | Dioxus 0.7 → WebAssembly |
| 환경 | Ubuntu 24.04 (WSL 2, kernel 6.18) |

규모: C++ 약 7,100줄, eBPF C 약 900줄, Rust 약 3,800줄, 커밋 49개.

## 저장소 안내

- [`README.md`](README.md): 설치·실행 방법, 요구사항별 구현 현황
- [`DECISION.md`](DECISION.md): 맨 앞에 한 페이지 요약, 이어서 결정 기록
- 소스: `src/daemon`(C++·eBPF), `src/monitor`(Rust), `src/proto`(데몬 API 계약)
