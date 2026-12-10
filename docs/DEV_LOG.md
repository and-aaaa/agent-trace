# DEV_LOG

> 경로 표기: 2026-12-09 소스 이동(DEC-021) 이전 항목의 `daemon/`·`monitor/`·`proto/` 경로는 당시 경로다. 지금은 모두 `src/` 아래에 있다.

## 2026-12-09 — 저장소·명세 확인, FEAT-001 초안 작성(중단), FEAT-000 준비

### 목표
- PRD(agent-trace-PRD-en-comprehensive.pdf v3.0, agent-trace_PRD.pdf 한국어 요약판)와 저장소 상태 확인
- FEAT-000 환경 확인 준비, FEAT-001 eBPF 부착/exec 테스트 준비
- 사용자 지시(2026-12-09)로 FEAT-001 추가 구현은 **중단**. Ubuntu(WSL 2) 환경 확인 후 재개.

### 확인한 사실 (근거 있음)
| 항목 | 결과 | 확인 방법 |
|---|---|---|
| 저장소 내용 | PDF 2개뿐. `docs/`, `proto/`, `CLAUDE.md`(root/daemon/monitor), `packaging/`, 코드, git 없음 | `ls -la`, `find` |
| 호스트 OS | Windows 11 Home 10.0.26300, x64, i5-14450HX, RAM 15.6 GB, HypervisorPresent=True | `Get-CimInstance` |
| WSL | **미설치** ("Linux용 Windows 하위 시스템 설치되어 있지 않습니다") | `wsl.exe -l -v` |
| Windows측 도구 | git, ssh 있음. cargo/rustc/clang/gcc/make/protoc/docker 없음 | `Get-Command` |
| Linux 커널·BTF·도구 버전 | **미확인** (Linux 환경 없음) | — |

### PDF ↔ 저장소/환경 충돌
1. PRD Constraints: "owner's development environment (WSL2, kernel 6.18) exposes BTF" ↔ 이 PC에 WSL 없음.
2. PRD 7.1/Appendix C/CON-daemon-api: `proto/agenttrace/v1/daemon.proto`가 규범(normative), PDF는 "Abridged excerpt" ↔ `proto/` 없음. 원본 9개 문서는 "docs.zip"으로 제공되었다고 하나 폴더에 없음.
3. FEAT-000 Acceptance의 `protoc -I proto ... daemon.proto ...` 검사는 proto가 없어 수행 불가 → FEAT-000은 proto 항목 때문에도 완료 불가.
4. 모듈 스펙의 코딩 규칙은 `daemon/CLAUDE.md`, `monitor/CLAUDE.md`, root `CLAUDE.md`에 있다고 하나 파일 없음.
5. 사용자 요청 문서 `docs/DEV_LOG.md`, `docs/DECISIONS.md`는 FEAT-001 Scope Lock 경로 밖 → 사용자 지시로 작성(PRD 위반 아님을 명시해 둠).

### 변경 파일
| 파일 | 상태 | 비고 |
|---|---|---|
| `.git/` | 신규 | `git init -b main` 후 `feature/001-daemon-build-skeleton` 체크아웃. **커밋 없음** |
| `.gitmodules` | 신규(staged) | libbpf, bpftool submodule 정의 |
| `daemon/external/libbpf` | gitlink(index만) | 아래 "submodule 고정" 참조 |
| `daemon/external/bpftool` | gitlink(index만) | 아래 참조 |
| `daemon/lib/common/{error.h,error.cpp,expected.h,log.h,log.cpp}` | 신규, 미빌드 | Error / Expected<T> / log_* |
| `daemon/src/bpf/exec_count.bpf.c` | 신규, 미빌드 | sched_process_exec per-TGID 카운트 |
| `daemon/src/probes/exec_count_probe.{h,cpp}` | 신규, 미빌드 | skeleton RAII 소유, load/attach, map 조회 |
| `daemon/src/main.cpp` | 신규, 미빌드 | --version / usage(2) / attach 후 SIGINT·SIGTERM 대기 |
| `daemon/tests/unit/common_test.cpp` | 신규, 미빌드 | Error·Expected·log 단위 테스트 |
| `daemon/tests/privileged/exec_count_test.cpp` | 신규, 미빌드 | /bin/true 자식 exec count == 1, root 아니면 실패 |
| `docs/DEV_LOG.md`, `docs/DECISIONS.md` | 신규 | 이 기록 |

**미작성 (FEAT-001 남은 범위):** `daemon/Makefile`(버전 헤더 `agent_traced_version.h` 생성 포함), 최상위 `Makefile`, `daemon/.clang-format`, `daemon/.clang-tidy`, `.gitignore`, `.github/workflows/ci.yml`, README "Build" 섹션, `docs/reports/001-daemon-build-skeleton.md`.

### submodule 고정 (확인 전 상태)
| 경로 | 태그 | 가리키는 commit | 태그 종류 |
|---|---|---|---|
| daemon/external/libbpf | v1.8.0 | 85c0d575a447651bbeb8e2376eacd64c30dce9a6 | lightweight |
| daemon/external/bpftool | v7.8.1 | 0711105b503c2fd37ac7a219163fb488b3b59d88 (태그 객체 648bf5c8…) | annotated |

- 선정 근거: FEAT-001 Scope "each pinned to its latest release tag". 2026-12-09에 `git ls-remote --tags`로 `vX.Y(.Z)` 형식 태그를 버전 정렬해 최신값 선택 (libbpf: …v1.6.3, v1.7.0, v1.8.0 / bpftool: …v7.7.0, v7.8.0, v7.8.1).
- 등록 방식: `git update-index --add --cacheinfo 160000,<sha>,<path>` — index에만 기록, 체크아웃하지 않음(`git status`에 `AD`로 표시되는 것이 정상).
- **확인되지 않은 것:** GitHub Releases 페이지의 "latest release"와 태그 최신값이 같은지, bpftool v7.8.1의 내장 libbpf submodule이 정상 초기화되는지, 두 버전이 Ubuntu 24.04 툴체인에서 빌드되는지, CO-RE 로드가 실제 커널에서 되는지.

### 내부 구현 선택 (되돌리기 쉬움, 기록만)
- `tp_btf/sched_process_exec` 사용: BTF 기반 tracepoint라 tracefs 마운트에 의존하지 않음. BTF는 PRD상 필수이므로 새 요구조건 아님. 실패 시 `tracepoint/sched/sched_process_exec`로 교체 가능.
- agent-traced는 libbpf 자체 로그를 끔: 계약의 "startup failure → 한 줄 `agent-traced: error:`"를 지키기 위함. privileged 테스트에서는 켬.
- BPF LICENSE 문자열 `"Dual BSD/GPL"`은 임시값(프로젝트 라이선스 미정 → DECISIONS P-6).
- `Error::from_errno`는 음수(libbpf의 -errno)를 양수로 정규화, 카테고리 기본값 io(세 번째 인자로 변경 가능).

### 실행한 명령과 결과
| 명령 | 결과 |
|---|---|
| `wsl.exe -l -v` | WSL 미설치 |
| `pdftotext -layout`, PyMuPDF 텍스트 추출 | 영문 58쪽, 한국어 15쪽 판독 |
| `git ls-remote --tags` (libbpf, bpftool) | 위 표 |
| `git init`, `git update-index --cacheinfo` | 성공, 커밋 없음 |

### 실행하지 않은 테스트와 이유
- 빌드, `make test`, `make build-tests`, fmt/lint: Makefile 미작성 + Linux 툴체인 없음.
- `sudo make test-privileged`, `sudo build/daemon/agent-traced`: 사용자가 실행할 특권 테스트, Linux 환경 없음.
- FEAT-000 검사 전부: WSL 미설치.

### 다음 완료 기준
1. (사용자) WSL 2 + Ubuntu 24.04 설치, 커널·BTF 확인 결과 공유.
2. FEAT-000: 도구 설치(사용자 sudo) 및 버전 확인. proto 검사 항목은 P-2 결정 전까지 보류로 표기.
3. FEAT-001 재개 후 세 단계를 따로 보고: (a) 빌드 성공 (b) 실제 eBPF 부착(`probes attached`) (c) exec 이벤트 관측(privileged test에서 count == 1).

## 2026-12-09 — FEAT-000 1단계: WSL 2 / 커널 / BTF 확인

### 목표
사용자가 설치한 WSL 2 + Ubuntu 24.04가 PRD 기준선(Linux, kernel 5.15+, BTF)을 만족하는지 비특권 명령으로 확인.

### 실행 명령과 결과 (모두 일반 사용자 `dev`, uid 1000, sudo 미사용)
| 확인 | 명령 | 결과 | 판정 |
|---|---|---|---|
| WSL | `wsl -l -v`, `wsl --version` | Ubuntu-24.04 VERSION 2, WSL 3.0.5.0, 커널 6.18.58.1-1 | 충족 |
| OS | `/etc/os-release` | Ubuntu 24.04.5 LTS, VERSION_ID 24.04 | 충족 |
| 아키텍처 | `uname -m` | x86_64 | 충족(릴리스 대상과 동일) |
| 커널 | `uname -r` | 6.18.58.1-microsoft-standard-WSL2 | 충족(≥5.15, PRD 기재 6.18과 일치) |
| BTF | `ls -l /sys/kernel/btf/vmlinux` | 존재, 0444 root, 6,037,569 B | 충족 |
| 커널 설정 | `zcat /proc/config.gz \| grep ...` | BPF, BPF_SYSCALL, BPF_JIT, BPF_EVENTS, DEBUG_INFO_BTF, KPROBES, BPF_LSM, FTRACE, FUNCTION_TRACER, DYNAMIC_FTRACE_WITH_DIRECT_CALLS, IKCONFIG_PROC 모두 `=y` | 충족 (fentry 전제 조건도 설정상 존재) |
| tp_btf 대상 | `grep -c -a btf_trace_sched_process_{exec,fork,exit} /sys/kernel/btf/vmlinux` | 각 1 | 타입 이름 존재(부착 가능성은 미검증) |
| 기타 | unprivileged_bpf_disabled | 2 (일반 사용자 BPF 불가 → 데몬 root 필요, 설계와 일치) | 기록 |
| 기타 | PID 1, mount | systemd, tracefs `/sys/kernel/tracing` 마운트됨 | 기록 |
| 자원 | nproc / free / df | 16 CPU, 7.6 GiB RAM, 955 GB 여유 | 기록 |
| 도구 | `command -v ...` | git만 있음. make, gcc/g++, clang, llvm, clang-format/tidy, bear, pkg-config, protoc, grpc_cpp_plugin, cargo, rustc, dx 없음 | **미충족 → 설치 필요(사용자 sudo)** |
| apt 후보 | `apt-cache policy` | g++ 13.2.0, libsqlite3-dev 3.45.1, libelf-dev 0.190만 보임. clang·clang-tidy·gRPC·toml++·gtest·bear 후보 없음 | `apt update` 전이라 universe 목록 없음 → 판단 보류 |

### 참고: 실행 방법 메모
- Git Bash에서 `wsl.exe ... bash -c '...$var...'`는 변수가 소실됨 → 스크립트 파일 + `MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash /mnt/c/...` 로 실행.

### 미실행 / 다음 완료 기준
- `sudo apt-get update` 및 패키지 설치(사용자). 이후 도구 버전표 작성, `pkg-config --exists grpc++ protobuf sqlite3 gtest_main` 확인.
- protoc 스키마 검사: proto 없음(P-2) → 보류.
- clang-tidy 버전(P-5): apt update 후 후보 버전 확인하여 결정 요청.

## 2026-12-09 — FEAT-000 도구 버전, 작업 사본 이전, FEAT-001 빌드·일반 권한 테스트

### 작업 사본 이전 (D-3)
- `cp -a /mnt/c/Users/ASUS/OneDrive/Desktop/Work/agent-trace ~/agent-trace` (대상이 없음을 먼저 확인). OneDrive 원본은 이후 수정하지 않음.
- 복사 직후 `git diff --summary`: `.gitmodules` mode 100644→100755 1건 → 그 파일만 `chmod 644`. `git diff --cached --summary`는 원본과 동일(.gitmodules 100644, gitlink 2개 160000).
- 추적되지 않는 파일은 drvfs에서 온 0777 그대로(스크립트 없음, Git 모드 기록 없음). 첫 `git add` 전에 처리 필요.
- 편집 경로: Claude는 Windows scratchpad `stage/`에서 편집 → `push.sh`로 `~/agent-trace`에 복사(신규 0644, 기존 파일은 모드 유지). 빌드·테스트는 WSL `~/agent-trace`에서만 실행.
- `git submodule update --init --recursive`: libbpf v1.8.0(85c0d57), bpftool v7.8.1(0711105), bpftool 내장 libbpf도 85c0d57(v1.8.0)으로 우리 libbpf와 동일 commit.

