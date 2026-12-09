# DECISIONS

> **이관됨 (2026-12-09):** 이 파일의 내용은 루트 `DECISION.md`로 옮겼고, 이후 기록은 그 파일을 기준으로 한다. 번호 대응(D-/P- → DEC-)은 `DECISION.md`의 "이전 번호 대응표" 참고. 이 파일은 이력 보존용으로 더 수정하지 않는다.

결정된 항목은 아래 형식으로 기록한다: 질문 / 원문 근거 / 선택한 답과 이유 / 영향받는 요구사항 / 검증 방법.

## 확정된 결정

### D-1. Linux 개발·검증 환경 (2026-12-09)
- 질문: 실제 Linux eBPF 수집을 어디서 개발·검증하는가? (이 PC는 Windows 11 Home, WSL 미설치였음)
- 원문 근거: product.md Constraints — "Linux only", "minimum kernel 5.15", "owner's development environment (WSL2, kernel 6.18) exposes BTF"; architecture.md FEAT-000.
- 선택한 답: 이 PC에 WSL 2 + Ubuntu 24.04 (사용자가 관리자 권한으로 설치).
- 이유: PRD에 적힌 사용자 개발 환경과 같고, 릴리스 대상(Ubuntu 24.04 x86_64)과도 일치.
- 영향받는 요구사항: REQ-BUILD-1, FEAT-000, FEAT-001 이후 모든 privileged 테스트.
- 검증: DEV_LOG 2026-12-09 "FEAT-000 1단계" — Ubuntu 24.04.5, x86_64, kernel 6.18.58.1-microsoft-standard-WSL2, /sys/kernel/btf/vmlinux 존재, CONFIG_BPF_SYSCALL/DEBUG_INFO_BTF/BPF_EVENTS=y 확인. 실제 부착은 FEAT-001 privileged 테스트로 별도 검증 예정.

### D-2. 계약 파일(proto/) 확보 방식 (2026-12-09)
- 질문: 규범 계약 `proto/agenttrace/v1/daemon.proto`, `proto/google/rpc/*.proto`와 원본 docs가 저장소에 없다. 어떻게 확보하는가?
- 원문 근거: PRD 7.1("inspect the actual proto/agenttrace/v1/daemon.proto"), CON-daemon-api "Transport and identity"(.proto가 이름·field number의 규범, 문서의 Data types는 "Abridged excerpt"), Change protocol("Implementers never edit this document or proto/ ... The owner decides"), architecture 결정 로그(".proto written by the facilitator with the contract, before any implementation"; "FEAT-002 and FEAT-004 need it before FEAT-005").
- 선택한 답: 과제 조건상 PRD 작성자와 소통할 수 없으므로 원본 요청 선택지는 제외한다. **제공된 PDF(영문 v3.0)에서 과제용 proto를 재구성**한다.
- 이유: 사용자 결정(과제 조건).
- 적용 규칙:
  1. 재구성본임을 파일 머리 주석과 DEV_LOG에 명시한다("reconstructed from PRD v3.0 PDF; not the original facilitator file").
  2. PDF에 이름·field number가 나온 항목(ProcessRef, SessionKind, SessionStatus, Session 1–14, Event 1–6 및 body 10–12/20–23/30–33/40, Alert 1–6, EventFilter 1–5, 오류 reason 표)은 PDF 그대로 옮긴다.
  3. PDF에 번호·타입·이름이 없는 부분(예: DaemonStatus 필드, 각 body 메시지 필드, Request/Response 메시지, Severity·EventType enum, include_descendants·ProcessInfo·OpenFile 등)은 **계약 결정 항목(C-n)** 목록으로 만들어, 연결 작업(FEAT-002/004/005 중 proto가 처음 필요한 단계) 전에 사용자에게 제시하고 답을 받은 뒤 확정한다.
  4. `proto/google/rpc/{status,error_details}.proto`는 계약 문서대로 googleapis 원본을 수정 없이 넣는다(출처 commit 기록).
  5. 이 과제에서는 사용자가 계약 승인자(owner) 역할을 한다. 확정 후 변경은 v1 additive 규칙을 따른다.
- 영향받는 요구사항: FEAT-000 protoc 검사, CON-daemon-api 전체, FEAT-002/004/005/006/015 이후, REQ-SESS-*, REQ-CLI-*, REQ-DASH-*.
- 검증: `protoc -I proto --descriptor_set_out=/dev/null ...` 통과, C++(grpc_cpp_plugin)·Rust(tonic) 코드 생성 빌드, 계약 테스트. 재구성본과 PDF 발췌의 field number 대조표를 리포트에 첨부.

### D-3. 작업 사본 위치 (2026-12-09)
- 질문: 빌드·수정은 어느 경로에서 하는가? (P-7)
- 원문 근거: PRD에 명시 없음(내부 운영 사항). FEAT-001 acceptance "find build -user root prints nothing", 빌드 출력은 build/ 아래.
- 선택한 답: WSL의 `~/agent-trace`(= `/home/dev/agent-trace`, ext4)를 작업 사본으로 한다. OneDrive 원본(`C:\Users\ASUS\OneDrive\Desktop\Work\agent-trace`)은 복사 시점 상태로 보존하고 이후 수정하지 않는다.
- 이유: 사용자 결정. drvfs(/mnt/c)의 권한 비트(0777)·성능·OneDrive 동기화 문제를 피함.
- 복사 결과: `cp -a`로 `.git` 포함 복사. 복사 직후 `git diff --summary`에서 `.gitmodules` 1건만 모드 차이(100644→100755) → 그 파일만 0644로 복구. 이후 `git status --short`가 원본과 동일. 추적되지 않는 파일(소스·문서·PDF)은 Git 모드 기록이 없어 0777 그대로 둠(스크립트 없음) → 첫 `git add` 전에 처리 방법 확인 필요.
- 영향: 모든 빌드·테스트 명령의 실행 위치.
- 검증: DEV_LOG "작업 사본 이전" 항목의 명령 출력.