### FEAT-000 도구 버전 (실측, 일반 사용자)
| 도구/패키지 | 버전 |
|---|---|
| GNU Make | 4.3 |
| g++ | 13.3.0 (Ubuntu 13.3.0-6ubuntu2~24.04.1) |
| clang / clang-format / clang-tidy / llvm-strip | 18.1.3 (1ubuntu1) |
| bear | 3.1.3 |
| pkg-config | 1.8.1 |
| protoc (libprotoc) / protobuf | 3.21.12 |
| grpc++ / protobuf-compiler-grpc | 1.51.1 / 1.51.1-4.1build5 |
| sqlite3 | 3.45.1 |
| gtest / gtest_main | 1.14.0 |
| libelf / zlib / libcap / tomlplusplus | 0.190 / 1.3 / 2.66 / 3.4.0 |
- `pkg-config --exists grpc++ protobuf sqlite3 gtest_main`: OK.
- apt 후보: clang-tidy-19 1:19.1.1-1ubuntu1~24.04.2, clang-tidy-20 1:20.1.2-0ubuntu1~24.04.3 (Ubuntu 공식 noble 저장소).
- `std::expected` 실험: g++ 13 `-fsyntax-only` OK. clang++ 18은 `error: use of undeclared identifier 'std'` (clang 18 `__cpp_concepts`=201907L, libstdc++ 13 `<expected>`는 202002L 요구). clang-tidy 18 동일 오류.
- protoc 스키마 검사: proto 재구성(D-2) 전이라 미실행.

### FEAT-001 결과 (일반 사용자 dev, sudo 미사용)
| # | 명령 | 종료 코드 | 결과 |
|---|---|---|---|
| 1 | `make clean; make V=1` | 0 | 경고 0건(우리 코드·외부 모두). `-pedantic -Werror`는 우리 코드에만, libbpf/skel/gen은 `-isystem` |
| 2 | 두 번째 `make` | 0 | 재빌드 없음(top-level의 `make -C daemon` 한 줄만 출력) |
| 3 | `touch lib/common/log.h; make` | 0 | 그 헤더를 포함하는 main.o, log.o만 재컴파일 후 재링크 |
| 4 | `make test` | 0 | 9/9 통과 (Error 5, Expected 3, Log 1) |
| 5 | `make build-tests` | 0 | `build/daemon/tests/privileged_tests` 생성 |
| 6 | `make fmt-check-daemon` | 2 → 수정 후 0 | exec_count.bpf.c 주석 앞 공백 2곳 수정 |
| 7 | `build/daemon/agent-traced --version` | 0 | `agent-traced 0.0.0-dev` (커밋 없음 → fallback) |
| 8 | `build/daemon/agent-traced` (일반 사용자) | 1 | `agent-traced: error: cannot load the BPF programs (agent-traced must run as root): Operation not permitted` 한 줄 |
| 9 | `build/daemon/agent-traced --bogus` | 2 | usage 한 줄 |
| 10 | `make test-privileged` (일반 사용자) | 2 | 의도대로 FAILED(geteuid != 0) — 거짓 통과 없음 |
| 11 | `find build -user root` | — | 출력 없음 |
| 12 | `make lint-daemon` (clang-tidy 18) | 2 | `no template named 'Expected'` 등 clang-diagnostic-error 연쇄 → P-5. 그 외 `bugprone-narrowing-conversions` 1건(exec_count_probe.cpp:67)은 Expected 해석 실패에서 파생된 것으로 보이나 clang-tidy 19에서 재확인 필요 |
| 13 | lint 후 `make` | 0 | 정상 |
- 수정 사항: make가 중간 산출물 `exec_count.bpf.o`를 지워 매번 재빌드되던 문제 → `.SECONDARY: $(BPF_OBJS)` 추가.

### 구분 보고
- (a) 빌드 성공: **확인됨** (위 1–5).
- (b) 실제 eBPF 부착: **미확인** — 사용자 sudo 실행 대기.
- (c) exec 이벤트 관측: **미확인** — 사용자 `sudo make test-privileged` 대기.

### 미작성 / 미실행
- `.github/workflows/ci.yml`, README "Development environment"/"Build" 섹션, `docs/reports/001-daemon-build-skeleton.md`: P-5 결정(apt 명령에 clang-tidy-19 포함 여부) 후 작성.
- `make lint-daemon` 통과: P-5 결정 후.

### 결정 반영 (같은 날)
- D-2(proto는 PDF에서 재구성), D-3(작업 사본 = WSL ~/agent-trace), D-4(clang-tidy-19, A안)를 DECISIONS.md에 기록. DEV_LOG·DECISIONS는 WSL 사본이 복사 이후 변경되지 않았음을 `cmp`로 확인한 뒤 추가분만 병합.

## 2026-12-09 — FEAT-001 특권 테스트 실패 분석 (exec count 기대 1, 실제 0)

### 사용자 실행 결과
- `cd ~/agent-trace && sudo make test-privileged` → `ExecCountProbeTest.RecordsExactlyOneExecForTrueChild` FAILED: 기대값 1, 실제값 0. (사용자 보고)

### 단계별 좁히기 (일반 권한으로 코드·환경 확인)
| 단계 | 판정 | 근거 |
|---|---|---|
| 프로브 로드·부착 | **성공으로 판단** | 테스트는 `ASSERT_TRUE(probe.has_value())` 이후 fork/waitpid/count 조회까지 진행해 마지막 `EXPECT_EQ`에서 실패. 로드·부착 실패였다면 앞 ASSERT에서 중단됨 |
| /bin/true 실행 | 성공 | `ASSERT_EQ(WEXITSTATUS(status), 0)` 통과 후 count 단계 도달 |
| 카운터 조회 | 오류 없음 | `ASSERT_TRUE(child_count.has_value())` 통과 → lookup이 ENOENT(→0)를 돌려줌, 즉 **조회한 키가 map에 없음** |
| exec 관측(키 불일치) | **유력 원인** | 아래 PID namespace 근거 |

### PID namespace 근거
- `readlink /proc/self/ns/pid` = `pid:[4026532215]`. 커널 초기 PID namespace inode는 고정값 4026531836(PROC_PID_INIT_INO) → WSL Ubuntu는 **초기 namespace가 아닌 하위 PID namespace**에서 실행(PID 1 = systemd, NSpid 1).
- BPF `bpf_get_current_pid_tgid()`는 초기 namespace 기준 TGID를 반환. 테스트는 `fork()`가 돌려준 namespace 내부 PID로 조회 → 키 불일치로 0.
- 대조군 `exec_count(getpid()) == 0`은 같은 이유로 항상 0이 되어 구분력이 없었음(테스트 설계 한계로 기록).
- 아직 **가설**: BPF가 기록한 실제 키를 보지 못함. bootstrap bpftool은 map 덤프 미지원(`command 'map' is not supported in bootstrap mode`). 사용자 tracefs 확인 명령으로 확정 예정.
- 관련 사실: `bpf_get_ns_current_pid_tgid` 헬퍼가 커널 BTF와 libbpf v1.8.0 `bpf_helper_defs.h`(helper 120)에 존재.

### PRD와의 관계 (결정 필요, 임의 확정하지 않음)
- CON-daemon-api: ProcessRef의 PID는 "/proc/<pid>/stat ... (host PID namespace)", product.md Non-goals: "only processes in the host PID namespace are supported". 한편 product.md Constraints는 사용자 개발 환경을 WSL2로 명시. WSL2에서는 사용자가 보는 "호스트" PID namespace와 커널 초기 namespace가 다름 → 해석 결정 필요(DECISIONS P-10).
- 기대값 1은 유지. 코드 수정은 P-10 결정 후.

## 2026-12-09 — D-5 적용: PID namespace 기준 TGID로 exec_count 수정

### 변경
- `daemon/src/bpf/exec_count.bpf.c`: `bpf_get_current_pid_tgid()` → `bpf_get_ns_current_pid_tgid(pidns_dev, pidns_ino, ...)`. `const volatile` rodata `pidns_dev`/`pidns_ino` 추가. 데몬 namespace 밖 task는 세지 않음.
- `daemon/src/probes/exec_count_probe.{h,cpp}`: load 전에 `/proc/self/ns/pid`를 stat해 inode와 커널 내부 dev_t 인코딩(major<<20|minor)을 rodata에 설정. stat 실패 시 io 오류.
- 테스트 기대값 1은 변경하지 않음.
- 선택 이유: `ns_match()`는 커널 내부 dev_t와 비교하므로 stat()의 st_dev를 그대로 넘기면 안 됨(이 환경은 dev=4 → major 0이라 결과 동일하지만 일반화를 위해 변환).

### 실행 결과 (일반 사용자)
| 명령 | 종료 코드 | 결과 |
|---|---|---|
| `make` | 0 | 경고 없음. skeleton에 `pidns_dev`, `pidns_ino` rodata 생성 확인 |
| `llvm-objdump -d exec_count.bpf.o \| grep -c 'call 0x78'` | — | 1 (helper 120 = get_ns_current_pid_tgid 호출 1곳) |
| `make test` | 0 | 9/9 통과 |
| `make build-tests` | 0 | 특권 테스트 재빌드 |
| `make fmt-check-daemon` | 2 → 0 | `struct stat ns_stat {};` 형식 1건 `clang-format -i`로 수정 |
| `stat /proc/self/ns/pid` | — | dev=4, ino=4026532215 |
| `find build -user root` | — | 출력 없음 |

### 의도하지 않은 권한 변화 (보고)
- `/add-dir`(UNC) 경로로 편집한 파일은 0777 → 0644로 바뀜: `daemon/src/bpf/exec_count.bpf.c`, `daemon/src/probes/exec_count_probe.cpp`, `daemon/src/probes/exec_count_probe.h`, `docs/DECISIONS.md`. (`docs/DEV_LOG.md`는 `cat >>`로 덧붙여 0777 유지 — 단, 이 정정 편집 후 상태는 아래 확인 참고.) 모두 앞서 644 변경을 제안한 일반 소스·문서 목록에 있던 파일. 권한 변경 보류 지시와 어긋나므로 되돌리지 않고 사용자 판단 대기.

### 미확인
- (b) 실제 부착, (c) exec 관측: 사용자 tracefs 진단 + `sudo make test-privileged` 재실행 대기.

## 2026-12-09 — 제출 양식 반영: PRD.md, DECISION.md, README.md, CLAUDE.md

### 목표
확정된 과제 제출 양식에 맞춰 루트 문서 4개를 준비한다. exec 수집 재검증(사용자 특권 테스트)은 별도로 유지.

### 변경 파일
| 파일 | 내용 |
|---|---|
| `PRD.md` (신규) | `agent-trace-PRD-en-comprehensive.pdf`(SHA-256 0710a359…9a23) 변환본. 머리말에 출처·도구·방식·한계 표시 |
| `DECISION.md` (신규) | `docs/DECISIONS.md` 내용을 DEC-001~023으로 이관 + 새 항목(DEC-002, 008~016, 021~023). D-/P-/C- 대응표 포함 |
| `docs/DECISIONS.md` | 맨 위에 "이관됨" 안내 1단락만 추가(내용 보존) |
| `README.md` | PRD 대비 구현·미구현 표, 실제 재현한 명령과 결과로 재작성 |
| `CLAUDE.md` (신규) | 이 과제의 작업·기록 규칙 |
| `daemon/Makefile`, `daemon/src/bpf/exec_count.bpf.c` | 주석의 결정 참조를 `DECISION.md DEC-006/DEC-005`로 변경(WSL `sed -i`, 모드 유지 확인) |

### PRD.md 변환 방법과 검증
- 도구: Windows Python 3.11 + PyMuPDF 2.2, 스크립트 `pdf2md.py`(scratchpad, 저장소에 넣지 않음). 페이지별로 텍스트 블록과 `find_tables()` 표를 세로 위치 순으로 출력, 고정폭 블록은 코드 블록, 큰 글꼴은 제목.
- 제거: 반복 머리글 "AGENT-TRACE / COMPREHENSIVE AI IMPLEMENTATION SPECIFICATION", 바닥글 "Version 3.0 • N"(페이지 표시는 `<!-- page N -->`로 유지).
- 과정상 수정: (1) 머리글의 공백 폭이 달라 남음 → 정규식 `\s*`로 수정 (2) sed로 정규식을 고치다 백슬래시가 사라져 머리글·바닥글 58개씩 남은 판이 한 번 WSL에 복사됨 → 스크립트 수정 후 재생성해 덮어씀(직전에 Claude가 만든 파일) (3) 바닥글 구분자가 `•`(U+2022)여서 정규식에 추가.
- 검증: PDF `get_text()`의 영숫자 단어(머리글·바닥글 제외) 24,664개 대비 PRD.md 누락 0. 추가분은 페이지 표시(`page` 57)와 코드 블록 표시(`text` 28) 등 변환 표식뿐.
- 한국어 요약판(agent-trace_PRD.pdf, SHA-256 7bae4e37…3d88)은 변환하지 않음(DEC-016, 사용자 확인 필요).

### 미실행 / 대기
- 특권 재검증: 사용자 tracefs 진단(버퍼 보존 방식) + `sudo make test-privileged`.
- clang-tidy-19 설치 후 lint.
- 결정 대기: DEC-004, 012, 017~023.

## 2026-12-09 — FEAT-001 특권 재검증 통과 (사용자 실행)

### 사용자 실행 결과 (`~/agent-trace`, sudo)
| 명령 | 결과 |
|---|---|
| `sudo make test-privileged` | `ExecCountProbeTest.RecordsExactlyOneExecForTrueChild` OK (25 ms), `[  PASSED  ] 1 test.` — 기대값 1 유지 |
| `sudo build/daemon/agent-traced` | `agent-traced: info: probes attached` → Ctrl-C → `agent-traced: info: SIGINT received, exiting`, `echo $?` = 0 |

### 구분 보고
- (a) 빌드 성공: 검증됨(이전 항목).
- (b) 실제 eBPF 부착: **검증됨** — `tp_btf/sched_process_exec` 부착 로그, 정상 종료 exit 0.
- (c) exec 이벤트 관측: **검증됨(FEAT-001 범위)** — /bin/true 자식 TGID의 exec count == 1, 테스트 프로세스 자신은 0.
- 세션 단위 실제 이벤트 수집(ring buffer, SQLite, 세션)은 아직 없음 — FEAT-003 이후.

### 확인하지 못한 것
- tracefs 진단(원인 확정) 결과는 받지 않음 → 원인은 D-5/DEC-005 수정 후 통과로 **간접** 확인.
- 특권 실행 후 `find build -user root` 결과 미수신 → 다음 항목에서 확인됨(출력 없음).
- `make lint-daemon`(clang-tidy-19 설치 대기), CI 실행(원격 없음).

### 반영
- DECISION.md DEC-005, DEC-010 Verification 갱신. README FEAT-001 상태와 특권 명령 결과 갱신.

## 2026-12-09 — FEAT-001 남은 확인 + proto·범위 결정 반영

- 사용자 실행: 특권 실행 후 `~/agent-trace`에서 `find build -user root` → 출력 없음. FEAT-001 acceptance("after it, find build -user root prints nothing") **검증됨**.
- tracefs 진단은 생략(사용자 결정). PID 원인은 수정 후 테스트 통과로 간접 확인한 상태로 유지.
- FEAT-001 남은 항목: `make lint-daemon`(clang-tidy-19 설치 대기), CI 실행(원격 없음).
- DECISION.md: DEC-004 일부 승인(C-1, C-4 일부, C-5, C-6 일부, C-10~12), DEC-017 1단계 = RUN 통합 흐름. 완료 기준: 실제 실행 이벤트를 세션에 저장 → 로컬 대시보드 확인 → 종료한 세션 재조회.

## 2026-12-09 — DEC-017 1단계(RUN) 데몬 쪽 구현

### 목표
실제 실행 이벤트를 세션에 저장하고 API로 다시 읽는 데몬 쪽 경로: proto → BPF 프로세스 훅 → 세션 레지스트리 → SQLite → gRPC(Unix 소켓, SO_PEERCRED).

### 변경 파일
| 파일 | 내용 |
|---|---|
| `proto/agenttrace/v1/daemon.proto` | 재구성 계약(DEC-003/004 승인분). 호환성 미검증 명시, 후속 번호(Event 20–23, 30–33, EventFilter 6) 비움 |
| `proto/google/rpc/{status,error_details}.proto`, `proto/google/LICENSE`, `proto/README.md` | googleapis `c31bac38…` 원본, SHA-256·출처·Apache-2.0 기록(NOTICE 없음 확인: HTTP 404) |
| `daemon/lib/kernel_abi/kernel_events.h` | 커널↔사용자 공간 이벤트 구조체 |
| `daemon/src/bpf/process.bpf.c` | `tp_btf/sched_process_fork/exec/exit`, `members`·`drops`(per-CPU)·`events`(16 MB ring buffer) |
| `daemon/src/probes/process_probe.*` | 스켈레톤, ring buffer poll, 멤버십·손실 맵 |
| `daemon/lib/enrich/strings.*` | `\xHH` 이스케이프, argv 분리, 마스킹(REQ-STORE-3 + DEC-026), 셸 split/join |
| `daemon/lib/store/{glob,store,writer}.*` | 글롭, SQLite 스키마·쿼리·페이징, 배치 writer |
| `daemon/lib/session/{registry,procfs}.*` | 세션 수명주기, 프로세스 테이블, seq, 손실, UUIDv7, /proc 읽기 |
| `daemon/src/api/service.*` | 승인된 6개 RPC, ErrorInfo 오류, Unix 소켓 리스너(SO_PEERCRED → fd별 UID) |
| `daemon/src/main.cpp` | `--socket`, `--db`, PID 파일, 시작 시 INTERRUPTED 처리, 종료 처리 |
| `daemon/Makefile` | protoc 생성 규칙(생성 코드는 경고 끔), libcore/libproto, grpc++/protobuf/sqlite3 링크, BPF `-Ilib` |
| `daemon/tests/unit/{enrich,store,registry,api}_test.cpp`, `test_support.h` | 단위·소켓 통합 테스트 |
| `daemon/tests/privileged/process_test.cpp` | 실제 커널 이벤트 RUN 세션 테스트(사용자 실행) |

### 실행 결과 (일반 권한)
| 명령 | 결과 |
|---|---|
| `make` | exit 0, 경고·오류 0 |
| `make build-tests` | exit 0 |
| `make test` | `[  PASSED  ] 39 tests.` |
| `make fmt-check-daemon` | exit 0(`make fmt-daemon` 적용 후) |
| `build/daemon/agent-traced` (비root) | 오류 1줄, exit 1 |
| `agent-traced --bogus` / `--socket`(값 없음) | exit 2 |
| `agent-traced --version` | exit 0 |

- ListEvents 승인 조건 검증(`store_test.cpp`): `seq > after_seq`만 반환; 페이지 크기 1/4/5/23/100 무필터, 1/2/3/8/100 필터(type+path_glob)에서 "마지막 seq + has_more" 방식으로 끝까지 읽었을 때 중복·누락 없음; Loss는 어떤 필터에도 포함; 일치 건수가 페이지 크기의 배수일 때 빈 페이지 없음.
- 소켓 통합 테스트(`api_test.cpp`): 실제 Unix 소켓 + SO_PEERCRED UID, NOT_OWNER/SESSION_NOT_FOUND/INVALID_ARGUMENT/PROCESS_IDENTITY_MISMATCH가 `google.rpc.ErrorInfo`(domain agenttrace)로 전달, StreamEvents가 진행 중 이벤트를 받고 세션 종료 후 OK로 끝남, 종료 세션 재조회(GetSession/ListEvents) 가능.
- 과정 중 수정: `kernel_events.h` 첫 줄 주석의 `/*` 중첩(-Werror=comment); 마스킹 테스트 기대값 1건(소문자 뒤 AWS 키는 마스킹하는 것이 맞음 → 대문자 연속 사례로 교체); `sh -c` 문자열 안 비밀값 미마스킹 발견 → DEC-026.

### 미실행 / 대기
- 특권: `sudo make test-privileged`(새 `ProcessProbeTest.RunSessionRecordsTheProcessTree` 포함), `sudo build/daemon/agent-traced` 실제 기동. BPF verifier 통과 여부는 이 실행에서 처음 확인된다.
- monitor(Rust `agent-trace run`, `monitor`, 대시보드): DEC-019(버전), DEC-028(GetDaemonStatus) 결정 대기. Rust 도구 미설치.
- `make lint-daemon`: clang-tidy-19 설치 대기.

## 2026-12-09 — 1단계 특권 테스트 통과 (사용자 실행)

`~/agent-trace`에서 `sudo make test-privileged`:

| 테스트 | 결과 |
|---|---|
| `ExecCountProbeTest.RecordsExactlyOneExecForTrueChild` | OK (27 ms) |
| `ProcessProbeTest.RunSessionRecordsTheProcessTree` | OK (62 ms) |
| 합계 | `[  PASSED  ] 2 tests.` |

실제 커널에서 확인된 것(ProcessProbeTest 단언 기준):
- `process.bpf.c`의 세 프로그램(`tp_btf/sched_process_fork/exec/exit`)이 WSL 2 kernel 6.18 verifier를 통과해 로드·부착됨.
- RUN 세션: 일시정지한 자식을 StartSession으로 등록 → 해제 후 실행된 이벤트가 seq 1–5로 기록. (1) 루트의 exec `/bin/sh`가 세션의 첫 프로세스 이벤트(REQ-SESS-1), 루트 ProcessRef가 /proc 값과 일치 (2) 하위 프로세스 생성(부모 = 루트) — 멤버십이 fork로 상속됨 (3) 하위 프로세스 exec `/bin/true`, argv `--token=***`로 마스킹 (4) 하위 종료 코드 0 (5) 루트 종료 코드 3.
- 세션이 마지막 프로세스 종료로 ENDED, event_count 5, 손실 0, incomplete false. command_line 마스킹 확인.
- 이 테스트는 레지스트리까지(저장소·gRPC 제외)를 실제 커널로 검증. SQLite 저장과 소켓 API는 단위·통합 테스트(일반 권한)로 검증됨. 데몬 실제 기동(소켓 리스닝·종료)은 사용자가 별도 확인 예정.

## 2026-12-09 — 새 데몬 실제 기동·종료 확인 (사용자 실행) + 일반 권한 확인

사용자 실행(`~/agent-trace`, sudo):
| 명령 | 결과 |
|---|---|
| `sudo make test-privileged` | 2개 통과(위 항목과 같은 결과) |
| `sudo build/daemon/agent-traced` | `agent-traced: info: probes attached; listening on /run/agent-trace/agent-trace.sock` |
| Ctrl+C | `agent-traced: info: SIGINT received, exiting`, `echo $?` = 0 |

Claude 일반 권한 확인(종료 후):
- `find build -user root` → 출력 없음.
- `/run/agent-trace/` → 0755 root, **비어 있음**: 종료 시 소켓과 PID 파일이 제거됨(계약 "removes the socket and PID file").
- `/var/lib/agent-trace/` → `drwx------ root root`, 일반 사용자 목록 조회 거부(Permission denied). DB 파일 모드 0600은 일반 권한으로 확인할 수 없음(필요 시 `sudo ls -l /var/lib/agent-trace/`).

미확인: 실행 중 소켓 모드 0666(실행 중 `ls -l` 미수행), 실제 데몬을 통한 RUN 세션(다음 단계: Rust CLI).

## 2026-12-09 — 모니터(Rust CLI·서버·대시보드) 1차 구현, UI 확인(가짜 데몬)

구현(`monitor/` 워크스페이스, DEC-019 버전):
- `daemon-client`: `proto/`에서 tonic 코드 생성(build.rs, 시스템 protoc), Unix 소켓 연결(`AGENT_TRACE_SOCKET`, 기본 `/run/agent-trace/agent-trace.sock`), ErrorInfo reason 해석.
- `api-types`: 내부 HTTP API JSON 타입. `server`: axum, 127.0.0.1 전용, Host 검사·POST Origin 검사, 데몬 미연결 시 503 `DAEMON_UNAVAILABLE`, dx 빌드 결과를 rust-embed로 내장.
- `cli`(`agent-trace`): `run`(PATH 해석 127/126, 데몬 확인 125, 일시정지 helper 등록 후 exec, SIGTERM/SIGHUP 전달, 자식 종료 코드로 종료), `monitor [--port 8730] [--no-open]`, `stop <id>`, `daemon status`.
- `dashboard`: Dioxus 0.7 web. 세션 목록(5초 갱신), 세션 상세 타임라인(활성 세션은 1초마다 ListEvents after_seq로 이어 읽기, 종료 세션은 저장 기록 1회 읽기), 유형·프로세스·경로 필터, 손실 표시, 라이트/다크 테마.
- 시작 전 확인(사용자 요청): `cli/src/main.rs`, `dashboard/src/main.rs`는 `fn main() {}`(13바이트), lib.rs들은 빈 줄(1바이트)뿐인 초기 골격이었음 → 보존할 구현 없음.

빌드·테스트(일반 권한):
| 명령 | 결과 |
|---|---|
| `make` | exit 0, 경고 0. `dx build --platform web --release` 포함(첫 실행 시 dx가 wasm-opt를 GitHub에서 내려받음) |
| `make test` | exit 0, 데몬 40/40, 모니터 Rust 15/15 |
| `make lint-monitor` / `make -C monitor fmt-check` | exit 0 / exit 0 |
| `agent-trace run -- no-such-cmd-xyz` | exit 127 |
| 데몬 없이 `run -- true` / `daemon status` / `monitor` | exit 125 / 3 / 1 |
| `find build -user root` | 출력 없음 |