### D-4. clang-tidy 버전 (P-5, 2026-12-09)
- 질문: Ubuntu 24.04 기본 clang-tidy 18이 libstdc++ 13의 `std::expected`를 해석하지 못한다. lint에 어떤 clang-tidy를 쓰는가?
- 원문 근거: FEAT-000 Scope("C/C++ compiler and clang versions (Ubuntu 24.04 packages unless a feature needs newer)"); daemon.md "C++23 ... errors as std::expected"; FEAT-001 "lint ... runs clang-tidy", acceptance "make lint-daemon pass".
- 관찰 근거: clang++/clang-tidy 18.1.3에서 최소 예제가 `error: use of undeclared identifier 'std'` (`__cpp_concepts`=201907L). g++ 13.3.0은 통과. `make lint-daemon`(clang-tidy 18) exit 2, `no template named 'Expected'` 연쇄.
- 선택한 답: A안 — Ubuntu 공식 noble 저장소의 `clang-tidy-19`(1:19.1.1-1ubuntu1~24.04.2)를 설치하고, Makefile lint 기본값과 README·CI의 apt 명령에 반영한다.
- 이유: 확정된 C++23 `std::expected` 결정을 유지하면서 Ubuntu 패키지 범위 안에서 해결(외부 저장소 불필요). "a feature needs newer" 조건에 해당.
- 영향받는 요구사항: REQ-BUILD-1(README apt 명령), FEAT-001 lint·CI.
- 검증: clang-tidy-19 설치 후 (1) `std::expected` 최소 예제 clang-tidy-19 통과 (2) `make lint-daemon` exit 0. 결과는 DEV_LOG에 기록. 미검증 상태에서는 "결정됨, 검증 대기".

### D-5. "host PID namespace"의 해석 (P-10, 2026-12-09)
- 질문: WSL 2에서 배포판의 PID namespace(`pid:[4026532215]`)가 커널 초기 namespace(4026531836)와 다르다. ProcessRef의 PID와 "host PID namespace"는 어느 namespace를 뜻하는가?
- 원문 근거: CON-daemon-api "Process identity"("field 22 of /proc/<pid>/stat (host PID namespace) ... The client reads it from /proc; the daemon derives the same value from the kernel"), product.md Non-goals("only processes in the host PID namespace are supported"), product.md Constraints(사용자 개발 환경 WSL2).
- 관찰 근거: FEAT-001 privileged 테스트 실패(기대 1, 실제 0). BPF는 `bpf_get_current_pid_tgid()`(초기 namespace TGID)로 기록, 테스트는 fork()의 namespace 내부 PID로 조회. 원인 확정은 사용자 tracefs 진단으로 진행 중.
- 선택한 답: A — **agent-traced가 실행되는 PID namespace**를 기준으로 한다. 데몬은 시작 시 `/proc/self/ns/pid`의 (dev, inode)를 BPF에 넘기고 `bpf_get_ns_current_pid_tgid`로 그 namespace의 PID/TGID를 쓴다. 일반 Linux에서는 초기 namespace와 같다. 그 namespace에 속하지 않는 task(더 깊은 컨테이너 등)는 PRD Non-goal대로 대상 밖.
- 이유: 사용자 결정. PRD가 명시한 개발 환경(WSL2)에서 /proc PID와 커널 측 PID가 `==`로 비교되어야 한다는 계약을 지키는 유일한 해석.
- 영향받는 요구사항: CON-daemon-api ProcessRef, REQ-SESS-1/2/5/6/7, REQ-PROC-1/2, FEAT-001 exec_count probe, 이후 모든 probe의 TGID/TID 기록.
- 검증: (1) 사용자 tracefs 진단으로 원인 확정 (2) 기대값 1을 유지한 `sudo make test-privileged` 재실행 통과.

## 결정 대기 (사용자 결정 필요)

### P-3. 제출 범위 (마감 2026-12-10 15:00 KST, 기능 동결 13:30) — FEAT-001 확인 후 결정
### P-4. FEAT-002~020 스펙/Scope Lock 부재(status draft) — 누가 어떤 형식으로 정할지
### P-5. FEAT-000 도구 버전 중 남은 것 (Rust, dx, crate major) — FEAT-002 전에 근거와 함께 제시 (clang-tidy는 D-4로 확정)
### P-6. 프로젝트 라이선스 (BPF LICENSE 문자열 임시값 "Dual BSD/GPL")
### P-8. 원본 PDF 2개를 저장소에 커밋할지 여부
### P-9. 재구성 proto의 계약 결정 항목 C-1~C-n — docs/PROTO_RECONSTRUCTION.md 참조, FEAT-002/004 전에 결정