수정한 빌드 오류: clippy `unnecessary closure`(then → then_some), `collapsible_if`(let-chain), 미사용 의존성 thiserror·anyhow 제거, 최상위 Makefile에 `monitor`가 .PHONY가 아니어서 "up to date"로 건너뜀 → .PHONY 추가. 가짜 데몬 예제의 Event 초기화에 `alerts` 필드 누락 → `..Default::default()`.

UI 확인 — **가짜 데몬, 예시 데이터. 실제 수집 검증 아님**:
- `daemon-client/examples/fake_daemon.rs`(`test-support` feature에서만 빌드, CLI 바이너리에 포함 안 됨)가 고정된 종료 세션 1개·이벤트 5개를 제공.
- 소켓은 `mktemp -d`로 만든 `/tmp/agent-trace-fake.PERwQL/fake.sock`, 모니터는 `127.0.0.1:8731`(`ss`: `127.0.0.1:8731 LISTEN`, pid 59743).
- Windows Chrome에서 `http://127.0.0.1:8731/`: 세션 목록 1행(ended, 5 events, loss none), 상세 페이지에서 exec/process created/exit 5행 타임라인과 마스킹된 `--token=***` 표시 확인.
- 종료: 저장한 PID(59743)가 해당 모니터인지 `/proc/<pid>/cmdline`으로 확인한 뒤 그 PID만 종료 → trap이 가짜 데몬 종료·임시 디렉터리 삭제. 이후 `pgrep` 결과 남은 테스트 프로세스 없음, `/run/agent-trace` 비어 있음.

미확인: 실제 데몬으로 `agent-trace run` → 브라우저 표시, 종료 세션 재열람(사용자 sudo 실행 필요), 필터 UI 조작, 다크 테마 화면.

## 2026-12-09 — DEC-017 1단계 실제 데몬 E2E 검증(RUN → 브라우저 → 재시작 후 재조회)

환경: 사용자가 Ubuntu 창에서 `sudo build/daemon/agent-traced` 실행. Claude는 일반 권한으로 모니터·RUN 실행.
- `agent-trace daemon status` → `daemon running: version 0.0.0-dev, API v1, 0 active session(s), tracing available`, exit 0.
- 실행 중 `ls -l /run/agent-trace/` → `srw-rw-rw- root agent-trace.sock`, `-rw------- root agent-traced.pid` (DEC-027 소켓 0666 확인).
- `agent-trace monitor --no-open` → `dashboard at http://127.0.0.1:8730/`.

RUN(가짜 민감값만 사용):
`agent-trace run -- sh -c 'ls /tmp >/dev/null; /bin/true --token=fake-secret-value; sleep 30; exit 3'`
- 세션 `01a259e2-66e1-7097-b4c9-4a4097c4bba9`, exit 3.
- 저장 기록(API 조회): ended, 11 events, loss none. sh exec / ls created·exec·exit 0 / `/bin/true --token=***` created·exec·exit 0 / sleep created·exec·exit 0 / sh exit 3. `command_line`도 `--token=***`.
- 사용자 확인(Chrome): 상세 화면 이벤트 11건, `/bin/true` 인자 `--token=***` 마스킹, 루트 exit code 3. 데몬 재시작 후 같은 URL 새로고침 → 같은 종료 세션과 이벤트 11건.

발견한 버그와 수정: 위 RUN의 CLI 요약이 `active: 9 events`, `2 processes still running`으로 출력됨(데몬이 마지막 exit 이벤트를 기록하기 전 상태). 원인: 요약 대기 조건이 `live_process_count > 1`이면 바로 멈춤. 수정(`cli/src/run.rs`): 세션이 ACTIVE가 아니거나 루트의 ProcessExit 이벤트가 저장될 때까지 최대 2 s 대기. clippy `clone_on_copy` 수정 후 `make -C monitor lint` exit 0, `make monitor` exit 0, `make test-monitor` exit 0.

최종 빌드 재검증: `agent-trace run -- sh -c '/bin/true --token=fake-secret-value; sleep 1; exit 3'`
→ 세션 `01a259e9-2191-7f06-962a-a81c44abd46b`, 요약 `ended: 8 events, 0 alerts (0 critical), loss: none`, exit 3. 이벤트 8건(`/bin/true --token=***` 포함). `find build -user root` 출력 없음.

데몬 종료 관측(사용자): 이번 종료에서 `SIGINT received, exiting` 메시지와 종료 코드 130 관측. Ctrl+C를 여러 번 눌렀음. 원인은 확인하지 않음(이전 1회 Ctrl+C 종료는 exit 0).

## 2026-12-09 — src/ 이동(DEC-021), 새 복제본 검증, 작업 사본 클린 재빌드

- 체크포인트 커밋 `3b08f13`(이동 전 검증 상태), 이동 커밋 `0706cb1`(`git mv`로 daemon/monitor/proto → src/). 작성자 `and-aaaa <341265261+and-aaaa@users.noreply.github.com>`(`git -c`로만 지정, 설정 변경 없음). PDF 2개 제외, 데몬 소스 7개 `git add --chmod=-x`.
- 새 복제본(`/tmp/agent-trace-clone.J7hmS6`): `git submodule update --init --recursive` exit 0(libbpf v1.8.0, bpftool v7.8.1), `make` exit 0(로그의 "warning" 2건은 crate 이름 `warnings`, `warnings_macro`), `make test` exit 0(데몬 40/40, Rust 15/15), `make fmt-check-daemon`·`make lint-monitor`·`make -C src/monitor fmt-check`·`make build-tests` 모두 exit 0.
- 작업 사본 `~/agent-trace`: `make clean` exit 0(build/ 제거 확인) → `make` exit 0 → `make test` exit 0(40, 15) → `make build-tests` exit 0. 새 바이너리 시각 17:49~17:51, `find build -user root` 출력 없음.
- 이전 모니터 종료: 포트 8730 소유 PID 63577이 이 세션에서 시작한 모니터(명령줄 `build/monitor/agent-trace monitor --no-open`, 실행 파일 `(deleted)` = 이동 전 바이너리, 시작 17:17:58)임을 종료 직전 확인하고 그 PID 하나만 종료. 이후 8730 LISTEN 없음.
- 미실행: 이동 후 빌드의 특권 테스트와 실제 RUN 재확인(사용자 sudo 대기).

## 2026-12-10 — 파일 이벤트·규칙·경고 구현(브랜치 `feature/002-file-alerts`, worktree `~/agent-trace/.wt/alerts`)

목표: 실제 파일 접근 수집 → 저장 전 규칙 평가 → 경고 저장 → 브라우저에서 근거 확인(REQ-FILE-1·2·4·5, REQ-ALERT-1~4, REQ-DASH-4·5). 열기만 한 경우와 실제 읽기 성공을 구분(DEC-030, DEC-039). 검증된 제출본(`feature/001-daemon-build-skeleton`)과 분리(DEC-036).

변경 파일(커밋 `ad88676`):
- proto: 파일 body 4종, Alert 연결, OpenFile/ListOpenFiles(DEC-029, DEC-034).
- eBPF `src/daemon/src/bpf/process.bpf.c`: `fentry/do_sys_openat2` → `fentry/security_file_open`(`bpf_d_path`) → `fexit/do_sys_openat2`(결과), `fentry/__fput`(마지막 close), `fexit` vfs_read/vfs_write/vfs_readv/vfs_writev(핸들별 호출 수·요청·실제 바이트·오류). 맵 `pending_opens`, `open_files`.
- 데몬: `lib/rules/`(TOML, toml++), registry(파일 이벤트, 저장 전 규칙 평가, 1 s 주기 I/O 요약, 세션 종료 시 남은 핸들 정리, 열린 파일 목록), store 스키마 v2(`alerts.description`, 1→2 마이그레이션), ListOpenFiles RPC, `main.cpp`(규칙 로드, `--rules`, DEC-031 로그).
- 기본 규칙 `src/packaging/rules.toml`(REQ-ALERT-4, 9개).
- 모니터: 파일 이벤트 표시, `GET /api/sessions/{id}/alerts`(근거·opened/read 판정, `server/src/evidence.rs`), `GET /api/sessions/{id}/open-files`, 대시보드 경고 카드·심각도 강조·ScopeNote·Open Files, `run` 요약의 critical 수.

일반 권한 빌드·테스트(Claude 실행):
- `make -C src/daemon` exit 0, `make -C src/daemon build-tests` exit 0, `make -C src/daemon test` exit 0 — 58 tests(기존 40 + rules 9, registry 파일 7, store 2).
- `make -C src/daemon fmt` 후 `fmt-check` exit 0.
- `make -C src/daemon lint`: 미검증. clang-tidy-19가 없음(exit 2, `No such file`). clang-tidy-18로는 C++23 `std::expected`를 해석하지 못해 기존 파일까지 오류(DEC-041).
- `make monitor` exit 0, `make test-monitor` exit 0 — 20 tests(기존 15 + evidence 4, api-types 1, format/run 기대값 갱신), `make lint-monitor` exit 0, `make -C src/monitor fmt-check` exit 0.
- 규칙 파일 시작 동작(일반 권한, 임시 소켓·DB): 잘못된 severity → `invalid rules: …/bad.toml:4: severity must be info, warn, or critical` exit 1. TOML 문법 오류 → `…/syntax.toml:1: Error while parsing table header…` exit 1. 파일 없음 → `warn: rules file … not found; risk alerts are disabled (events are still recorded)` 뒤 계속 진행(이후 root가 아니라 BPF 로드 실패). 기본 규칙 → `info: 9 rule(s) loaded from src/packaging/rules.toml`.

특권 테스트(사용자 실행, 2026-12-10, `~/agent-trace/.wt/alerts`, 빌드 `ad88676`): `sudo make test-privileged` → `[  PASSED  ] 5 tests.`
- `ExecCountProbeTest.RecordsExactlyOneExecForTrueChild` OK (8 ms)
- `FileProbeTest.OpenOnlyAndReadAreRecordedAndAlerted` OK (835 ms) — 실제 커널에서:
  - 셸이 `exec 3<`로 `.env`를 열기만 함 → FileOpen(result 0, fd 3) + 경고 `read-dotenv`(critical), 닫을 때 최종 요약 read actual 0 B, FileClose.
  - `cat`이 다른 `.env`를 읽음 → FileOpen + 경고, 최종 요약 read actual = 파일 크기(41 B), errors 0, FileClose.
  - 없는 `.env` → FileOpen result `-ENOENT`, fd -1, path_best_effort, 경고 없음(DEC-037).
  - 세션 ENDED, alert_count 2.
- `FileProbeTest.ReadsAreAggregatedPerHandle` OK (847 ms) — 30 000 B 파일을 4096 B × 10회 read → read calls 10, requested 40 960, actual 30 000(REQ-FILE-2 수용 기준과 같은 값).
- `FileProbeTest.OpenFilesListsAFileOnlyWhileItIsOpen` OK (2916 ms) — 열고 있는 동안 ListOpenFiles 결과에 나오고 닫은 뒤 사라짐(REQ-FILE-4, DEC-034).
- `ProcessProbeTest.RunSessionRecordsTheProcessTree` OK (871 ms) — 파일 이벤트가 섞여도 기존 프로세스 이벤트(마스킹, exit 3) 유지.
- 의미: 새 eBPF 프로그램이 WSL 커널 6.18에서 verifier를 통과해 부착되고(DEC-001 구분 (b)), 실제 파일 이벤트가 관측되고 저장 전 규칙 평가로 경고가 붙음((c)). 예시 데이터가 아닌 실제 커널 이벤트.
- 테스트는 registry까지만 확인한다. SQLite 저장·재조회, 모니터 API, 브라우저 표시는 이 테스트에 포함되지 않음.

미검증(다음 단계):
- 실제 데몬(`--rules src/packaging/rules.toml --db /var/lib/agent-trace/alerts-test.db`)으로 RUN → 브라우저 경고 카드(opened / read 구분, 프로그램·시각·파일·규칙) 확인, 데몬 재시작 후 재조회.
- 기존 RUN 흐름이 새 빌드에서도 유지되는지(브라우저).
- 권한 거부(EACCES) open 결과(REQ-FILE-1 수용 기준 일부) — 특권 테스트 없음.
- `/etc/agent-trace/rules.toml` 기본 경로로의 시작(사용자 요청으로 `/etc`는 이번에 건드리지 않음).
- 이동 후 검증본(`~/agent-trace`)의 `sudo make test-privileged`.
- REQ-ALERT-4 docker.sock 규칙(unix_connect 미수집), REQ-ALERT-5 알림(미구현).

## 2026-12-10 — 실제 데몬 → 경고 → 브라우저 근거 확인, 재시작 후 재조회

환경: 사용자가 `~/agent-trace/.wt/alerts`에서 `sudo build/daemon/agent-traced --rules src/packaging/rules.toml --db /var/lib/agent-trace/alerts-test.db` 실행(`/etc`와 기존 DB는 건드리지 않음). Claude는 일반 권한으로 같은 빌드의 모니터(`build/monitor/agent-trace monitor --no-open`, PID 155491, 127.0.0.1:8730)와 RUN 실행.
- `agent-trace daemon status` → `daemon running: version ad88676, API v1, 0 active session(s), tracing available`, exit 0.
- 테스트 파일: `/tmp/agent-trace-demo/.env`(가짜 값 `API_KEY=fake-value-for-agent-trace-demo`, 40 B).

RUN ① 열기만: `agent-trace run -- sh -c 'exec 3< .env; sleep 3; exit 0'`
- 세션 `01a25d7a-1b6b-7aaa-9a03-bc26a13a838a`, exit 0, 요약 `ended: 79 events, 1 alerts (1 critical), loss: none`.
- `GET /api/sessions/{id}/alerts`: title `Sensitive file opened`, rule `secret-dotenv`(critical), event #6, executable `/usr/bin/sh`, path `/tmp/agent-trace-demo/.env`, access read, fd 3, observed `opened_not_read`, read calls 0 / 0 B, close #77.

RUN ② 읽기: `agent-trace run -- cat .env`
- 세션 `01a25d7a-2761-727e-b1b1-25784efe7657`, exit 0, 요약 `ended: 74 events, 1 alerts (1 critical), loss: none`.
- 경고 근거: title `Sensitive file read`, event #43, executable `/usr/bin/cat`, fd 3, observed `read`, read calls 2 / 40 B, close #45.
- 이벤트 수가 많은 이유: 동적 로더가 공유 라이브러리를 여는 open/close도 실제로 기록됨.

사용자 확인(Chrome): 두 세션의 경고 화면 확인. 같은 테스트 DB로 데몬을 재시작한 뒤에도 ②의 경고와 근거가 그대로 보임(REQ-STORE-1, REQ-ALERT-3 저장·재조회).

검증 결과 정리(실제 이벤트, 예시 데이터 아님): 실제 파일 open → 저장 전 규칙 평가 → 경고 저장 → 브라우저에서 프로그램·시각·파일·열기 모드·관측(열기만/읽기)·규칙 근거 확인 → 재시작 후 재조회. 같은 RUN으로 기존 RUN 흐름(수집·저장·종료 코드·브라우저 조회)도 새 빌드에서 동작.

여전히 미검증: 권한 거부 open(EACCES), `/etc/agent-trace/rules.toml` 기본 경로 시작, 로컬 C++ lint(DEC-041), REQ-ALERT-4 docker.sock, REQ-ALERT-5 알림, 다크 테마에서의 경고 색.

## 2026-12-10 — 제출 브랜치 반영, 제출 사본 클린 재빌드, README 예시 확인

- `feature/001-daemon-build-skeleton`을 `feature/002-file-alerts`로 fast-forward(`a01a38a`). 이전 검증 시점은 로컬 브랜치 `verified/stage1-run`(`4f45a9a`). push 없음.
- `~/agent-trace` 클린 재빌드: `make clean` 0 → `make` 0 → `make test` 0(데몬 58, 모니터 20) → `make build-tests` 0. 버전 `a01a38a-dirty`(dirty = DEC-023 파일 모드 표시 7건, 내용 차이 없음).
- 작업본 모니터 PID 155491: 종료 직전 실행 파일 `/home/dev/agent-trace/.wt/alerts/build/monitor/agent-trace`, 명령줄 `monitor --no-open` 확인 후 그 PID만 종료. 제출 사본 모니터를 PID 170654로 시작.
- 사용자: `~/agent-trace`에서 `sudo build/daemon/agent-traced --rules /tmp/agent-trace-demo/my-rules.toml --db /var/lib/agent-trace/alerts-test.db` → `10 rule(s) loaded`, `probes attached`. (첫 시도는 붙여넣기 줄바꿈으로 `--db` 경로가 빠져 사용법 오류로 끝남; 실행된 것 없음.) 그 전 한 번은 작업본 데몬(`ad88676`)으로 같은 RUN을 했고, 그 결과는 README 근거로 쓰지 않음.
- `agent-trace daemon status` → `version a01a38a-dirty`. 테스트 규칙 `demo-notes`(기본 9개 + 1, warn, `/tmp/agent-trace-demo/notes.txt` 읽기 모드):
  - `agent-trace run -- cat notes.txt` → 세션 `01a25d92-81c9-7364-8a99-c4cd7f7a1d07`, exit 0, `ended: 71 events, 1 alerts (0 critical), loss: none`.
  - `agent-trace run -- sh -c 'cat .env > /dev/null; /bin/true --token=fake-secret-value; exit 3'` → 세션 `01a25d92-8243-7cc0-b9d1-69f7a7941f52`, exit 3, `ended: 145 events, 1 alerts (1 critical), loss: none`.
  - 직전 작업본 데몬 실행에서 경고 근거 API 확인: `demo-notes` warn, `/usr/bin/cat`, 35 B read; `secret-dotenv` critical, 40 B read.
- 제출 사본의 `sudo make test-privileged` 결과는 아직 받지 않음(작업본에서는 5/5 통과).
- README 재작성: 처음 실행하기, 이벤트 한 건의 경로, 수정 시작 파일, 테스트 규칙 예시, REQ별 구현 현황과 증거. README의 명령은 위에서 확인한 것만 사용. `/etc` 설치 명령은 "미확인"으로 표시.

## 2026-12-10 — 제출 사본 특권 테스트 (사용자 실행)

`~/agent-trace`(커밋 `8ecf9d9`의 소스, 빌드는 `a01a38a` 클린 재빌드 — 이후 커밋은 문서만)에서 `sudo make test-privileged` → `[  PASSED  ] 5 tests.`
- ExecCountProbeTest.RecordsExactlyOneExecForTrueChild OK (9 ms)
- FileProbeTest.OpenOnlyAndReadAreRecordedAndAlerted OK (794 ms)
- FileProbeTest.ReadsAreAggregatedPerHandle OK (950 ms)
- FileProbeTest.OpenFilesListsAFileOnlyWhileItIsOpen OK (2827 ms)
- ProcessProbeTest.RunSessionRecordsTheProcessTree OK (839 ms)

이로써 제출 사본에서 빌드, 단위 테스트, 특권 테스트, 실제 데몬 RUN → 경고 → 브라우저 확인이 모두 같은 소스로 확인됨. 보존: 로컬 브랜치 `verified/file-alerts`.

## 2026-12-10 — 데스크톱 알림(REQ-ALERT-5) 호출 경로 (브랜치 `feature/003-notify`)

구현: `src/monitor/cli/src/notify.rs`. `run`은 실행 중 1 s마다, 끝난 뒤 한 번 더 세션의 경고 이벤트를 읽는다. `monitor`는 1 s마다 사용자의 세션을 읽되 시작 전에 있던 경고는 다시 알리지 않는다. critical 경고마다 `notify-send --app-name=agent-trace --urgency=critical "agent-trace: critical alert" "<규칙 설명>\nfile <경로>\nPID <pid>, session <id>\n<대시보드 링크>"`를 호출한다(5 s 제한). 첫 실패에서 경고를 한 번 출력하고 이후 호출을 멈춘다. `AGENT_TRACE_NOTIFY_SEND`로 호출 프로그램 교체(테스트용, DEC-042).

일반 권한 빌드·테스트: `make monitor` 0, `make test-monitor` 0(23 tests: 알림 3개 추가 — critical만 알림, 실패 시 1회 경고 후 중단, 없는/실패/성공 프로그램), `make lint-monitor` 0.

실제 데몬(사용자가 `~/agent-trace`에서 `--rules src/packaging/rules.toml --db /var/lib/agent-trace/alerts-test.db`로 시작, `a01a38a-dirty`)으로 호출 경로 확인(Claude, 일반 권한, 가짜 `.env`):
1. notify-send 없음(WSL에 `libnotify-bin` 미설치 상태 그대로): `agent-trace run -- cat .env` → `warning: desktop notifications are unavailable (cannot run notify-send: No such file or directory (os error 2)); alerts are still recorded and shown in the dashboard` 1줄, 요약 `1 alerts (1 critical)`, exit 0. 수집·경고 저장 계속됨(REQ-ALERT-5 "warn once and continue").
2. 가짜 알림 프로그램(인자를 파일에 기록): `run -- sh -c 'cat .env > /dev/null; exit 4'` → exit 4, 호출 1회. 인자 `--app-name=agent-trace`, `--urgency=critical`, `agent-trace: critical alert`, 본문 `Sensitive file: environment secrets (.env)` / `file /tmp/agent-trace-demo/.env` / `PID 175508, session 01a25d9b-0cab-…` / 링크.
3. `monitor --port 8731`(가짜 알림 프로그램) 실행 중 다른 터미널의 `run -- cat .env`(알림 없는 제출 빌드) → 모니터가 호출 1회, 같은 형식. 테스트 모니터 PID 175512는 확인 후 종료.

알려진 한계: 알림 본문의 대시보드 링크는 기본 포트 8730 고정(`monitor --port`를 바꾸면 맞지 않음).

미확인: 실제 데스크톱 팝업 표시(WSLg에 `libnotify-bin` 설치 필요, 사용자 sudo). 결과는 호출 경로와 별도로 기록한다.

## 2026-12-10 — 데스크톱 알림 실제 화면 표시 시험 (WSLg)

사용자가 `sudo apt-get install -y libnotify-bin` 설치(notify-send 0.8.3). Claude가 일반 권한으로 실행. 환경: `DISPLAY=:0`, `WAYLAND_DISPLAY=wayland-0`, `DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus`.

1. 단독 시험 `notify-send --app-name=agent-trace --urgency=critical "agent-trace test" "Standalone notify-send check (no alert)"`
   → `GDBus.Error:org.freedesktop.DBus.Error.ServiceUnknown: The name org.freedesktop.Notifications was not provided by any .service files`, exit 1.
2. `agent-trace run -- cat .env`(가짜 값, 빌드 `fb46026`) → 세션 `01a25d9d-b739-7b35-b42e-f3147af32cb8`, 경고 1줄 `warning: desktop notifications are unavailable (notify-send failed (exit status: 1): GDBus.Error:…ServiceUnknown…); alerts are still recorded and shown in the dashboard`, 요약 `68 events, 1 alerts (1 critical), loss: none`, exit 0.

구분해 기록:
- 알림 호출(agent-trace → notify-send): 확인됨. 실패 시 1회 경고 후 수집·경고 저장·종료 코드 영향 없음.
- 실제 화면 팝업: 이 WSL 환경에서 표시 불가. 세션 버스에 알림 서비스(`org.freedesktop.Notifications`)가 없어 notify-send 단독으로도 실패. agent-trace와 무관한 환경 제약. 알림 서비스가 있는 Linux 데스크톱에서 실환경 검증 대기(DEC-032).

## 2026-12-10 — 파일 생성·삭제·이름 변경·잘라내기(REQ-FILE-3) (브랜치 `feature/004-file-changes`)

구현: `process.bpf.c`에 fentry/fexit — `do_unlinkat`, `do_rmdir`, `do_mkdirat`, `do_renameat2`, `__x64_sys_truncate`, `__x64_sys_ftruncate`. 경로는 진입 시 `struct filename`에서 복사, 결과는 exit에서. `open`으로 만든 파일은 `FMODE_CREATED`로, 실패한 `O_CREAT` open은 실패한 생성으로 기록(`registry.cpp`). 상대 경로는 cwd로 절대화(dfd가 AT_FDCWD가 아니면 그대로, DEC-043). ftruncate 경로는 세션의 열린 핸들, 없으면 `/proc/<pid>/fd`. 대시보드: 필터 "File change", 기록 범위 안내 수정.

일반 권한: `build-tests` 0, `make -C src/daemon test` 59 tests 통과(`RegistryFileTest.FileChanges` 추가), `fmt-check` 0, 모니터 빌드·테스트 23·clippy 0.

특권 테스트(사용자 실행, 작업본):
1. `d41828d`: 5/6 — `ChangesAreRecordedOnce`에서 기대 11건 중 10건. 진단 출력을 넣어 다시 실행 → 잘라내기 2건 중 1건 누락(생성·삭제·이름 변경·실패 결과는 모두 일치, `FMODE_CREATED` 값 정상).
2. 원인: `do_sys_truncate`/`do_sys_ftruncate`는 BTF에 있지만 한 시스템 호출 경로에 인라인되어 훅이 호출되지 않음. 수정: `__x64_sys_truncate`/`__x64_sys_ftruncate` 진입점에 훅. 테스트에 `unlinkat`/`renameat`/`mkdirat` 경로 추가.
3. `b18d893`: `[  PASSED  ] 6 tests.` (ChangesAreRecordedOnce 719 ms)

한계: x86_64 전용 진입점(다른 아키텍처는 미지원), 32비트 호환 시스템 호출 미기록. 미확인: 브라우저 표시, 제출 사본 특권 테스트.


## 2026-12-10 — FILE-3 실제 데몬 확인과 ftruncate 경로 버그

제출 사본 `771db1d` 클린 재빌드: `make clean`/`make`/`make test`(데몬 59, 모니터 23)/`make build-tests`/`make lint-monitor` 모두 exit 0 (첫 시도의 `make` exit 2는 스크립트에 cargo PATH가 없어 생긴 127, 코드 문제 아님). 사용자가 데몬 재시작(`771db1d-dirty`).

Claude가 일반 권한으로 가짜 파일 실행: `agent-trace run -- sh -c 'echo FAKE_NOTE=1 > notes.txt; mkdir archive; mv notes.txt archive/notes-old.txt; truncate -s 0 archive/notes-old.txt; rm archive/notes-old.txt; rmdir archive; rm missing.txt'` (세션 `01a25dbe-dddf-7ef5-a131-df24502b04e7`, 452 events, exit 0). API의 file_change 7건 중 6건 정상(create 파일·디렉터리, rename, unlink 파일·디렉터리, 실패한 unlink -2).

버그: truncate의 경로가 `/usr/lib/locale/C.utf8/LC_CTYPE`로 기록됨. `truncate` 프로그램은 로케일 파일을 fd 3으로 열어 mmap 후 닫는다 — 매핑이 핸들을 잡고 있어 `__fput`이 종료 때까지 오지 않으므로 fd 3 핸들이 여럿 "열림"으로 남고, fd 번호로 핸들을 찾던 코드가 다른 핸들을 골랐다. 특권 테스트는 이 상황을 만들지 않아 통과했었다.

수정(브랜치 `feature/004-file-changes`): ftruncate 진입에서 `task->files->fdt->fd[fd]`로 struct file 주소를 읽어 레코드에 넣고, 사용자 공간은 그 주소로 핸들을 찾는다(없으면 `/proc/<pid>/fd`). 단위 테스트에 같은 fd의 두 핸들, 특권 테스트에 mmap 후 close → 같은 fd 재사용 → ftruncate 단계 추가. 일반 권한: build-tests 0, test 59 통과, fmt-check 0. 제출 브랜치는 수정 검증 전까지 `771db1d`에 둔다.

특권 테스트(사용자 실행, 작업본 `1ee82c3`): `[  PASSED  ] 6 tests.` — ChangesAreRecordedOnce OK (103 ms, mmap 후 같은 fd 재사용 단계 포함).

## 2026-12-10 — FILE-3 실제 데몬 재확인(제출 빌드 `32a1fef`)과 상대 경로 버그

실행 중인 데몬 확인: `daemon status` → `version 32a1fef-dirty`(작업본 바이너리는 `1ee82c3` 빌드라 이 버전은 제출 사본 빌드뿐), 프로세스 `build/daemon/agent-traced --rules src/packaging/rules.toml --db /var/lib/agent-trace/alerts-test.db` 11:27:29 시작, 바이너리 빌드 11:23:52.

같은 가짜 파일 실행(세션 `01a25dc7-b50e-763e-8f75-970510d417d2`, 452 events, exit 0): truncate 경로가 `/tmp/agent-trace-demo-changes/archive/notes-old.txt`로 정상(ftruncate 수정 확인). 새 버그: `rm`/`rmdir`의 경로 3건이 `archive/notes-old.txt`, `archive`, `missing.txt`처럼 상대 경로로 기록됨. 원인: 사용자 공간이 `/proc/<pid>/cwd`로 절대화하는데, `rm`처럼 바로 끝나는 프로세스는 이벤트 처리 시점에 이미 없어 읽기 실패(지난 실행의 절대 경로는 타이밍 덕).

수정(작업본): 상대 경로이고 dfd가 AT_FDCWD일 때 BPF가 호출 시점에 `task->fs->pwd`에서 dentry를 거슬러 올라가며(마운트 경계 포함, 깊이 48) cwd를 읽어 레코드에 넣는다. 사용자 공간은 이 값을 우선하고, 불완전하면 `/proc`로 대체. 단위 테스트 `FileChangeUsesTheProbeWorkingDirectory` 추가(60 tests 통과), build-tests 0, fmt-check 0.

남은 한계: 실패한 open(파일 생성 실패 포함)의 상대 경로는 여전히 `/proc/<pid>/cwd`로 절대화(기존 방식) — 바로 끝나는 프로세스면 상대 경로로 남을 수 있다.

특권 테스트(사용자 실행, 작업본 `29369a7`): 1/6 통과, 파일·프로세스 테스트 5개 실패. 로그(`/tmp/at-priv.log`): `prog 'on_unlink_enter': BPF program load failed: -E2BIG`, `BPF program is too large. Processed 1000001 insn` — 펼쳐 쓴 cwd 반복문(96 + 48회)이 검증기 한도를 넘어 객체 전체가 적재되지 않음. 수정: 두 반복문을 `bpf_loop` 콜백(`cwd_collect`, `cwd_write`)으로 바꿈(콜백은 한 번만 검증). 일반 권한 build-tests 0, test 60 통과, fmt-check 0.

특권 테스트(작업본 `3095578`): exit 2. 로그: `on_unlink_enter` 적재 실패 `-EACCES`, `R7 unbounded memory access` — `cwd_write`의 `s->dentries[idx]`에서 범위 검사한 레지스터와 인덱싱한 레지스터가 달라 검증기가 범위를 모름. 수정: 깊이 64(2의 거듭제곱)로 바꾸고 인덱스를 `& 63`로 마스크, `barrier_var`로 컴파일러가 마스크를 없애지 못하게 함. 객체 디스어셈블에서 `cwd_collect`·`cwd_write`의 `&= 0x3f` 확인. 일반 권한 build-tests 0, test 60 통과, fmt-check 0.

특권 테스트(작업본 `2047723`, 11:5x KST): exit 2, 3/6 실패. 로그: `on_unlink_enter` `-E2BIG`, `processed 1000001 insns`, 마지막 위치는 `cwd_write` 콜백의 반복(`goto pc-36`). 이 커널의 검증기는 `bpf_loop` 콜백도 반복마다 상태를 따라가며, 스택의 `w->off`·`w->n` 값이 매번 달라 상태가 수렴하지 않은 것으로 판단. 약속대로 cwd 읽기 수정은 마감 전 제출본에 넣지 않는다(제출본 `32a1fef` 유지). 남은 한계: 바로 끝나는 프로세스의 삭제·이름 변경 상대 경로는 상대 경로로 기록될 수 있다.

## 2026-12-10 — 4번째 시도: cwd 걷기 상태를 맵에 (브랜치 `feature/005-change-cwd`)

사용자 결정: 제출본 `32a1fef` 보존(로컬 브랜치 `verified/file-changes`), 별도 브랜치에서 한 번 더. 기준: 두 작업 폴더에서 같은 상대 경로를 지웠을 때 화면에서 대상이 구분될 것. 기준 폴더를 모르면 추정해 붙이지 말고 "상대 경로만 확인됨"으로 표시. 마감 전에 특권 테스트와 브라우저 검증을 모두 통과해야 제출본에 합침.

이전과 다른 점: 1~3번째는 반복 상태(n, off)가 스택에 있어 검증기가 값마다 다른 상태로 추적 → E2BIG/EACCES. 이번에는 걷기 상태·dentry 목록·cwd 버퍼를 모두 per-CPU 맵 값(`cwd_walks`)에 두고 `bpf_loop` 콜백의 ctx는 NULL. 맵에서 읽은 값은 검증기에 미지수라 콜백 상태가 한 번에 수렴할 것으로 기대. 인덱스는 `& 63`, 버퍼 오프셋은 비교로 범위 확정(디스어셈블 확인).

동작 변경: 파일 변경 경로의 `/proc/<pid>/cwd` 대체를 없앰 — 프로브가 읽은 기준 폴더가 없으면 상대 경로 그대로 저장. 대시보드는 `/`로 시작하지 않는 변경 경로에 "(relative path only; base directory unknown)", 실패면 "failed (코드)"를 붙임. 실패한 open(실패한 생성 포함)은 기존대로 `/proc` cwd 사용(범위 밖, 한계로 남김).

새 특권 테스트 `SameRelativeDeleteInTwoDirectoriesIsDistinguished`: 한 프로세스가 project-a와 project-b에서 각각 `unlink("target.txt")` 후 `/`로 이동 — 두 삭제 경로가 각 폴더의 절대 경로여야 통과(나중에 /proc를 읽는 방식으로는 구분 불가). 일반 권한: daemon build-tests 0, test 60 통과, fmt-check 0, monitor 빌드 0, test-monitor(24) 0, lint-monitor 0.

특권 테스트 2개(작업본 `568200c`, 사용자 실행 12:0x): **커널 적재 통과**(검증기 오류 없음, 테스트 실행됨). 그러나 두 테스트 실패 — 변경 경로가 모두 상대 경로(`sub`, `new.txt`, `missing.txt` …)로 남음: 프로브의 cwd 읽기가 끝까지 가지 못했고, 추정하지 않는 규칙대로 상대 경로가 기록됨.
다음 수정: (1) d_path처럼 프로세스 루트(`fs->root`)에 닿으면 멈춤 — 기존 종료 조건 "마운트의 부모가 자기 자신"은 6.18에서 성립하지 않을 수 있음(부모가 NULL인 경우도 종료로 처리). (2) 진단: 레코드에 `cwd_status`(1 정상, 2 맵 조회 실패, 3 루트 미도달, 4 이름 쓰기 실패, 5 너무 김)와 `cwd_depth`, 실패 시 데몬 경고 로그. 일반 권한 build-tests 0, test 60, fmt-check 0.

특권 테스트 2개(`89e8524`, 12:10): 실패, 그러나 진단으로 원인 특정 — 모든 변경이 `status 4, depth 2`: 루트 도달(깊이 2 = tmp/agent-trace-file-test.X, 정확)은 성공, 이름 쓰기 단계 실패. 원인: 쓰기 `bpf_loop`를 고정 64회로 돌리며 index >= n(이미 다 씀)을 실패로 표시한 코드 실수. 수정: index >= n이면 정상 종료.

특권 테스트 2개(`cc03c00`, 사용자 실행): `exit=0`, `[  PASSED  ] 2 tests.` — ChangesAreRecordedOnce(상대 경로 인자 → 절대 경로)와 SameRelativeDeleteInTwoDirectoriesIsDistinguished(project-a/target.txt, project-b/target.txt 구분) 통과. 진단 경고 없음. 4번째 접근(맵에 둔 걷기 상태 + fs->root 종료)이 커널 6.18에서 동작 확인.

## 2026-12-10 — 두 폴더 같은 상대 경로 삭제: 특권 7/7, 실제 데몬과 브라우저 확인

작업본 전체 특권 테스트(사용자 실행, `41ae4ed`): `[  PASSED  ] 7 tests.` (SameRelativeDeleteInTwoDirectoriesIsDistinguished 103 ms 포함).

사용자가 작업본 데몬을 별도 DB로 시작: `cd ~/agent-trace/.wt/alerts && sudo build/daemon/agent-traced --rules src/packaging/rules.toml --db /var/lib/agent-trace/cwd-test.db` → 규칙 9개, probes attached. `daemon status` → `version 41ae4ed`, 프로세스 12:14:34 시작.

Claude(일반 권한, 가짜 파일): `/tmp/agent-trace-demo-two-dirs/project-a/target.txt`, `project-b/target.txt` 생성 후 `agent-trace run -- sh -c 'cd project-a && rm target.txt && cd ../project-b && rm target.txt'` → 세션 `01a25df2-7674-7290-ad44-2d3049b7cb8c`, 145 events, exit 0, 두 파일 삭제됨. 작업본 모니터(`--port 8731`, PID 254383)로 브라우저에서 Type=File change: `#46 12:15:00.854 PID 254380 unlink /tmp/agent-trace-demo-two-dirs/project-a/target.txt`, `#113 12:15:00.855 PID 254381 unlink /tmp/agent-trace-demo-two-dirs/project-b/target.txt` — 서로 다른 rm 프로세스, 서로 다른 절대 경로로 구분됨. 상단 `daemon 41ae4ed`.

미확인: 기준 폴더를 못 읽어 "relative path only" 표시가 나오는 실제 상황(단위 테스트로만 확인).

## 2026-12-10 — 제출 사본 `a943558`: 특권 7/7, 두 폴더 삭제 재확인

`feature/005-change-cwd`를 제출 브랜치에 fast-forward(`a943558`). 클린 재빌드: `make clean`/`make`/`make test`(데몬 60, 모니터 24)/`make build-tests`/`make lint-monitor` 모두 exit 0. 제출 사본 특권 테스트(사용자 실행): `[  PASSED  ] 7 tests.`

사용자가 제출본 데몬으로 재시작(`~/agent-trace`, `--db /var/lib/agent-trace/alerts-test.db`): `daemon status` → `a943558-dirty`, 12:21:33 시작. 같은 두 폴더 실행(세션 `01a25df8-de4f-771f-9682-1540b5f6cbe7`, 146 events, exit 0): `unlink /tmp/agent-trace-demo-two-dirs/project-a/target.txt`(PID 269799), `…/project-b/target.txt`(PID 269800). 작업본 모니터 PID 254383 확인 후 종료. 보존: 이전 검증 상태 `verified/file-changes`(`32a1fef`), 이번 상태 `verified/change-cwd`.

## 2026-12-10 — 실패한 열기·생성의 기준 폴더 (브랜치 `feature/006-failed-open-cwd`)

방식: 현재 폴더 기준으로 실패한 open이면 BPF가 같은 스레드에서 open 레코드 바로 앞에 `AT_EVENT_CWD`(호출 시점 cwd, 삭제와 같은 걷기)를 보낸다. 데몬은 그 스레드의 다음 open에서 한 번만 쓰고, 없거나 못 읽었으면 상대 경로 그대로 둔다(`/proc` 대체 제거, DEC-043). 새 특권 테스트 `FailedOpensInTwoDirectoriesAreDistinguished`: nobody로 내려가 project-a·b에서 `missing.txt`(ENOENT), `locked.txt`(모드 0, EACCES), `nodir/new.txt`(O_CREAT, ENOENT) 후 `/`로 이동.

1차(`c698adf`, 사용자 실행 12:33): BPF 적재 정상, 두 테스트 실행됨. 결과 코드(-2, -13, -2)는 맞음. 경로는 모두 상대 경로(`missing.txt -2` …), "not read" 진단 없음 → cwd 레코드가 오지 않았거나 쓰이지 않음. 데이터 경로(BPF 조건, 링 버퍼 분배, 테스트 핸들러, registry)는 코드상 맞음. 의심: 레코드를 보내기 전 경로 첫 글자를 `bpf_probe_read_user`로 읽는 단계(실패하면 조용히 건너뜀). 수정: 첫 글자 검사를 없애고 AT_FDCWD 기준 실패 open마다 cwd 레코드를 보냄(절대 경로면 사용자 공간이 무시). 임시 진단 로그 2개(`debug: cwd record …`, `debug: failed open without cwd …`) — 확인 후 제거.

2차(`3ec6534`, 12:37): 여전히 실패. 진단: `debug: failed open without cwd …`만 있고 `debug: cwd record …`는 0건 → BPF가 cwd 레코드를 보내지 않음. 디스어셈블로 조건과 전송 코드는 확인. 원인: 커널 6.18 BTF에서 `do_sys_openat2`의 반환형은 `int`인데 fexit 프로그램이 `long ret`으로 읽어, `-2`가 상위 32비트 0인 양수(0xfffffffe)로 보임 → `ret < 0`이 항상 거짓. 결과 코드는 `(__s32)ret`로 잘라 저장해 맞았던 것. 수정: `int ret`. 임시 진단 로그 제거. 일반 권한 build-tests 0, test 61, fmt-check 0.

3차(`73269a0`, 사용자 실행 12:40): `[  PASSED  ] 2 tests.` (FailedOpensInTwoDirectoriesAreDistinguished, ChangesAreRecordedOnce).

## 2026-12-10 — 실패 경로·경고 제목·중복 알림: 특권 8/8, 실제 데몬, 브라우저 (작업본 `536507b`)

화면: 실패한 open·변경에 `failed: EACCES (permission denied)`처럼 이유 이름, 기준 폴더를 모르는 상대 경로에 "(relative path only; base directory unknown)". 경고 제목(DEC-044): `secret-` 기본 규칙은 기존 제목, 그 밖은 "File access alert". 알림(DEC-042 승인): `monitor`는 run 세션을 알리지 않음 — 가짜 알림 프로그램으로 `monitor --port 8732` 실행 중 `run -- cat .env`(가짜 값): run 호출 1회, monitor 0회. 일반 권한: daemon test 61, monitor test·clippy 0.

사용자 실행: `sudo apt-get install -y clang-tidy-19`(19.1.1), 작업본 `sudo make test-privileged` → `[  PASSED  ] 8 tests.` 데몬 `--rules /tmp/agent-trace-demo/my-rules.toml`(기본 9 + demo-notes) `--db /var/lib/agent-trace/failed-open-test.db` → `daemon status` `536507b`, 13:41:18 시작.

Claude(일반 권한, 가짜 파일): `/tmp/agent-trace-demo-failed/project-{a,b}/locked.txt`(chmod 000) 후 `run -- sh -c 'for d in project-a project-b; do (cd $d; cat missing.txt; cat locked.txt; touch nodir/new.txt); done'` → 세션 `01a25e43-3804-7347-8bf7-8e465f680c8c`: open project-a/missing.txt -2, project-a/locked.txt -13, project-a/nodir/new.txt -2(+ create -2), project-b 같은 3건(+ create -2), 모두 절대 경로·서로 다른 PID. 브라우저(작업본 모니터 8731, Path 필터): 8줄, "failed: ENOENT (no such file)"/"failed: EACCES (permission denied)", 폴더 구분됨.
`run -- sh -c 'cat .env > /dev/null; cat notes.txt > /dev/null'` → 세션 `01a25e43-3882-7581-8e63-3afbf895ddbd`, 2 alerts(1 critical). 브라우저: CRITICAL "Sensitive file read" `/tmp/agent-trace-demo/.env` 31 bytes, Why `secret-dotenv`; WARN "File access alert" `/tmp/agent-trace-demo/notes.txt` 35 bytes, Why `demo-notes: Demo: notes.txt in /tmp/agent-trace-demo opened for reading`. (8730의 제출본 모니터는 이전 빌드라 demo-notes도 "Sensitive file read" — 제목은 모니터 서버가 계산.) 알림: WSLg에 알림 서비스가 없어 경고 1줄 후 계속, exit 0(팝업 미표시, 실환경 대기).

`make lint-daemon`(clang-tidy-19): exit 2, 47건. 미해결(DEC-041).

## 2026-12-10 — 최종 재현: 깨끗한 작업 폴더의 `165bccc` (14:04–14:08)

제출 브랜치를 `feature/006-failed-open-cwd`로 fast-forward(`165bccc`). 제출 사본 클린 재빌드: `make clean`/`make`/`make test`(데몬 61, 모니터 26)/`make build-tests`/`make lint-monitor` 모두 exit 0. 제출 사본 빌드는 `165bccc-dirty`로 표시된다 — 이번 작업과 무관한 기존 파일 7개의 권한 비트 차이(`git diff`는 내용 0줄).

깨끗한 재현: `git worktree add --detach ~/agent-trace/.wt/final 165bccc`, 하위 모듈(libbpf, bpftool, bpftool/libbpf)은 로컬 `.git/modules`에서 받음(외부 네트워크 없음). `git status` 빌드 전후 0줄. `make` 0, `make test` 0(데몬 61, 모니터 26), `make build-tests` 0, `make lint-monitor` 0. `agent-traced --version` → `165bccc`(dirty 없음).

사용자 실행: `.wt/final`에서 `sudo make test-privileged` → `[  PASSED  ] 8 tests.`. `sudo install -D -m 0644 src/packaging/rules.toml /etc/agent-trace/rules.toml`(새 파일, 덮어쓴 것 없음; 내용은 `src/packaging/rules.toml`과 동일 — `cmp` 확인). 데몬을 `--rules` 없이 시작: `sudo build/daemon/agent-traced --db /var/lib/agent-trace/final-test.db` → `9 rule(s) loaded from /etc/agent-trace/rules.toml`(REQ-ALERT-1 기본 경로 확인). `daemon status` → `165bccc`, 14:07:26 시작.

Claude(일반 권한, `.wt/final` 빌드, 가짜 값):
1. `run -- cat .env` → 세션 `01a25e59-f2a3-7544-8f43-fd69ba18ec07`, 1 alert(1 critical), exit 0. 브라우저(8730, `daemon 165bccc`): CRITICAL "Sensitive file read" `/tmp/agent-trace-demo/.env`, 31 bytes, Why `secret-dotenv`.
2. 두 폴더 삭제 → 세션 `01a25e59-f3d7-7a34-91b3-62047b0b004a`: `unlink …/project-a/target.txt`(PID 317737), `unlink …/project-b/target.txt`(PID 317738).
3. 실패한 열기·생성 → 세션 `01a25e59-f455-77d9-ad5d-a89940409be3`: project-a/missing.txt -2, project-a/locked.txt -13, project-a/nodir/new.txt -2 + create -2, project-b 같은 4건 — 모두 절대 경로, 각기 다른 PID.

보존: `verified/final`(이 기록 커밋). 외부 push 없음.

## 2026-12-10 — 마감 16:00으로 변경 후: 제출본으로 미검증 항목 확인 (데몬·모니터 `165bccc`, `.wt/final`)

사용자: 마감 16:00 KST, 새 기능 없이 재현 가능한 미검증 항목과 문서 마무리(DEC-036).

1. 기준 폴더 모름 표시(실제 커널): `run -- python3 -c '… fd=os.open("project-a"); os.open("missing.txt", dir_fd=fd); os.unlink("target.txt", dir_fd=fd)'` → 세션 `01a25e5b-04d3-7792-a0e7-9cadfb24d3f6`: `#101 file open missing.txt (relative path only; base directory unknown) failed: ENOENT`, `#102 file change unlink target.txt (relative path only; base directory unknown)`. 디렉터리 fd는 따라가지 않으므로 추정하지 않음(DEC-043). 그 디렉터리 fd의 open(`#100 /tmp/agent-trace-demo-dirfd/project-a … fd 3`)이 바로 앞에 보임. 파일은 실제로 삭제됨.
2. Open Files 화면(브라우저): `run -- sh -c 'exec 3< notes.txt; sleep 90'` 실행 중 세션 `01a25e5b-0571-7143-86ec-28ef63db57a9`: `318426 3 read /tmp/agent-trace-demo/notes.txt` 표시, "2 live processes", Stop session 버튼. 발견한 한계: 메모리 매핑으로만 남은 핸들(fd는 이미 닫힘)도 열 때의 fd 번호로 나옴 — sleep(318428)의 라이브러리·로케일 파일 14개가 "fd 4". 고치지 않고 README에 한계로 기록.
3. 다크 테마: "Dark theme" 버튼으로 전환·복귀 확인.

README: REQ-FILE-1/4, REQ-ALERT-1/2(`/etc` 기본 경로), REQ-DASH-1~4 상태, 특권 테스트 8개로 갱신.

## 2026-12-10 — Open Files: 닫힌 fd 제거 (작업본 `feature/007-open-files-fd-close`, `7594263`)

사용자: 15:30까지 검증되면 합침. 완료 기준: RUN에서 notes.txt를 열면 나오고 닫으면 사라짐, fd를 닫은 매핑 라이브러리는 열린 파일로 보이지 않음.

원인: 목록에서 빼는 시점이 핸들의 마지막 close(`__fput`)라, `mmap` 후 fd를 닫은 파일(라이브러리·로케일)이 남았다. 수정: `fentry/__x64_sys_close`에서 fd 테이블로 핸들을 찾아, 연 프로세스가 연 때의 fd를 닫으면 `AT_EVENT_FD_CLOSE`를 보내고 레지스트리가 Open Files에서 뺀다. 요약·`file_close`는 그대로 `__fput`(DEC-045).

일반 권한: `make` 0, `make test` 0(데몬 62 — `ClosedFdLeavesOpenFilesBeforeTheHandleCloses` 추가, 모니터 26), `make build-tests` 0, `fmt-check` 0. 커밋 후 빌드 `agent-traced 7594263`(dirty 없음).
사용자 실행: `.wt/alerts`에서 `sudo make test-privileged` → `[  PASSED  ] 9 tests.`(`MappedFileLeavesOpenFilesWhenItsFdCloses` 3158 ms: open+mmap, close(fd) 후 목록에서 빠짐, munmap 후 `file_close` 기록). 데몬 `7594263`을 `/etc/agent-trace/rules.toml`로 시작(`fdclose-test.db`).

Claude(일반 권한, 모니터 `.wt/alerts` 빌드 8730, 이전 `.wt/final` 모니터 PID 317659는 exe 확인 후 종료):
- 세션 `01a25e67-bbf9-7046-bad7-6a755a86b14b` `sh -c 'exec 3< notes.txt; sleep 20; exec 3<&-; sleep 45'`. 14:23:09 `/proc`: sh·sleep 모두 fd 3 → notes.txt, sleep 매핑(libc·locale) 17줄. 브라우저: Open Files에 `324582 3 read /tmp/agent-trace-demo/notes.txt` 한 줄만(라이브러리·로케일 없음). 14:23:41 `/proc`: fd 3 없음, 매핑 17줄 그대로. 브라우저: "No files opened by this session are open now."
  (첫 시도 `01a25e66-2eb8-…`: 열린 동안 notes.txt 한 줄만 확인, 닫힌 뒤 확인 전에 세션이 끝나 다시 실행.)
- 기존 기능 재확인: `.env` 세션 `01a25e68-8bf1-7765-9ed7-172291b73183` 1 alert(critical), 브라우저 "Sensitive file read" `secret-dotenv` 31 bytes(이 데몬은 `/etc` 기본 9개만 읽어 demo-notes 없음). 두 폴더 삭제 `01a25e68-8cbb-7edf-9ddb-d868d5e7c9a5`: unlink project-a/target.txt, project-b/target.txt(브라우저에서도 두 줄). 실패한 열기·생성 `01a25e68-8d3e-7bc5-b30b-c0e2dac6ec79`: 두 폴더 각각 missing -2, locked -13, nodir/new.txt -2 + create -2.

## 2026-12-10 — 제출 후보 보존, 전달본 재현, `stop` 실제 검증

- 제출 후보 `1a408fd`를 `verified/candidate-1a408fd`로 보존. DEC-045 사용자 승인(README 한계 유지 조건), README Open Files 범위 정리 → `a2117c9`.
- 전달본: `git clone --branch feature/001-daemon-build-skeleton ~/agent-trace ~/agent-trace-submission`(`a2117c9`), README 1단계 그대로 `git submodule update --init --recursive`(GitHub에서 받음) exit 0 — libbpf v1.8.0, bpftool v7.8.1, bpftool/libbpf v1.8.0. `make` 0, `make build-tests` 0, `make test` 0(데몬 62, 모니터 26), `make lint-monitor` 0, `fmt-check` 0. `agent-traced a2117c9`(dirty 없음), 빌드 전후 `git status` 0줄. PRD PDF는 포함되지 않음(커밋 제외 유지).
- `stop`(REQ-SESS-4, 데몬 `7594263` = `1a408fd` 코드): `/tmp/agent-trace-stop`에서 `setsid nohup … run -- sh -c 'i=0; while [ $i -lt 20 ]; do …echo $i > tick; cat notes.txt…; sleep 1; done; exit 7'`. 14:32:50 tick=5에서 `agent-trace stop 01a25e70-9515-7e99-9098-57191aa82648` → exit 0. API: status `stopped`, `ended_at` 14:32:50, `event_count` 682. 명령은 계속 실행되어 tick=20까지 진행 후 종료, `run` 출력 `stopped: 682 events …`, `run exit=7`. 30초 뒤에도 event_count 682. 두 번째 `stop`도 exit 0. 브라우저: `stopped`, ended 14:32:50, 682 events.
  첫 시도(`01a25e6f-…`)는 검증 스크립트가 끝날 때 WSL이 백그라운드 명령을 함께 끝내 tick 12에서 멈췄다 — 테스트 구성 문제로 판단하고 `setsid`로 다시 실행.

## 2026-12-10 — REQ-STORE-2 보존 기간 (작업본 `feature/008-retention`, `3c56b72`)

구현(DEC-046): `retention_days`(`--config`, 기본 `/etc/agent-trace/config.toml`, 없으면 30, 0은 모두 보존), 시작 시와 24시간마다 `ended_at`이 기준보다 이전인 비활성 세션을 이벤트·경고와 함께 삭제.
일반 권한: `make` 0, `make test` 0(데몬 64 — `RetentionDeletesOnlySessionsEndedBeforeTheCutoff`, `StoreRetention.ConfigValues` 추가, 모니터 26), `make build-tests` 0, `fmt-check` 0. 처음 빌드에서 toml++ 예외 모드를 잘못 써 컴파일 오류 → `rules.cpp`와 같은 try/catch로 수정.
주의: 준비 스크립트에 `sudo -n true`(자격 확인만, 출력 없음 = 캐시 없음)를 넣었다 — sudo를 직접 실행하지 않는 규칙 위반이라 제거하고 사용자에게 알림.

사용자 실행: `.wt/alerts`에서 `sudo make test-privileged` → `[  PASSED  ] 9 tests.`. 데몬 `--db /var/lib/agent-trace/retention-test.db --config /tmp/agent-trace-retention/config.toml`(`retention_days = 1`) → `retention: 1 day(s)`, `deleted 0`.
Claude: 세션 2개 기록 — `01a25e7a-2f7e-74fa-b02a-24987cf91789`(10 events), `01a25e7a-2ff0-7dbb-aeb1-5a19245d19b9`(13 events). 시험용 스크립트 `/tmp/agent-trace-retention/age-session.py`(테스트 DB의 2f7e 시작·종료 시각만 2일 앞으로) 작성.
사용자 실행: 데몬 Ctrl-C → `sudo python3 /tmp/agent-trace-retention/age-session.py` → 같은 명령으로 재시작: `retention: 1 day(s)`, `retention: deleted 1 session(s) ended more than 1 day(s) ago`, `probes attached`.
Claude 확인(14:51): API `GET /api/sessions/…2f7e…` → 404 SESSION_NOT_FOUND, 이벤트 요청도 404; `…2ff0…` → 200, `ended`, 이벤트 13개; 목록 1개. 브라우저: 2f7e "Cannot load session … no session", 목록에는 recent-session 한 줄. 이벤트 행 자체의 삭제는 DB를 직접 열어 보지 않았고 단위 테스트로 확인.

## 2026-12-10 — 경로 필터의 빈 상태와 초기화 (화면 검증, 별도 세션)

사용자가 별도 세션에서 제출 후보 `585d27e`를 브라우저로 확인(코드 변경 없음): 일치하지 않는 경로 필터를 적용하면 0건 안내와 Clear가 표시되고, Clear로 초기화하면 전체 4,348건이 다시 보인다. REQ-DASH-3 경로 필터의 빈 상태와 초기화 검증으로 기록한다.

## 2026-12-10 — 제출 ZIP(`2584afe`) 재현, 중지 확인창(`21ad414`) 통합

- README에 제출 파일·공개 데모 URL(https://and-aaaa.github.io/agent-trace-demo/)·`agent-trace-ec9ef7c-source.zip`(데모 재빌드용) 설명 추가 → `2584afe`.
- 소스 ZIP(`~/agent-trace-deliverables/agent-trace-2584afe-source.zip`, 저장소 + 서브모듈 소스 + `SOURCE-2584afe.txt`)을 `.git` 밖의 새 폴더 `/tmp/at-zip-check-2584afe`에 풀어 README대로: `make` 0, `make build-tests` 0, `make test` 0(데몬 64, 모니터 26), `make lint-monitor` 0, `fmt-check` 0, `agent-traced 0.0.0-dev`(`.git` 없음, README에 명시). 같은 커밋을 서브모듈까지 체크아웃한 사본과 비교: libbpf `assets/` 로고 PNG 9개 × 2(libbpf, bpftool/libbpf)가 ZIP에 없었다 — libbpf의 `.gitattributes`가 `assets/** export-ignore`라 `git archive`가 뺐다. 빌드에는 영향이 없지만 서브모듈 소스를 그대로 담도록 묶는 방법을 바꿈(깨끗한 서브모듈 체크아웃의 추적 파일 전체).
- 병렬 세션에서 브라우저 검증한 `21ad414`(Dashboard: 중지 전 확인창, PRD 그림 9)를 `--no-ff`로 병합 → `7ca7f15`. 변경은 `src/monitor/dashboard/`의 2개 파일. `make clean` 0, `make` 0, `make test` 0(데몬 64, 모니터 26), `make build-tests` 0, `make lint-monitor` 0.
- 브라우저(통합 모니터 `7ca7f15` 빌드, 데몬 `3c56b72` 보존 기간 테스트 DB): 첫 시도 세션 `01a25e8d-fa5b-74ea-9740-e7de7558f7d6`에서는 확인창 없이 바로 중지됐다 — 서빙 바이너리에는 확인창 문구가 있었고, 이름에 해시가 없는 `dashboard_bg.wasm`을 브라우저가 캐시에서 재사용한 것으로 판단(테스트 세션이라 영향 없음). Ctrl+Shift+R 후 세션 `01a25e8f-3ee2-7f89-83b6-6940ac1e7691`: "Stop session" → 확인창("Stop observing this session?", 영문·한글 안내, Cancel/Stop), Cancel → `active` 유지, 다시 열어 Stop → `stopped`, ended 15:06:43. 이후 5초 동안 명령의 tick2 48→53 증가, event_count 1941 그대로. README에 업그레이드 후 강력 새로고침 안내 추가(파일 이름 해시는 고치지 않음).

## 2026-12-10 — PRD 명시 요구 중 바로 검증 가능한 항목 (코드 = 최종 `4c49813`; 데몬 `3c56b72`, 모니터 `7ca7f15` 빌드)

- NFR-PRIV-1(사용자 실행): `sudo find /var/lib/agent-trace -maxdepth 1 -type f -exec stat -c '%a %U:%G %s %n' {} +` → 현재 테스트 DB `retention-test.db`(+`-wal`, `-shm`)를 포함한 9개 파일 모두 `600 root:root`. 폴더는 `drwx------ root root`(일반 사용자 `ls` 거부). 판정은 이번 테스트에 쓴 파일 기준.
- NFR-PRIV-2: `ss -ltn` → `127.0.0.1:8730`만. WSL 주소(172.29.x):8730 연결 거부. Host 헤더 `127.0.0.1:8730`/`localhost:8730` 200, `evil.example:8730`·`127.0.0.1:9999`·`localhost.evil.example:8730` 403.
- NFR-PRIV-4/5: `run -- /bin/true --token=fake-secret-value --password fake-pass-value` → API `command_line` `/bin/true '--token=***' --password '***'`, exec argv 동일, 원래 값 0회. 끄는 설정은 미구현.
- NFR-PERF-3: 20회 `run -- /bin/true` 전체 시간 중앙값 116.3 ms, 최대 149.0 ms(`/bin/true` 단독 0.8 ms). 세션 종료·요약 포함이라 시작 지연의 상한.
- NFR-MEM-1: 미검증. 유휴 데몬 RSS 45 MB. 사용자 실행 `bpftool -j map show | python3 …` 합계 명령이 실패(`'str' object has no attribute 'get'`) — 맵 메모리 합계를 얻지 못했으므로 통과로 보지 않음. 부하 시험 없음.
- REQ-BUILD-3(검토): `src/monitor/Cargo.lock` 417개 crate에 AI 서비스 crate 없음, 추적 소스·빌드 파일(문서 제외)에 AI 서비스 주소 없음.
- PRD ID 정리: Pages 자동 게시는 REQ-DEMO-2(미구현), 릴리스는 REQ-BUILD-2(미구현), REQ-BUILD-3은 AI 의존성 없음(검토로 확인).
- Copy path(`8208884`, `feature/010-copy-path`)는 최종 ZIP 재검증 시간이 부족해 합치지 않음.

## 2026-12-10 — 독립 검수 결과와 최종 문서 정리

- 독립 검수(사용자 측): `4c49813` 소스 ZIP을 새로 풀어 빌드, 일반 테스트 90개(데몬 64 + 모니터 26) 통과. ZIP에서 빌드한 CLI·모니터로 실제 `.env` 경고를 화면에서 확인. 이때 데몬은 이미 실행 중이던 기존 데몬을 사용했다 — ZIP에서 빌드한 데몬 자체를 실행한 검증은 아니다(ZIP 소스의 데몬 코드는 `3c56b72`와 같고, 그 커밋으로 특권 9/9와 실제 데몬 검증을 했다).
- `d8adc11` ZIP: 새 폴더에 풀어 README대로 빌드·테스트(데몬 64, 모니터 26), lint-monitor·fmt-check 0, 체크아웃과 내용 동일.
- 문서: README에 새 PC 준비(Rust·wasm32·dx 설치, ZIP 풀기, 검증 범위, dx/dioxus 버전 경고와 빌드 성공 조합), 최신 결과(테스트 수, clang-tidy-19 설치와 lint 실패 구분), 새 이벤트 추가 순서와 WATCH·네트워크 시작점, Ctrl+Shift+R 안내 위치 이동. DECISION 맨 앞 의뢰인용 요약, 현재 안내 경로를 `src/` 기준으로, DEC-022 구현·검증 반영(작성자 승인 대기는 그대로).
