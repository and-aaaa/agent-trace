# DECISION

## 한 페이지 요약 (의뢰인용)

이 프로토타입을 만들며 PRD에 없거나 모호했던 부분을 아래처럼 정했다. 각 항목의 근거와 검증 기록은 이 요약 뒤의 상세 기록(DEC 번호)에 그대로 남아 있다.

| 무엇을 정했나 | 왜 | 화면에서 보이는 차이 |
|---|---|---|
| **이번 제출 범위는 `run`으로 시작한 세션**(프로세스·파일 기록, 위험 경고, 대시보드). `watch`, 네트워크, 자동 배포·릴리스는 넣지 않음 (DEC-017, 033) | 마감 안에 실제 Linux 커널에서 끝까지 검증할 수 있는 흐름을 먼저 완성 | 세션 목록·타임라인·경고는 `run` 세션만. 네트워크 이벤트와 도메인 필터는 없음. README "Implementation status"에 항목별 검증 여부 표시 |
| **민감값은 저장 전에 가림** — `--token=값`, `--password 값` 같은 인자 (DEC-026) | 기록 자체에 비밀값이 남지 않게 | 명령줄과 인자에 `--token=***`처럼 표시 |
| **위험 규칙은 파일로 관리**(`/etc/agent-trace/rules.toml`), 잘못된 규칙 파일이면 데몬이 줄 번호와 함께 시작을 멈춤. 파일이 없으면 기록만 하고 경고는 끔 (DEC-030, 031, 038) | 규칙을 코드 수정 없이 바꾸고, 잘못된 설정을 조용히 넘기지 않기 위해 | 경고 카드의 "Why" 줄에 어떤 규칙이 왜 걸렸는지(규칙 id와 설명) |
| **경고는 실제로 일어난 일을 구분해 보여 줌** — 열기만 했는지, 실제로 읽었는지와 읽은 바이트 수 (DEC-039) | "열었다"와 "읽었다"는 위험의 크기가 다름 | "Sensitive file read … Read 31 bytes" / "opened … closed without any read" |
| **경고 제목**: 기본 제공 비밀 파일 규칙은 "Sensitive file …", 사용자가 추가한 일반 규칙은 "File access alert" (DEC-044, 임시 방식) | 일반 규칙이 비밀 파일처럼 보이지 않게 | 카드 제목이 규칙 종류에 따라 다름 |
| **실패한 파일 열기는 기록하되 경고는 내지 않음** (DEC-037) | 없는 파일·권한 없는 파일을 시도한 사실은 남기고, 실제 접근이 없었던 일로 경고를 늘리지 않음 | 타임라인에 "failed: ENOENT (no such file)", "failed: EACCES (permission denied)" |
| **파일 경로는 추정하지 않음** — 호출 시점의 작업 폴더를 커널에서 읽어 절대 경로로 만들고, 기준 폴더를 알 수 없으면 상대 경로만 남김 (DEC-043) | 같은 이름의 파일이 여러 폴더에 있어도 실제 대상을 틀리게 보여 주지 않기 위해 | 두 폴더의 `target.txt` 삭제가 서로 다른 절대 경로로 보임. 모를 때는 "(relative path only; base directory unknown)" |
| **열린 파일 목록은 fd를 닫으면 바로 빠짐** (메모리 매핑이 남아도) (DEC-045) | 실제로 프로그램이 들고 있는 파일만 보여 주기 위해 | Open files에 지금 열린 파일만. 상속·복제된 fd 등은 README에 남은 범위로 표시 |
| **알림은 critical 경고 1건당 한 번**, 알림 서비스가 없으면 경고 한 줄 후 계속 (DEC-035, 042) | 알림 실패가 기록을 막지 않게, 같은 경고로 중복 팝업이 뜨지 않게 | WSL에는 팝업 없음(기록·화면 경고는 정상) |
| **세션 중지는 기록만 멈추고 프로그램은 건드리지 않음**, 중지 전 확인창 (PRD REQ-SESS-4, 그림 9) | PRD 원칙 — 관찰 도구가 대상 프로그램을 죽이면 안 됨 | "Stop session" → 확인창 → `stopped`, 명령은 계속 실행 |
| **보존 기간**: 끝난 지 `retention_days`(기본 30일)가 지난 세션을 시작 시와 하루 한 번 삭제, 진행 중 세션은 지우지 않음 (DEC-046) | 기록이 무한히 쌓이지 않게(PRD REQ-STORE-2) | 오래된 세션이 목록에서 사라짐 |
| **보안 경계**: 수집 데몬만 root, 명령·대시보드는 일반 사용자. DB는 root 전용(0600), 대시보드는 127.0.0.1에서만 열림 | 기록에 민감한 경로가 담기므로 | 다른 컴퓨터나 다른 Host 이름으로는 대시보드가 열리지 않음(403) |

**아직 결정이 필요한 것**: 프로젝트 라이선스 문자열(DEC-012), proto 재구성의 일부 항목(DEC-004), 제출 범위 최종 확인(DEC-017). 상태가 "확인 대기"인 항목은 구현은 됐지만 PRD 작성자의 확인을 받지 않은 가정이다.

---

# 상세 기록

이 과제의 결정 기록 원본이다(2026-12-09부터 이 파일이 기준). `docs/DECISIONS.md`의 내용을 보존해 옮겼고, 그 파일의 D-/P- 번호와 `docs/PROTO_RECONSTRUCTION.md`의 C- 번호는 아래 대응표로 추적한다.

기록 대상: PRD의 누락·모호함·충돌·예외 처리, 기술 제약으로 달라진 요구사항, Claude가 가정해 정한 기능·구현 방식. 일반적인 빌드 오류 수정과 테스트 출력은 `docs/DEV_LOG.md`에 남긴다.

## 필드와 상태 정의

| 필드 | 뜻 |
|---|---|
| Decision ID | `DEC-NNN` |
| Related Requirement | PRD 위치(`PRD.md` 기준 Part/섹션, 원문 문서명) 또는 REQ/NFR/FEAT ID |
| Issue | 무엇이 누락·모호·충돌하는가, 또는 어떤 제약이 생겼는가 |
| Options | 검토한 선택지 |
| Decision | 선택한 답 |
| Reason | 이유 |
| Impact | 영향받는 요구사항·파일·일정 |
| Decided by | `사용자`(개발 과정에서 사용자가 결정) / `Claude 가정`(Claude가 정하고 기록, 사용자 확인 전) / `미결정` |
| Status | PRD 작성자 관점의 상태. `확인 대기` = 결정은 되었고 PRD 작성자 사후 검토 전. `결정 대기` = 사용자 결정 전 |
| Verification | 구현 검증 결과(별도). `검증됨` / `검증 대기` / `해당 없음` + 근거(DEV_LOG 항목) |

PRD 작성자 승인은 이 과제 기간에 받을 수 없으므로(과제 조건) 결정된 항목은 모두 `확인 대기`다.

## 이전 번호 대응표

| 이전 ID | 출처 | DEC |
|---|---|---|
| D-1 | docs/DECISIONS.md | DEC-001 |
| D-2 | docs/DECISIONS.md | DEC-003 |
| D-3 (=P-7) | docs/DECISIONS.md | DEC-007 |
| D-4 (=P-5의 clang-tidy 부분) | docs/DECISIONS.md | DEC-006 |
| D-5 (=P-10) | docs/DECISIONS.md | DEC-005 |
| P-1 | docs/DECISIONS.md (D-1로 확정) | DEC-001 |
| P-2 | docs/DECISIONS.md (D-2로 확정) | DEC-003 |
| P-3 | docs/DECISIONS.md | DEC-017 |
| P-4 | docs/DECISIONS.md | DEC-018 |
| P-5 (Rust, dx, crate) | docs/DECISIONS.md | DEC-019 |
| P-6 | docs/DECISIONS.md | DEC-012 |
| P-8 | docs/DECISIONS.md | DEC-020 |
| P-9, C-1 ~ C-12 | docs/DECISIONS.md, docs/PROTO_RECONSTRUCTION.md | DEC-004 (항목별 C 번호 유지) |

## 요약

| ID | 제목 | Decided by | Status | Verification |
|---|---|---|---|---|
| DEC-001 | Linux 개발·검증 환경 = WSL 2 Ubuntu 24.04 | 사용자 | 확인 대기 | 검증됨(환경) |
| DEC-002 | PRD가 참조하는 원본 파일 누락 → PDF를 유일한 원문으로 사용 | 사용자 | 확인 대기 | 해당 없음 |
| DEC-003 | proto를 PDF 발췌본에서 재구성 | 사용자 | 확인 대기 | 검증 대기 |
| DEC-004 | 재구성 proto의 미기재 부분(C-1~C-12) | 사용자(일부) | 확인 대기(일부) / 결정 대기(C-2,3,7,8,9) | 검증 대기 |
| DEC-005 | "host PID namespace" = agent-traced의 PID namespace | 사용자 | 확인 대기 | 검증됨(FEAT-001 exec) |
| DEC-006 | lint는 clang-tidy-19 | 사용자 | 확인 대기 | 검증 대기 |
| DEC-007 | 작업 사본 = WSL `~/agent-trace` | 사용자 | 확인 대기 | 검증됨 |
| DEC-008 | FEAT-000을 사용자+Claude가 수행, protoc 검사 보류 | 사용자 | 확인 대기 | 일부 검증됨 |
| DEC-009 | libbpf v1.8.0 / bpftool v7.8.1 고정 | Claude 가정 | 확인 대기 | 검증됨(빌드) |
| DEC-010 | exec 훅으로 `tp_btf/sched_process_exec` 사용 | Claude 가정 | 확인 대기 | 검증됨(부착·관측) |
| DEC-011 | agent-traced에서 libbpf 자체 출력 끔 | Claude 가정 | 확인 대기 | 검증됨 |
| DEC-012 | BPF LICENSE 문자열(프로젝트 라이선스) | 미결정 | 결정 대기 | — |
| DEC-013 | FEAT-001 스펙 문구의 구현 해석 | Claude 가정 | 확인 대기 | 검증됨(일부 대기) |
| DEC-014 | 특권 테스트는 root가 아니면 실패(skip 아님) | Claude 가정 | 확인 대기 | 검증됨 |
| DEC-015 | 과제 제출 문서가 FEAT Scope Lock 밖 | 사용자 | 확인 대기 | 해당 없음 |
| DEC-016 | PRD.md 변환 대상·방식 | Claude 가정 | 확인 대기 | 검증됨 |
| DEC-017 | 제출 범위: 1단계 = RUN 통합 흐름 | 사용자(1단계) | 확인 대기 / 결정 대기(최종) | 검증됨(1단계) |
| DEC-018 | FEAT-002~020 스펙/Scope Lock 부재 | 미결정 | 결정 대기 | — |
| DEC-019 | Rust·dx·crate 버전 | 사용자 | 확인 대기 | 검증됨(빌드) |
| DEC-020 | 원본 PDF 커밋 여부 | 사용자 | 확인 대기 | 검증됨 |
| DEC-021 | 제출 목록의 루트 `src/` vs `daemon/`·`monitor/` 구조 | 사용자 | 확인 대기 (C: `src/` 아래로 이동) | 검증 대기 |
| DEC-022 | 한국어 요약판 "멈추기 확인 창"(그림 9) | 사용자(구현 지시) | 구현·검증됨 / 작성자 확인 대기 | 브라우저(병렬 세션, 통합 빌드) |
| DEC-023 | 커밋 전 파일 모드 정리 | 사용자 | 확인 대기 | 검증됨 |
| DEC-024 | 이번 단계 StartSession(WATCH)은 UNIMPLEMENTED | Claude 가정 | 확인 대기 | 검증됨(단위) |
| DEC-025 | 데몬 내부 구조 단순화(락, 스트림, cwd, processes 테이블) | Claude 가정 | 확인 대기 | 일부 검증됨 |
| DEC-026 | argv 마스킹을 한 인자 안의 옵션 형태까지 확장 | 사용자 | 확인 대기 | 검증됨(단위·특권) |
| DEC-027 | `--socket` 변경 시 PID 파일 위치, `--db` 옵션 | Claude 가정 | 확인 대기 | 검증됨(일부) |
| DEC-028 | `run` 핸드셰이크의 GetDaemonStatus(C-3) | 사용자 | 확인 대기 | 검증됨(단위) |
| DEC-029 | 파일 이벤트 body 필드(C-6 파일 부분) | 사용자 | 확인 대기 | 검증 대기 |
| DEC-030 | 규칙 TOML 키 이름, `access` 의미, 경고 표시 문구 | 사용자 | 확인 대기 | 실제 데몬·브라우저 확인 |
| DEC-031 | 규칙 파일이 없을 때의 동작, 기본 규칙 파일 위치 | 사용자(동작) / Claude 가정(위치) | 확인 대기 | 시작 로그 확인(일반 권한), `/etc` 경로 미검증 |
| DEC-032 | GitHub 배포(REQ-DEMO-2, REQ-BUILD-2)와 데스크톱 알림(REQ-ALERT-5) 검증 방식 | 사용자 | 확인 대기 | 검증 대기 |
| DEC-033 | 제출 범위: 1단계 이후 PRD 나머지 요구사항 | 사용자 | 확인 대기 | — |
| DEC-034 | OpenFile / ListOpenFiles (C-8) | 사용자 | 확인 대기 | 특권 테스트 통과, 화면 미검증 |
| DEC-035 | 데스크톱 알림 구현 = `notify-send` 호출 | 사용자 | 확인 대기 | 검증 대기 |
| DEC-036 | 일정: 13:30 기능 동결 취소, 검증된 제출본 분리 방식 | 사용자(일정) / Claude 가정(브랜치 방식) | 확인 대기 | — |
| DEC-037 | `file_open` 규칙은 성공한 open에만 적용 | 사용자 승인(2026-12-10, 방향 유지) | 확정 | 단위·특권 테스트 통과 |
| DEC-038 | 데몬 `--rules <path>` 옵션 | 사용자 승인(2026-12-10) | 확정 | 실제 데몬 시작 확인 |
| DEC-039 | 경고 근거 계산과 "opened / read" 판정 위치 | Claude 가정 | 확인 대기 | 실제 데몬·브라우저 확인(2026-12-10) |
| DEC-040 | 의뢰인 목적에 대한 사용자 해석과 검증 기준 | 사용자(해석) | 확인 대기(PRD 작성자 미확인) | — |
| DEC-041 | 로컬 lint 도구(clang-tidy-19) | 사용자(설치) | 실행함, 실패 | `make lint-daemon` exit 2, 47건 미해결 |
| DEC-042 | 알림 세부 동작, `AGENT_TRACE_NOTIFY_SEND`, run 세션은 run만 알림 | 사용자 승인(2026-12-10) | 확정 | 호출 경로 확인; WSLg는 알림 서비스가 없어 팝업 불가(실환경 대기) |
| DEC-043 | 파일 경로 절대화(호출 시점 cwd), 기준 폴더 모르면 추정하지 않음, 생성 판정, truncate 훅 위치 | 사용자 결정(추정 금지) + Claude 가정(구현 방식) | 확정 | 특권 8/8, 브라우저 두 폴더 구분, dir-fd 경로 표시 |
| DEC-044 | 경고 제목: `secret-` 접두사로 제목 선택 — 기본 규칙은 "Sensitive file …", 그 밖은 "File access alert" | 사용자 결정(임시 방식) | 확정(임시) | 단위 테스트, 브라우저(.env는 Sensitive file read, demo-notes는 File access alert) |
| DEC-045 | Open Files에서 빼는 시점: 연 프로세스가 그 fd를 `close()`한 때(매핑이 남아도) | 사용자 승인(README 한계 유지 조건) | 확정 | 특권 9/9, 브라우저 + `/proc` 비교 |
| DEC-046 | 보존 기간: 설정 파일에서 `retention_days`만 읽음, 활성 세션 제외, 잘못된 값은 시작 중단 | Claude 가정 | 확인 대기 | 단위 테스트, 실제 데몬 별도 테스트 DB |

---

### DEC-001. Linux 개발·검증 환경 (이전 D-1, P-1)
- **Related Requirement:** product.md Constraints("Linux only", "minimum kernel 5.15", "owner's development environment (WSL2, kernel 6.18) exposes BTF"); architecture.md FEAT-000; REQ-BUILD-1.
- **Issue:** 작업 PC는 Windows 11 Home이고 WSL이 설치되어 있지 않아 실제 eBPF 수집을 할 수 없었다.
- **Options:** (A) 이 PC에 WSL 2 + Ubuntu 24.04 (B) 별도 Linux 머신/VM (C) GitHub Actions에서만 검증.
- **Decision:** A.
- **Reason:** PRD에 적힌 사용자 개발 환경과 같고, 릴리스 대상(Ubuntu 24.04 x86_64)과도 같다.
- **Impact:** 모든 빌드·특권 테스트 실행 위치. WSL 특유의 PID namespace 차이(DEC-005) 발생.
- **Decided by:** 사용자 (관리자 권한 설치도 사용자가 수행)
- **Status:** 확인 대기
- **Verification:** 검증됨(환경) — DEV_LOG "FEAT-000 1단계": Ubuntu 24.04.5, x86_64, kernel 6.18.58.1-microsoft-standard-WSL2, `/sys/kernel/btf/vmlinux` 존재, CONFIG_BPF_SYSCALL/DEBUG_INFO_BTF/BPF_EVENTS=y. 실제 부착은 DEC-005·FEAT-001 특권 테스트로 별도 검증.

### DEC-002. PRD가 참조하는 원본 파일 누락
- **Related Requirement:** PRD 표지("Source baseline: all nine Markdown documents supplied in docs.zip"), Appendix C, Part 11.2(root/module CLAUDE.md 읽기), daemon.md·monitor.md "Code conventions ... [daemon/CLAUDE.md]", REQ-ALERT-4(`packaging/rules.toml`).
- **Issue:** 저장소에 `docs/*.md` 9개(docs.zip), `CLAUDE.md` 3개(root, daemon, monitor), `proto/`, `packaging/rules.toml`이 없다. PRD는 이 파일들을 상세 동작의 기준으로 삼는다.
- **Options:** (A) 원본 요청 (B) 제공된 PDF를 유일한 원문으로 사용하고 빠진 부분은 이 파일에 기록.
- **Decision:** B. 과제 조건상 PRD 작성자와 소통할 수 없으므로 (A)는 제외. PDF 부록에 실린 원문 9개 문서를 원문으로 본다. 루트 `CLAUDE.md`는 원본 harness가 아니라 이 과제용 작업 규칙으로 새로 쓴다. `daemon/CLAUDE.md`, `monitor/CLAUDE.md`의 코딩 규칙은 PDF에 실린 범위(FEAT-001 도구 설정, daemon.md 기술 스택)만 따른다.
- **Reason:** 사용자 결정(과제 조건).
- **Impact:** proto(DEC-003, DEC-004), 기본 규칙 파일(FEAT-013 전에 내용 결정 필요), 코딩 규칙 세부.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 해당 없음

### DEC-003. proto를 PDF 발췌본에서 재구성 (이전 D-2, P-2)
- **Related Requirement:** PRD Part 7.1, CON-daemon-api "Transport and identity"(.proto가 이름·field number의 규범, 문서의 Data types는 "Abridged excerpt"), Change protocol("Implementers never edit this document or proto/ ... The owner decides"), architecture 결정 로그(".proto written by the facilitator with the contract, before any implementation"; "FEAT-002 and FEAT-004 need it before FEAT-005"), FEAT-000 protoc 검사.
- **Issue:** 규범 계약 `proto/agenttrace/v1/daemon.proto`와 `proto/google/rpc/*.proto`가 없다.
- **Options:** (A) 원본 요청 (B) PDF에서 재구성 후 사용자 승인으로 확정 (C) gRPC 생략(스택 변경).
- **Decision:** B. 규칙: (1) 재구성본임을 파일 머리 주석과 DEV_LOG에 명시 (2) PDF에 이름·번호가 있는 항목(ProcessRef, SessionKind, SessionStatus, Session 1–14, Event 1–6 및 body 10–12/20–23/30–33/40, Alert 1–6, EventFilter 1–5, 오류 reason 표)은 그대로 (3) 미기재 부분은 DEC-004에서 결정 후 확정 (4) `google/rpc` 파일은 googleapis 원본을 수정 없이 넣고 출처 commit 기록 (5) 사용자가 계약 승인자(owner) 역할, 확정 후 변경은 v1 additive 규칙.
- **Reason:** 사용자 결정(과제 조건상 원본 요청 불가).
- **Impact:** FEAT-000 protoc 검사, CON-daemon-api 전체, FEAT-002/004/005/006/015 이후, REQ-SESS-*, REQ-CLI-*, REQ-DASH-*. 재구성본은 원본과의 wire 호환을 주장하지 않는다.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증 대기 — `protoc -I proto --descriptor_set_out=/dev/null ...`, C++/Rust 코드 생성 빌드, 계약 테스트, PDF 발췌와의 field number 대조표.

### DEC-004. 재구성 proto의 미기재 부분 (이전 P-9, C-1 ~ C-12)
- **Related Requirement:** CON-daemon-api Operations·Data types·Error contract, daemon.md 저장소 스키마, monitor.md HTTP API, 계약 changelog.
- **Issue:** PDF 발췌에 DaemonStatus·요청/응답 메시지·body 메시지 필드·enum 값·ProcessInfo·OpenFile 등의 번호와 타입이 없다.
- **Options / 추천:** 항목별 상세는 `docs/PROTO_RECONSTRUCTION.md`(C 번호 유지).
  | C | 내용 | 추천 |
  |---|---|---|
  | C-1 | 미기재 필드 번호 정책 | PDF 최대 번호 다음부터 순서대로 |
  | C-2 | Session severity별 알림 수 | critical_alert_count=15, warn_alert_count=16 |
  | C-3 | DaemonStatus | version, api_version, started_at, boot_time, active_session_count(개수), tracing_available |
  | C-4 | 요청/응답 메시지 | 문서의 필드 목록, ListEvents는 `has_more` |
  | C-5 | Severity, EventType enum | body 종류와 1:1 EventType |
  | C-6 | body 메시지 필드 | 문서의 타입 표(주소 bytes + port, result는 0/-errno) |
  | C-7 | ProcessInfo | 문서의 필드 목록 |
  | C-8 | OpenFile | process, fd, path, flags, existing_at_attach |
  | C-9 | EventFilter.include_descendants | 6 |
  | C-10 | ErrorInfo metadata 키 | session_id, last_seq |
  | C-11 | google/rpc 파일 출처 | googleapis 특정 commit, 수정 없음 |
  | C-12 | 언어별 option | 넣지 않음 |
- **Decision (2026-12-09, 일부 승인):** C-1, C-4 일부, C-5, C-6 일부, C-10, C-11, C-12를 추천안대로 승인. 조건:
  - PDF에 공개된 필드 번호와 타입은 그대로 둔다. 빠진 번호는 C-1대로 배정하되, PDF가 후속 필드에 배정해 둔 번호(Event oneof 20–23, 30–33 등)는 이번에 쓰지 않는다. 원본 전체를 받지 못했으므로 원본과의 **호환성은 '미검증'**으로 표시한다.
  - `EventType`, `Severity`는 0번 `*_UNSPECIFIED`를 둔다. process/file/network 화면 분류는 UI에서 한다. `ProcessExit`에 core dump 필드는 넣지 않는다.
  - C-4 범위: `StartSession`, `StopSession`, `GetSession`, `ListSessions`, `ListEvents`, `StreamEvents`의 요청/응답. `ListEvents`는 응답의 마지막 이벤트 `seq`를 다음 요청의 `after_seq`로 쓰고 `has_more`로 끝을 판단한다. **검증 조건:** `after_seq` 이후(`seq > after_seq`)만 반환, 필터 사용 시에도 페이지 사이 중복·누락 없음.
  - C-6 범위: `ProcessCreated`, `ProcessExec`, `ProcessExit`, `Loss`.
  - C-11: `google/rpc/status.proto`, `error_details.proto`는 고정한 upstream commit의 원본을 수정 없이 쓰고 출처·라이선스(Apache-2.0)·필요한 고지를 저장소에 남긴다.
  - **이번 승인에 포함하지 않음(미뤄 둠):** C-2, C-3(DaemonStatus/GetDaemonStatus), C-6의 파일·네트워크 body, C-7(ProcessInfo/ListProcesses), C-8(OpenFile/ListOpenFiles), C-9(include_descendants), StreamAlerts 요청. 추가 시 v1 additive 규칙.
- **Reason:** 사용자 결정. 첫 통합 흐름(DEC-017: RUN → 저장 → 대시보드)에 필요한 부분만 확정.
- **Impact:** `src/proto/agenttrace/v1/daemon.proto`, `src/proto/google/rpc/*`, `src/proto/README.md`(출처·고지), daemon 저장소·API, monitor 클라이언트. 미뤄 둔 RPC를 쓰는 PRD 동작(`run` 핸드셰이크의 GetDaemonStatus·StreamAlerts, 대시보드 Processes/Open Files 탭)은 이번 흐름에서 빠진다(DEV_LOG에 차이 기록).
- **Decided by:** 사용자 (C-2, C-3, C-7, C-8, C-9, StreamAlerts는 미결정)
- **Status:** 확인 대기 (승인분) / 결정 대기 (미뤄 둔 항목)
- **Verification:** 검증 대기 — protoc 컴파일, C++ 코드 생성 빌드, ListEvents 페이지 경계·필터 테스트.

### DEC-005. "host PID namespace"의 해석 (이전 D-5, P-10)
- **Related Requirement:** CON-daemon-api "Process identity"("field 22 of /proc/<pid>/stat (host PID namespace) ... the daemon derives the same value from the kernel ... compare with =="), product.md Non-goals("only processes in the host PID namespace are supported"), product.md Constraints(WSL2 개발 환경), REQ-SESS-1/2/5/6/7, REQ-PROC-1/2.
- **Issue:** WSL 2 배포판은 커널 초기 PID namespace(inode 4026531836)가 아닌 하위 namespace(`pid:[4026532215]`)에서 돈다. BPF `bpf_get_current_pid_tgid()`는 초기 namespace의 TGID를 주므로 `/proc`·`getpid()` 값과 다르다. FEAT-001 특권 테스트가 기대 1, 실제 0으로 실패했다.
- **Options:** (A) agent-traced가 실행되는 PID namespace를 기준으로 한다 (B) 커널 초기 namespace로 엄격하게 해석(WSL 2에서는 /proc PID와 불일치, PRD 개발 환경에서 동작 불가).
- **Decision:** A. 데몬은 시작할 때 `/proc/self/ns/pid`의 (커널 dev_t 인코딩, inode)를 BPF rodata로 넘기고 `bpf_get_ns_current_pid_tgid`로 그 namespace의 PID/TGID를 쓴다. 그 namespace에 속하지 않는 task(더 깊은 컨테이너 등)는 대상 밖이다. 일반 Linux에서는 초기 namespace와 같다.
- **Reason:** 사용자 결정. PRD가 명시한 개발 환경에서 "/proc 값 == 데몬 값" 계약을 지키는 해석.
- **Impact:** `src/daemon/src/bpf/exec_count.bpf.c`, `src/daemon/src/probes/exec_count_probe.*`, 이후 모든 probe의 TGID/TID 기록, ProcessRef.pid 의미(DEC-004 문서화). 테스트 기대값 1은 유지.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증됨(FEAT-001 범위) — 2026-12-09 사용자 실행: 수정 전 `sudo make test-privileged` 실패(기대 1, 실제 0) → 수정 후 같은 테스트(기대값 1 유지) `[  PASSED  ] 1 test.` (25 ms). `sudo build/daemon/agent-traced` → `agent-traced: info: probes attached`, Ctrl-C 후 `SIGINT received, exiting`, exit 0. 원인(초기 namespace TGID ≠ namespace 내부 PID)은 수정 후 통과로 간접 확인했고, tracefs 진단 결과는 받지 않음. 이후 probe(fork/exit, file, net)에서도 같은 기준이 지켜지는지는 해당 기능 테스트에서 다시 검증.

### DEC-006. lint는 clang-tidy-19 (이전 D-4, P-5 일부)
- **Related Requirement:** FEAT-000 Scope("Ubuntu 24.04 packages unless a feature needs newer"), daemon.md "C++23 ... errors as std::expected", FEAT-001 "make lint-daemon pass", REQ-BUILD-1.
- **Issue:** Ubuntu 24.04 기본 clang-tidy 18.1.3은 libstdc++ 13의 `<expected>`를 해석하지 못한다(`__cpp_concepts`=201907L). `make lint-daemon` exit 2.
- **Options:** (A) Ubuntu 공식 저장소의 clang-tidy-19 (B) clang-tidy-20 (C) clang-tidy 18 우회 설정.
- **Decision:** A.
- **Reason:** 확정된 C++23 `std::expected`를 유지하면서 Ubuntu 패키지 범위 안에서 해결.
- **Impact:** `src/daemon/Makefile`(`CLANG_TIDY ?= clang-tidy-19`), README apt 명령, `.github/workflows/ci.yml`.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증 대기 — 사용자 `sudo apt-get install -y clang-tidy-19` 후 최소 예제와 `make lint-daemon` 재실행.

### DEC-007. 작업 사본 위치 (이전 D-3, P-7)
- **Related Requirement:** PRD에 명시 없음(운영 사항). FEAT-001 "find build -user root prints nothing".
- **Issue:** OneDrive 폴더(drvfs)는 권한 비트가 0777로 보이고 느리며 동기화 충돌 위험이 있다.
- **Options:** (A) OneDrive 폴더에서 빌드 (B) WSL ext4 `~/agent-trace` 사본에서 작업.
- **Decision:** B. OneDrive 원본은 복사 시점 상태로 보존하고 수정하지 않는다.
- **Reason:** 사용자 결정.
- **Impact:** 모든 빌드·테스트 경로. Claude는 `/add-dir`로 WSL 경로를 직접 편집.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증됨 — `cp -a` 후 `git status` 원본과 동일(`.gitmodules` 모드만 복구). DEV_LOG "작업 사본 이전".

### DEC-008. FEAT-000 수행 주체와 protoc 검사 보류
- **Related Requirement:** architecture.md "Development environment: FEAT-000, done by the owner and the facilitator before any implementation agent starts", FEAT-000 Checks(protoc).
- **Issue:** facilitator가 없다. proto가 없어 protoc 검사를 할 수 없다.
- **Options:** (A) 사용자(sudo 설치)와 Claude(비특권 확인·README)가 나눠 수행, protoc 검사는 DEC-003 이후 (B) FEAT-000을 건너뜀.
- **Decision:** A.
- **Reason:** 사용자 지시. 에이전트는 sudo를 실행하지 않는다는 PRD 원칙 유지.
- **Impact:** README "Development environment" 버전표, FEAT-000 완료 시점.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 일부 검증됨 — 도구 버전·`pkg-config --exists`·BTF 확인 완료(DEV_LOG). protoc 검사 대기.

### DEC-009. libbpf / bpftool 버전 고정
- **Related Requirement:** FEAT-001 Scope("each pinned to its latest release tag (record the tags in the report)").
- **Issue:** "latest release tag"의 판정 방법이 정해져 있지 않다.
- **Options:** (A) `git ls-remote --tags`에서 `vX.Y(.Z)` 형식 태그를 버전 정렬해 최신값 (B) GitHub Releases 페이지의 "Latest".
- **Decision:** A. libbpf v1.8.0(85c0d57), bpftool v7.8.1(0711105). bpftool 안의 libbpf도 85c0d57로 동일.
- **Reason:** 재현 가능한 명령으로 확인 가능. (B)와의 일치 여부는 확인하지 않음.
- **Impact:** `.gitmodules`, `src/daemon/external/*`.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 검증됨(빌드) — submodule 초기화와 `make` 성공.

### DEC-010. exec 훅으로 tp_btf 사용
- **Related Requirement:** daemon.md "Tracepoints first (sched, syscalls, sock)", planned hook "tracepoints sched_process_fork, sched_process_exec, sched_process_exit"; FEAT-001 "counts sched_process_exec events".
- **Issue:** 고전 tracepoint(`tracepoint/sched/...`)는 tracefs의 이벤트 ID에 의존한다. BTF 기반 tracepoint(`tp_btf/...`)는 같은 tracepoint를 BTF로 부착한다.
- **Options:** (A) `tp_btf/sched_process_exec` (B) `tracepoint/sched/sched_process_exec`.
- **Decision:** A. 실패 시 B로 교체 가능.
- **Reason:** BTF는 PRD상 필수 조건이라 새 요구조건이 아니고, tracefs 마운트 여부에 영향받지 않는다.
- **Impact:** `src/daemon/src/bpf/exec_count.bpf.c`. FEAT-003 이후 훅 작성 방식.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 검증됨 — WSL 2 kernel 6.18에서 `tp_btf/sched_process_exec` 부착(`probes attached`)과 exec 관측(특권 테스트 count == 1) 확인(DEC-005와 같은 실행). 2026-12-09 `tp_btf/sched_process_fork/exit`도 `ProcessProbeTest`로 부착·관측 확인.

### DEC-011. agent-traced에서 libbpf 자체 출력 끄기
- **Related Requirement:** CON-daemon-api "Startup failure: ... after one stderr line agent-traced: error: <message>"; FEAT-001 "Load or attach failure ...: agent-traced: error: <message>, exit 1".
- **Issue:** libbpf는 기본적으로 자체 경고를 stderr에 여러 줄 출력해 "한 줄" 규칙과 충돌한다.
- **Options:** (A) 데몬에서는 libbpf 출력을 끄고 오류는 errno 포함 한 줄로 (B) libbpf 출력을 그대로 둠.
- **Decision:** A. 특권 테스트에서는 디버깅을 위해 켠다.
- **Reason:** 계약의 출력 형식 준수.
- **Impact:** 로드 실패 시 verifier 로그가 데몬 출력에 나오지 않음(진단은 테스트로).
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 검증됨 — 일반 사용자 실행 시 `agent-traced: error: cannot load the BPF programs (agent-traced must run as root): Operation not permitted` 한 줄, exit 1.

### DEC-012. BPF LICENSE 문자열 (이전 P-6)
- **Related Requirement:** 없음(PRD에 프로젝트 라이선스 미정).
- **Issue:** GPL 전용 BPF helper 사용에는 GPL 호환 license 문자열이 필요하다. 프로젝트 라이선스가 정해져 있지 않다.
- **Options:** (A) "Dual BSD/GPL" (B) "GPL" (C) 프로젝트 라이선스 결정 후 맞춤.
- **Decision:** — (임시로 "Dual BSD/GPL" 사용 중)
- **Reason:** —
- **Impact:** `src/daemon/src/bpf/*.bpf.c`, 저장소 LICENSE 파일.
- **Decided by:** 미결정
- **Status:** 결정 대기
- **Verification:** —

### DEC-013. FEAT-001 스펙 문구의 구현 해석
- **Related Requirement:** FEAT-001 Scope·Acceptance criteria.
- **Issue와 Decision:**
  - "builds libbpf ... and bpftool ... with our flag variables cleared on the command line" → 하위 make 호출에 `CXXFLAGS= CPPFLAGS= LDFLAGS= LDLIBS= BPF_CFLAGS=`를 넘긴다. `CFLAGS`는 우리가 쓰지 않으므로 비우지 않는다(libbpf 기본 `-O2` 유지).
  - "lint ... runs clang-tidy ... on our sources only" → `lib/`, `src/`의 C++ 파일만. 테스트 코드와 BPF C는 제외.
  - "test-privileged ... fails if missing or older than their sources" → `find Makefile lib src tests/privileged -newer <binary>`로 판정.
  - "--version ... git describe ... (fallback 0.0.0-dev)" → 버전 헤더를 생성하되 내용이 바뀔 때만 다시 씀(무변경 재빌드 0).
  - `Error::from_errno`는 음수(libbpf의 -errno)를 양수로 정규화하고, 카테고리 기본값은 io(세 번째 인자로 지정 가능).
  - BPF 중간 산출물 보존(`.SECONDARY`).
- **Options:** 각 문구의 다른 해석(예: lint에 테스트 포함, CFLAGS도 비움).
- **Reason:** 스펙 문구를 만족하면서 빌드 결과를 재현 가능하게 유지.
- **Impact:** `src/daemon/Makefile`, `src/daemon/lib/common/error.*`.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 검증됨(빌드 무경고, 무변경 재빌드 0, 헤더 변경 시 해당 객체만 재빌드, fmt-check 통과). lint는 DEC-006 대기.

### DEC-014. 특권 테스트는 root가 아니면 실패
- **Related Requirement:** FEAT-001 Testing("the exec count test ... run by the owner"), Part 13.4 DoD.
- **Issue:** root 없이 실행하면 skip할지 실패할지 정해져 있지 않다.
- **Options:** (A) 실패 (B) GTEST_SKIP.
- **Decision:** A. skip은 통과로 오인될 수 있음.
- **Reason:** 미실행 테스트를 통과로 보고하지 않는다는 원칙.
- **Impact:** `src/daemon/tests/privileged/exec_count_test.cpp`.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 검증됨 — 일반 사용자 `make test-privileged`가 FAILED로 끝남.

### DEC-015. 과제 제출 문서가 FEAT Scope Lock 밖
- **Related Requirement:** FEAT-000/001 "Allowed modification paths (Scope Lock)", PRD Part 11.4(`docs/reports/NNN-*.md`).
- **Issue:** 제출 양식이 요구하는 `PRD.md`, `DECISION.md`, `CLAUDE.md`(루트), `docs/DEV_LOG.md`와 README의 범위(구현·미구현 표)는 FEAT-001 Scope Lock에 없다.
- **Options:** (A) 과제 제출 양식을 우선해 작성 (B) Scope Lock만 따름.
- **Decision:** A. PRD의 feature report(`docs/reports/001-...`)도 별도로 유지한다.
- **Reason:** 사용자 지시(제출 양식 확정).
- **Impact:** 루트 문서들. 코드 경로에는 영향 없음.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 해당 없음

### DEC-016. PRD.md 변환 대상과 방식
- **Related Requirement:** 제출 양식 1("PRD.md는 제공된 최초 PRD의 내용을 충실히 보존").
- **Issue:** 제공된 PRD가 두 개다: 영문 종합판(58쪽, 첫 지시에서 읽으라고 지정된 파일)과 한국어 요약판(15쪽). 둘 다 PDF다.
- **Options:** (A) 영문 종합판만 변환 (B) 둘 다 변환 (C) 한국어 요약판.
- **Decision:** A. 머리말에 출처 파일명·SHA-256·변환 도구·방식·한계를 표시. 반복 머리글/바닥글만 제거, 문구는 수정하지 않음. 보완 요구사항은 넣지 않음.
- **Reason:** 첫 지시가 영문 종합판을 PRD로 지정했고, 원문 9개 문서를 모두 포함한다.
- **Impact:** `PRD.md`.
- **Decided by:** Claude 가정 (한국어 요약판 포함 여부는 사용자 확인 필요)
- **Status:** 확인 대기
- **Verification:** 검증됨 — 원문 단어 24,664개 대비 누락 0(DEV_LOG "PRD.md 변환").

### DEC-017. 제출 범위 (이전 P-3)
- **Related Requirement:** PRD Part 12 로드맵(FEAT-000~020), 제출 마감 2026-12-10 15:00 KST, 기능 동결 13:30.
- **Issue:** FEAT-002~020 전체를 마감 안에 구현할 수 없다.
- **Options:** 첫 통합 흐름을 RUN으로 할지 WATCH로 할지, 그 뒤 범위.
- **Decision (2026-12-09, 1단계):** 첫 통합 흐름은 **RUN**. 이 단계의 완료 기준: (1) 실제 실행 이벤트를 세션에 저장 (2) 로컬 대시보드에서 확인 (3) 종료한 세션을 다시 열어도 기록을 볼 수 있음. WATCH와 그 외 기능의 최종 제출 범위는 이 흐름이 확인된 뒤 결정.
- **Reason:** 사용자 결정.
- **Impact:** FEAT-003(프로세스 이벤트)·FEAT-005(세션·저장·API) 중 RUN에 필요한 부분, monitor의 `run`·`monitor`·대시보드 세션 목록/상세. 
- **Decided by:** 사용자 (최종 범위는 미결정)
- **Status:** 확인 대기 (1단계) / 결정 대기 (최종 범위)
- **Verification:** 검증됨(1단계 완료 기준) — 2026-12-09 실제 데몬: `agent-trace run`으로 실행한 `sh -c` 세션의 실제 이벤트 11건이 저장되고(1), Chrome 대시보드 상세에 표시되었으며 `--token=***` 마스킹·루트 exit code 3 확인(2), 데몬 재시작 후 같은 URL에서 같은 종료 세션과 이벤트 11건 재조회(3). (2)(3)은 사용자 확인. 최종 빌드로 짧은 RUN 재검증(8 events, exit 3). DEV_LOG "DEC-017 1단계 실제 데몬 E2E 검증". 최종 제출 범위는 별도 결정 대기.

### DEC-018. FEAT-002~020 스펙/Scope Lock 부재 (이전 P-4)
- **Related Requirement:** architecture.md backlog(status draft, "Specs are written just before each feature starts"), PRD Part 14("Draft feature specs must be reviewed before assignment").
- **Issue:** FEAT-002 이후 기능 스펙과 허용 경로가 없다.
- **Decision:** —
- **Decided by:** 미결정
- **Status:** 결정 대기

### DEC-019. Rust·dx·crate 버전 (이전 P-5 나머지)
- **Related Requirement:** FEAT-000 Scope, monitor.md Approved crates("exact versions pinned in FEAT-002"), PRD Appendix B(Dioxus 0.6 문서 링크).
- **Issue:** 버전 미정. tonic/prost 0.14부터 prost 코드 생성이 별도 crate(`tonic-prost`, `tonic-prost-build`)로 분리되어 승인 목록 밖 crate가 필요하다.
- **Options:** (A) 최신(2026-12-09 crates.io 조회) + 두 crate 추가 승인 (B) tonic 0.13으로 낮춰 승인 목록 안에서만.
- **Decision (2026-12-09):** A. Rust stable 1.100.1(rustup, 사용자 권한 `~/.rustup`·`~/.cargo`, profile minimal + rustfmt·clippy, target wasm32-unknown-unknown), edition 2024. Dioxus 0.7.10, dioxus-cli(dx) 0.7.11(`cargo install --locked`). tonic·tonic-types 0.14.9, prost 0.14.6, **추가 승인: tonic-prost, tonic-prost-build 0.14.9**. axum 0.8.9, tokio 1.54.1, clap 4.6.10, rust-embed 8.14.0, hyper-util 0.1.21, tower 0.5.3, serde 1.0.230, serde_json 1.0.157, thiserror 2.0.21, anyhow 1.0.105, shlex 2.0.1, webbrowser 1.2.8, nix 0.32.0. 정확한 버전은 `Cargo.lock`으로 고정.
- **Reason:** 사용자 결정. PRD 부록 B는 Dioxus 0.6 문서를 가리키지만 버전 요구가 아니라 참고 링크로 해석.
- **Impact:** `monitor/` 전체, README 개발 환경, CI.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증됨(빌드) — rustc 1.100.1, dx 0.7.11(`cargo install --list`: dioxus-cli v0.7.11), `make`(dx 웹 빌드 + cargo release) exit 0, `make test` Rust 15/15, clippy `-D warnings` 통과. `Cargo.lock` 생성. 승인 목록 중 thiserror·anyhow는 현재 코드에서 쓰지 않아 의존성에서 뺌(승인 철회 아님). dx는 첫 release 빌드 때 wasm-opt를 GitHub에서 자체 캐시로 내려받음.

### DEC-020. 원본 PDF 커밋 여부 (이전 P-8)
- **Issue:** 입력 PDF 2개를 저장소에 넣을지. `PRD.md`가 변환본으로 들어가므로 중복이 된다.
- **Decision (2026-12-09):** 원본 PDF 2개는 커밋하지 않는다(미추적 유지). 제출용 루트 `PRD.md`는 커밋한다.
- **Reason:** 사용자 결정.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증됨 — 커밋 `3b08f13`, `0706cb1`에 PDF 없음.

### DEC-021. 제출 목록의 루트 `src/`
- **Related Requirement:** 제출 양식 필수 목록(`src/`) ↔ architecture.md Repository layout(`daemon/`, `monitor/`, `proto/`), 결정 로그("Two modules (daemon/, monitor/) and one contract; proto/ at the top level").
- **Issue:** 제출 양식이 루트 `src/`를 요구하지만 PRD가 확정한 구조와 현재 빌드는 `daemon/`·`monitor/` 기준이다.
- **Options:** (A) 그대로 + README 대응표 (B) 루트 `src/` 안내 파일 (C) `src/daemon`·`src/monitor`로 이동 (D) 심볼릭 링크 (E) 제출 아카이브만 재구성.
- **Decision (2026-12-09):** C. `daemon/` → `src/daemon/`, `monitor/` → `src/monitor/`, 공용 계약 `proto/` → `src/proto/`(사용자 선택). `git mv`로 이동해 이력 유지. 빌드 산출물은 루트 `build/` 유지(`build/daemon/agent-traced`, `build/monitor/agent-trace`). 이동 전 상태는 커밋 `3b08f13`(체크포인트)에 보존.
- **Reason:** 사용자 결정: 과제의 루트 `src/`는 예시가 아니라 실제 소스코드의 필수 위치. PRD architecture.md의 모듈 경계(daemon/monitor/contract 분리)는 `src/` 아래에서 그대로 유지하고, 최상위 위치만 과제 양식에 맞춘다.
- **Impact:** `.gitmodules`(path `src/daemon/external/{libbpf,bpftool}`; submodule name은 기존 `src/daemon/external/...` 유지), 루트 `Makefile`(`-C src/daemon`, `-C src/monitor`), `src/daemon/Makefile`(`OUTPUT` → `../../build/daemon`; proto 경로 `../proto`는 그대로), `src/monitor/Makefile`(`ROOT := ../..`), `.github/workflows/ci.yml`(monitor용 Rust·dx 설치, lint-monitor·fmt-check 추가), README(Repository layout 표), CLAUDE.md, `src/proto/README.md`, `docs/PROTO_RECONSTRUCTION.md`. 이 시점 이전의 DEV_LOG·DECISION 항목에 적힌 `src/daemon/…`, `monitor/…`, `src/proto/…` 경로는 이동 전 표기이며 각각 `src/` 아래로 읽는다. PRD architecture.md의 Repository layout과 다르다(PRD는 수정하지 않음).
- **Decided by:** 사용자
- **Status:** 확인 대기

### DEC-022. 한국어 요약판의 "멈추기 확인 창"
- **Related Requirement:** agent-trace_PRD.pdf 5.4 그림 9("멈추기 전에 '에이전트는 계속 실행된다'고 확인받는 창") ↔ 영문판 Part 9(멈추기 버튼만 있고 확인 창 서술 없음), REQ-SESS-4.
- **Issue:** 요약판에만 있는 UI 세부.
- **Decision:** — (대시보드 단계에서 결정) → 2026-12-10 사용자 지시로 구현: "Stop session"을 누르면 확인창("Stop observing this session?", "Only recording stops. The running program keeps running." + 한국어 안내, Cancel/Stop). 커밋 `21ad414`, 제출 브랜치에 병합 `7ca7f15`.
- **Decided by:** 사용자(구현 지시). PRD 작성자 승인은 받지 않음(영문판에 없는 요약판 세부).
- **Status:** 구현·검증됨 / PRD 작성자 확인 대기
- **Verification:** 병렬 세션 브라우저 확인(`21ad414`), 통합 빌드 브라우저 확인 — Cancel은 `active` 유지, Stop은 `stopped`, 명령은 계속 실행(DEV_LOG 2026-12-10).

### DEC-023. 커밋 전 파일 모드 정리
- **Related Requirement:** 없음(운영). DEC-007.
- **Issue:** drvfs에서 복사된 미추적 파일이 0777이다. 그대로 `git add`하면 100755로 기록된다. `/add-dir` 경로로 편집한 파일 일부는 이미 0644가 되었다(DEV_LOG).
- **Options:** (A) 일반 소스·문서만 0644로 맞춤(실행 권한이 필요한 파일은 없음) (B) 그대로 둠.
- **Decision (2026-12-09):** 디스크 권한은 바꾸지 않고, 0777로 남아 있던 데몬 소스 7개(`daemon/lib/common/{log.h,log.cpp,error.cpp,expected.h,error.h}`, `daemon/tests/privileged/exec_count_test.cpp`, `daemon/tests/unit/common_test.cpp`)만 `git add --chmod=-x`로 Git에 100644 기록. (경로는 당시 경로 — 지금은 `src/daemon/…`, DEC-021) 원본 PRD PDF 2개는 커밋에서 제외(미추적 유지), 루트 `PRD.md`는 포함.
- **Reason:** 사용자 결정. 실행 권한이 필요한 추적 파일 없음.
- **Impact:** 체크포인트 커밋 `3b08f13`. 작업 사본에서 7개 파일은 `git status`에 모드 차이로 보일 수 있음(디스크 0777).
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증됨 — `git ls-files -s`에서 100644가 아닌 항목은 submodule 2개(160000)뿐.

### DEC-024. 이번 단계의 StartSession(WATCH)
- **Related Requirement:** CON-daemon-api StartSession, DEC-017(1단계 = RUN).
- **Issue:** WATCH는 이번 단계 범위 밖인데, 계약 오류표에 "구현 안 됨" reason이 없다.
- **Options:** (A) gRPC `UNIMPLEMENTED`(ErrorInfo 없음) (B) `INVALID_ARGUMENT` (C) WATCH 즉시 구현.
- **Decision:** A. 메시지 "WATCH sessions are not implemented in this build".
- **Reason:** 잘못된 요청(B)으로 오인되지 않게 하고, WATCH 범위 결정 전까지 계약 reason을 새로 만들지 않는다.
- **Impact:** `src/daemon/lib/session/registry.cpp`, `src/daemon/src/api/service.cpp`. WATCH 구현 시 제거.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 검증됨(단위) — `RegistryTest.StartSessionValidatesRequest`.

### DEC-025. 데몬 내부 구조 단순화
- **Related Requirement:** daemon.md "Data flow and threads", "User space components", 저장 스키마 outline. 모두 내부 구조이며 계약 변경은 아니다.
- **Issue:** 마감 안에 RUN 흐름을 완성하려면 일부 내부 설계를 단순화해야 한다.
- **Decision:**
  - 세션 상태를 poll 스레드 단독 소유 대신 **뮤텍스로 보호**하는 Registry에 둔다(gRPC 스레드가 직접 호출). writer 스레드·100 ms/1 000건 배치·커밋 후 공개는 PRD대로.
  - StreamEvents는 커밋된 행을 DB에서 읽고 다음 커밋을 기다리는 방식(seq 경계로 끊김·중복 없음). 스트림별 10 000건 버퍼를 따로 두지 않으며 sync gRPC 쓰기가 역압을 걸기 때문에 `SLOW_CONSUMER`는 아직 발생하지 않는다.
  - ProcessExec의 `cwd`는 이벤트 처리 시 `/proc/<pid>/cwd`에서 읽는다(최선 노력, 짧은 프로세스는 빈 값일 수 있음).
  - `processes` 테이블은 아직 만들지 않는다(ListProcesses 보류, DEC-004).
  - `config.toml`·`rules.toml` 로딩, retention, 알림 규칙은 이번 단계에 없다. 마스킹은 내장 패턴만.
- **Reason:** 1단계 완료 기준(저장 → 대시보드 → 재조회)에 필요한 동작을 우선하고, 계약 보장(순서, 끊김 없음, 커밋 후 전달)은 유지한다.
- **Impact:** `src/daemon/lib/session`, `src/daemon/lib/store`, `src/daemon/src/api`. NFR-PERF·SLOW_CONSUMER 테스트는 이후 단계.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 일부 검증됨 — 단위·소켓 통합 테스트(스트림 끝까지 수신, 재조회). 실제 커널 → 레지스트리 경로는 특권 테스트 `ProcessProbeTest.RunSessionRecordsTheProcessTree` 통과(2026-12-09, 사용자 실행). 데몬 실제 기동·SIGINT 종료(exit 0) 사용자 확인.

### DEC-026. argv 마스킹 확장
- **Related Requirement:** REQ-STORE-3, PRD 6.4.
- **Issue:** `sh -c '... --token=x'`처럼 비밀이 **한 인자 안**에 있으면 "--opt value / --opt=value" 규칙이 인자 단위로는 적용되지 않는다.
- **Options:** (A) 인자 안에서도 단어 경계 뒤의 `--password|--token|--api-key|--secret` 값(`=값`, 공백 뒤 값)을 `***`로 바꾼다 (B) 인자 단위만.
- **Decision (2026-12-09 사용자 확인):** A. 과다 마스킹 방향(예: 소문자 바로 뒤에 붙은 AWS 키도 마스킹)을 택한다. 경로·도메인·주소는 마스킹하지 않는다(PRD 6.4).
- **Reason:** 보안 원칙(민감값 저장 금지)을 더 넓게 지키는 쪽. 기존 요구 예시 결과는 그대로.
- **Impact:** `src/daemon/lib/enrich/strings.cpp`. 마스킹된 command_line은 셸 인용을 다시 하므로 원래 인용 형태와 다를 수 있다(예: `'--token=***'`).
- **Decided by:** 사용자 (Claude 제안)
- **Status:** 확인 대기
- **Verification:** 검증됨 — 단위 `MaskArgv.*`, `MaskCommandLine.*`; 실제 커널 `ProcessProbeTest`(루트 argv의 스크립트 문자열, 하위 argv 모두 `--token=***`).

### DEC-027. 소켓 변경 시 PID 파일 위치와 `--db`
- **Related Requirement:** CON-daemon-api "Daemon process interface"(PID 파일 `/run/agent-trace/agent-traced.pid`, `--socket`, "Other options are daemon-internal").
- **Decision:** PID 파일은 소켓과 같은 디렉터리의 `agent-traced.pid`(기본값이면 계약 경로와 같음). 데몬 내부 옵션 `--db <path>` 추가(테스트용, 기본 `/var/lib/agent-trace/agent-trace.db`). 실행 디렉터리는 0755, DB 디렉터리는 0700, DB 파일은 umask 077로 0600.
- **Reason:** 테스트와 개발에서 root 경로를 쓰지 않고 실행하기 위함.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 검증됨(일부) — 사용법 오류 exit 2, 비root exit 1, `--version` exit 0. 2026-12-09 사용자 sudo 기동: 기본 소켓 경로에서 listening, SIGINT 종료 exit 0. 종료 후 일반 권한 확인: `/run/agent-trace/` 비어 있음(소켓·PID 파일 제거), `/var/lib/agent-trace` 0700 root, `find build -user root` 출력 없음. DB 파일 0600은 미확인. 실행 중 소켓 `srw-rw-rw-`(0666)·PID 파일 0600 확인(2026-12-09). 이후 한 번의 종료에서는 `SIGINT received, exiting`과 종료 코드 130이 관측됨(Ctrl+C 여러 번 입력, 원인 미확인).

### DEC-028. `run` 핸드셰이크의 GetDaemonStatus
- **Related Requirement:** monitor.md "run handshake"("Check GetDaemonStatus (unreachable or api_version ≠ v1 → 125)"), CON-daemon-api 시퀀스, DEC-004 C-3(보류).
- **Issue:** DEC-004 승인에서 C-3(DaemonStatus)을 미뤘는데, PRD의 `run` 순서는 GetDaemonStatus로 시작한다. 대시보드 시각 변환(boot_time)에도 쓰인다.
- **Options:** (A) C-3 추천안을 지금 추가(additive) (B) 이번 흐름에서는 생략: 소켓 연결 실패를 125로 처리하고 api_version 확인은 하지 않음.
- **Decision (2026-12-09):** A. C-3 추천안을 additive로 추가: `rpc GetDaemonStatus(GetDaemonStatusRequest) returns (DaemonStatus)`, `DaemonStatus { string version = 1; string api_version = 2; int64 started_at_unix_ns = 3; int64 boot_time_unix_ns = 4; uint32 active_session_count = 5; bool tracing_available = 6; }`. active_session_count는 호출자 소유(root는 전체) ACTIVE 세션 수.
- **Reason:** 사용자 결정. PRD의 `run` 순서(api_version 확인 → 125)와 대시보드 시각 변환을 따르기 위함.
- **Impact:** `src/proto/agenttrace/v1/daemon.proto`, `src/daemon/src/api/service.*`, monitor `run`(`src/monitor/cli/src/run.rs`). DEC-004의 C-3은 이 항목으로 확정.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증됨(단위) — `DaemonStatusCountsOwnActiveSessions`(api_test). CLI: 데몬 미실행 시 `run` exit 125, `daemon status` exit 3 확인. 실제 데몬과의 `run` 핸드셰이크는 사용자 실행 대기.

### DEC-029. 파일 이벤트 body 필드 (DEC-004 C-6의 파일 부분)
- **Related Requirement:** CON-daemon-api Event oneof(`file_open = 20`, `file_close = 21`, `file_io = 22`, `file_change = 23`, 주석으로만 필드 나열), REQ-FILE-1~3.
- **Issue:** PDF는 oneof 번호만 고정하고 body 메시지의 필드 번호·타입은 주석으로만 준다. DEC-004에서 보류했다.
- **Options:** (A) `docs/PROTO_RECONSTRUCTION.md` C-6 추천안 4개 모두 확정 (B) FileOpen/FileClose만 (C) A에서 `is_directory` 제외.
- **Decision (2026-12-09):** A. `FileOpen { string path = 1; uint32 flags = 2 /* open(2) 원값 */; int32 result = 3 /* 0 또는 -errno */; int32 fd = 4; bool path_truncated = 5; bool path_best_effort = 6; }`, `FileClose { string path = 1; int32 fd = 2; }`, `FileIoSummary { string path = 1; int32 fd = 2; IoCounters read = 3; IoCounters write = 4; bool final = 5; }`, `IoCounters { uint64 calls = 1; uint64 requested_bytes = 2; uint64 actual_bytes = 3; uint64 errors = 4; }`, `FileChange { Op op = 1 /* CREATE, UNLINK, RENAME, TRUNCATE (0 = UNSPECIFIED) */; string path = 2; string new_path = 3; int32 result = 4; bool is_directory = 5; }`. v1 additive. 원본 대비 호환성은 미검증(DEC-004와 같음).
- **Reason:** 사용자 결정.
- **Impact:** `src/proto/agenttrace/v1/daemon.proto`, 데몬 파일 probe·저장·필터(path_glob), monitor 변환·대시보드.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증 대기

### DEC-030. 규칙 TOML 스키마, `access`의 의미, 경고 표시 문구
- **Related Requirement:** REQ-ALERT-1(필드 목록), PRD 6.2(Match field 표, "access mode: Match read/write/open flags"), REQ-ALERT-4("reads of ... `**/.env`"), REQ-DASH-5.
- **Issue:** PRD는 매치 필드의 의미만 주고 TOML 키 이름은 정하지 않았다. "reads of"를 open 시점의 접근 모드로 볼지 실제 read 호출로 볼지 모호하다.
- **Options:** (A) open의 접근 모드로 판정, 읽기 가능 모드(O_RDONLY·O_RDWR) = read (B) 모드를 정확히 일치.
- **Decision (2026-12-09):**
  - 키(Claude 제안, 2026-12-09 사용자 승인): `[[rule]]` 아래 `id`, `description`, `severity = "info"|"warn"|"critical"`, `event = 계약 EventType 이름`(예 `"file_open"`), 선택 매치 필드 `path`, `executable`, `argv`, `domain`, `address`, `port`, `access`, `socket_path`. 알 수 없는 키, 이벤트 유형에 적용할 수 없는 필드는 `파일:줄: 이유` 오류.
  - `access`(사용자 결정): `file_open` 규칙의 `access = "read"`는 **읽기 가능한 모드로 파일을 열었다**는 의미(O_RDONLY 또는 O_RDWR)로 문서화. `"write"` = O_WRONLY 또는 O_RDWR, `"read_write"` = O_RDWR.
  - 표시(사용자 결정): 이 규칙의 경고는 화면에 **"Sensitive file opened"**로 표시하고, 같은 핸들에서 실제 읽기 성공(FileIoSummary read.actual_bytes > 0)이 관측된 경우에만 **"Sensitive file read"**로 표시한다(영문 문구 사용자 승인).
- **Reason:** 사용자 결정. open 시점 판정만으로는 실제 내용 읽기를 단정할 수 없으므로 표시를 구분.
- **Impact:** 데몬 rules 모듈, `src/packaging/rules.toml`, 대시보드 경고 표시, README 규칙 문서.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증 대기

### DEC-031. 규칙 파일이 없을 때와 기본 규칙 파일 위치
- **Related Requirement:** REQ-ALERT-1·2·4, PRD 부록 레이아웃(`packaging/ # optional systemd unit, default rule file`), DEC-021.
- **Issue:** `/etc/agent-trace/rules.toml`이 없을 때의 동작이 PRD에 없다. 기본 규칙 파일의 위치(`packaging/`)가 DEC-021의 `src/` 구조와 겹친다.
- **Decision (2026-12-09):**
  - 동작(사용자 결정): 파일이 없으면 수집은 계속하고, 시작 로그에 규칙 파일이 없어 위험 경고가 비활성화되었다고 명확히 표시한다(영문: `rules file /etc/agent-trace/rules.toml not found; risk alerts are disabled`). 파일이 있는데 잘못되었으면 REQ-ALERT-2대로 시작을 멈춘다(파일·줄·이유).
  - README에 기본 규칙을 설치하는 sudo 명령을 적는다.
  - 화면(Claude 가정, 2026-12-10 수정): `daemon status`와 대시보드에 "규칙 꺼짐" 상태를 실시간으로 표시하려면 DaemonStatus에 필드를 추가해야 한다(계약 변경, 승인 안 됨). 그래서 이번 빌드는 데몬 시작 로그와 README에만 표시하고, 대시보드 세션 화면에는 "경고는 rules.toml 규칙에서만 나오며, 경고 0건이 안전하다는 뜻은 아니다"라는 고정 안내(ScopeNote)를 둔다. 실시간 표시가 필요하면 사용자 결정 후 additive 필드로 추가한다.
  - 위치(Claude 가정): 기본 규칙 파일은 `src/packaging/rules.toml`(모든 소스를 `src/` 아래에 둔다는 DEC-021과 맞춤).
- **Reason:** 사용자 결정(동작). 위치는 DEC-021과의 일관성.
- **Impact:** 데몬 시작 순서, `src/packaging/`, README.
- **Decided by:** 사용자(동작) / Claude 가정(위치)
- **Status:** 확인 대기
- **Verification:** 검증 대기

### DEC-032. GitHub 배포와 데스크톱 알림의 검증 방식
- **Related Requirement:** REQ-DEMO-1·2, REQ-BUILD-2, REQ-ALERT-5.
- **Issue:** Pages·Release는 원격 저장소와 공개 배포가 필요하고, WSL에는 데스크톱 알림 표시 환경이 없을 수 있다.
- **Decision (2026-12-09):** 정적 데모와 Pages·Release 워크플로는 구현한다. 실제 push, Pages 활성화, release 태그 생성은 별도 승인 전까지 보류한다. 제출 문서에는 로컬 데모 확인과 실제 GitHub 배포 검증을 구분해 기록한다. REQ-ALERT-5는 경고 발생과 데스크톱 알림 호출 경로를 테스트하고, 화면 표시를 WSL에서 확인할 수 없으면 실환경 검증 대기로 기록한다. 알림 전달이 실패해도 수집과 대시보드 경고가 계속 동작하는지 확인한다.
- **Reason:** 사용자 결정.
- **Impact:** `.github/workflows/`, 대시보드 데모 빌드, monitor 알림 경로.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증 대기

### DEC-033. 1단계 이후 제출 범위
- **Related Requirement:** DEC-017, PRD 전체 REQ/NFR.
- **Issue:** 1단계(RUN) 완료 후 나머지 요구사항의 범위.
- **Decision (2026-12-09):** RUN 흐름 검증은 1단계 완료다. PRD의 나머지 요구사항을 제출 범위에서 빼는 것은 승인되지 않았다. 마감까지 구현·검증을 계속하며, 다음 우선순위는 파일 접근 → 규칙 → 브라우저 경고·근거 표시 흐름이다. 토큰 마스킹이나 샘플 데이터는 위험 탐지 검증으로 집계하지 않는다.
- **Reason:** 사용자 결정.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** —

### DEC-034. OpenFile / ListOpenFiles (DEC-004 C-8)
- **Related Requirement:** REQ-FILE-4, REQ-DASH-4, CON-daemon-api(ListOpenFiles, 필드 미기재).
- **Issue:** Open Files 보기에 필요한 RPC·메시지 필드가 PDF에 없다(DEC-004에서 보류).
- **Decision (2026-12-09):** C-8 추천안: `OpenFile { ProcessRef process = 1; int32 fd = 2; string path = 3; uint32 flags = 4; bool existing_at_attach = 5; }`, `rpc ListOpenFiles(ListOpenFilesRequest{ session_id = 1 }) returns (ListOpenFilesResponse{ repeated OpenFile files = 1 })`. v1 additive.
- **Reason:** 사용자 결정. 검증 기준: 파일을 열고 있는 동안 목록에 나오고, 닫으면 사라진다.
- **Impact:** proto, 데몬 registry(열린 파일 상태), API, monitor·대시보드.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증 대기

### DEC-035. 데스크톱 알림 구현
- **Related Requirement:** REQ-ALERT-5, DEC-032.
- **Options:** (A) `notify-send` 명령 호출(새 의존성 없음) (B) D-Bus crate 추가.
- **Decision (2026-12-09):** A. 알림 호출 실패가 수집이나 대시보드 경고를 막지 않는다(실패 시 한 번 경고 후 계속). 호출 경로 검증과 실제 팝업 표시 여부는 따로 기록한다.
- **Reason:** 사용자 결정.
- **Impact:** monitor `run`(`src/monitor/cli/src/run.rs`)·`monitor`.
- **Decided by:** 사용자
- **Status:** 확인 대기
- **Verification:** 검증 대기

### DEC-036. 일정과 검증된 제출본의 분리
- **Related Requirement:** 과제 제출 조건(마감 2026-12-10 15:00 KST).
- **Decision (2026-12-09):** 13:30 기능 동결을 취소하고 15:00 KST까지 구현·검증을 계속한다(사용자). 기능이 통과할 때마다 제출 파일·README·검증 결과를 갱신한다. 마감까지 검증하지 못한 변경은 마지막으로 검증된 제출본에 섞지 않는다. 방식(Claude 가정): 검증된 상태는 `feature/001-daemon-build-skeleton` 브랜치 커밋으로 유지하고, 새 기능은 별도 브랜치(`feature/002-file-alerts` 등)에서 작업해 검증 후에만 합친다. 남은 PRD 항목은 미구현 또는 미검증으로 기록한다.
- **Reason:** 사용자 결정(일정·원칙).
- **Decided by:** 사용자(일정) / Claude 가정(브랜치 방식)
- **Status:** 확정
- **Change (2026-12-10 14:08, 사용자):** 마감을 2026-12-10 16:00 KST로 변경. 진행 중이던 최종 재현을 끝내고 통과한 버전을 `verified/final`로 보존한 뒤, 남은 시간에는 새 기능 없이 제출본으로 재현 가능한 미검증 항목 확인과 README·검증 기록 마무리.
- **Verification:** 검증된 상태마다 로컬 브랜치 `verified/*`로 보존(stage1-run, file-alerts, notify, file-changes, change-cwd, final). 외부 push 없음.

### DEC-037. 실패한 open과 `file_open` 규칙
- **Related Requirement:** REQ-ALERT-1·3, REQ-FILE-1.
- **Issue:** 없는 파일이나 권한이 없는 파일을 열려다 실패한 경우에도 경고를 낼지 PRD에 없다.
- **Options:** (A) 성공한 open에만 적용 (B) 실패도 적용 (C) 규칙 필드로 선택.
- **Decision:** A. 실패한 open은 이벤트로는 기록되지만(결과 `-errno`, 경로는 호출 인자 기준 best-effort) 경고는 없다.
- **Reason:** 경고는 "실제로 무엇이 일어났는지"를 알려야 한다. 열지 못한 파일을 "민감 파일 열기"로 표시하면 사용자가 오해한다.
- **Impact:** `src/daemon/lib/rules/rules.cpp`, 단위 테스트 `RulesMatch.AccessModes`, 특권 테스트 `FileProbeTest.OpenOnlyAndReadAreRecordedAndAlerted`.
- **Decided by:** Claude 가정 → 사용자 승인(2026-12-10: 실패한 열기는 기록하고 경고는 띄우지 않는 방향 유지)
- **Status:** 확정
- **Verification:** 단위 테스트 통과. 특권 테스트(사용자 실행, 2026-12-10)에서 없는 `.env` open이 `-ENOENT`로 기록되고 경고가 없음을 확인.

### DEC-038. 데몬 `--rules <path>` 옵션
- **Related Requirement:** REQ-ALERT-1(경로 `/etc/agent-trace/rules.toml`), CON-daemon-api "Daemon process interface".
- **Issue:** 테스트와 데모에서 `/etc`를 건드리지 않고 다른 규칙 파일로 데몬을 띄울 방법이 필요하다. 기존 `--socket`, `--db`와 같은 방식이다.
- **Decision:** `--rules <path>`를 추가한다. 기본값은 PRD대로 `/etc/agent-trace/rules.toml`.
- **Reason:** 테스트 격리. 기본 동작은 바뀌지 않는다.
- **Impact:** `src/daemon/src/main.cpp`, 사용법 문자열. 공개 데몬 인터페이스에 옵션 하나가 늘어난다.
- **Decided by:** Claude 가정 → 사용자 승인(2026-12-10)
- **Status:** 확정
- **Verification:** 일반 권한에서 잘못된/없는/기본 규칙 파일 처리 확인. 사용자가 `--rules src/packaging/rules.toml`로 실제 데몬 시작(2026-12-10).

### DEC-039. 경고 근거와 "Sensitive file opened / read" 판정
- **Related Requirement:** REQ-ALERT-3, REQ-DASH-5, DEC-030(표시 문구).
- **Issue:** 경고는 open 이벤트에 붙는다(DEC-030). "실제로 읽었는지"는 같은 핸들의 I/O 요약(FileIoSummary)을 봐야 알 수 있다. 어디서 판정할지 정해야 한다.
- **Decision:** 모니터 서버가 세션의 저장된 이벤트에서 계산한다(`src/monitor/server/src/evidence.rs`, `GET /api/sessions/{id}/alerts`). 같은 프로세스·fd·경로의 I/O 요약 중 그 핸들이 닫히기 전 것을 본다. 읽기 실제 바이트가 0보다 크면 "Sensitive file read", 아니면 "Sensitive file opened". 근거로 프로그램(마지막 exec 경로·마스킹된 인자·PID), 시각, 파일, 열기 모드, 관측 결과, 규칙 ID와 설명을 함께 보여 준다.
- **Reason:** 계약 변경 없이 저장된 기록만으로 판정할 수 있고, 데몬 재시작 후 재조회에도 같은 결과가 나온다.
- **Impact / 한계:** 읽기 집계는 커널의 열린 파일(struct file) 단위다. 그래서 fd를 물려받은 자식 프로세스가 읽은 바이트도 그 핸들을 연 프로세스의 경고에 "read"로 잡힌다(읽은 프로세스가 따로 표시되지는 않는다). mmap·sendfile·splice·io_uring 읽기는 집계되지 않으므로(REQ-FILE-5) 그 경우 "opened"로 남는다.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 모니터 단위 테스트(evidence). 실제 데몬 RUN 2건(열기만 → "Sensitive file opened", `cat` → "Sensitive file read", 40 B)을 사용자가 브라우저에서 확인, 데몬 재시작 후에도 같은 근거(docs/DEV_LOG.md 2026-12-10).

### DEC-040. 의뢰인 목적에 대한 사용자 해석 (PRD 원문과 구분)
- **Related Requirement:** PRD 첫 사용 시나리오(민감 파일 경고에서 시작해 해당 프로그램의 후속 행동을 확인), REQ-ALERT-3, REQ-DASH-2·5.
- **PRD 원문:** 요구사항은 REQ/NFR 표에 있는 그대로다. 이 항목은 PRD를 바꾸지 않는다.
- **사용자 해석 (2026-12-10, PRD 작성자에게 확인하지 않음):** 의뢰인의 핵심 목적은 AI에게 일을 맡긴 뒤 자기 컴퓨터에서 실제로 어떤 일이 있었는지 직접 확인하는 것이다. 근거는 위 첫 사용 시나리오.
- **이 해석으로 정한 검증 기준(사용자 결정):**
  - 경고가 뜨는 것만이 아니라, 화면에서 어떤 프로그램이 언제 어느 파일에 무엇을 했고 왜 경고가 떴는지 따라갈 수 있어야 한다.
  - 열기만 한 경우와 실제 읽은 경우를 구분한다.
  - 규칙이 꺼져 있거나 수집 범위 밖인 행동을 "검사 결과 문제 없음"으로 오해하지 않게 표시한다.
  - 제출물은 PRD 작성자가 이어서 개발할 코드로 마무리한다. README만으로 빌드·실행·데모를 재현할 수 있어야 하고, 구현 현황은 검증 증거와 남은 작업을 연결한다.
  - 새 기능 추가 요청이 아니다. 합의한 PRD 범위 안에서 우선순위와 검증·문서에만 반영한다.
- **Impact:** 대시보드 경고 카드·ScopeNote(DEC-031, DEC-039), README, 구현 현황 문서.
- **Decided by:** 사용자(해석과 기준)
- **Status:** 확인 대기 (PRD 작성자 확인 전)
- **Verification:** —

### DEC-041. 로컬 lint 도구
- **Related Requirement:** REQ-BUILD-1(CI의 lint), DEC-019.
- **Issue:** `make lint`는 clang-tidy-19를 쓴다. WSL 작업 환경에는 clang-tidy-18만 있고, 18은 이 프로젝트의 C++23 `std::expected`를 해석하지 못해 기존 파일에서도 오류가 난다.
- **Decision:** 로컬에서는 C++ lint를 "미검증"으로 기록한다. 도구 설치(`sudo apt install clang-tidy-19`)는 사용자 결정 사항이다. 새 코드의 cognitive-complexity 같은 지적은 CI에서 실패할 수 있다.
- **Decided by:** Claude 가정
- **Status:** 확인 대기
- **Verification:** 사용자가 clang-tidy-19(19.1.1) 설치(2026-12-10 13시대). `make lint-daemon` exit 2, 지적 47건(대부분 이전 단계 코드). 마감 전 수정하지 않음 — 미해결로 남김.

### DEC-042. 알림 동작 세부와 `AGENT_TRACE_NOTIFY_SEND`
- **Related Requirement:** REQ-ALERT-5, DEC-035.
- **Issue:** 알림을 언제 어떻게 보내는지(대상 경고, 실패 시 재시도, 이미 있던 경고)와, 데스크톱 없이 호출 경로를 시험하는 방법이 PRD에 없다.
- **Decision:** critical 경고마다 1회 호출. `agent-trace run` 세션은 그 run 프로세스만 알리고, `monitor`는 run 세션을 알리지 않는다(같은 경고로 두 번 뜨지 않게, 2026-12-10 추가). 첫 실패 후 경고 1줄을 출력하고 그 프로세스에서는 더 호출하지 않는다. `monitor`는 시작 전에 저장된 경고를 다시 알리지 않는다. 테스트용으로 `AGENT_TRACE_NOTIFY_SEND` 환경 변수가 호출할 프로그램을 바꾼다(인자는 notify-send와 같음).
- **Reason:** 알림이 안 되는 환경에서 매 경고마다 실패 메시지가 쌓이지 않게 하고, 데스크톱 없이도 호출 내용을 확인하기 위해.
- **Impact:** `src/monitor/cli/src/notify.rs`, `run.rs`, `main.rs`. 문서화되지 않은 환경 변수 하나.
- **Decided by:** Claude 가정 → 사용자 승인(2026-12-10, 현재 방식으로 진행)
- **Status:** 확정
- **Verification:** 실제 데몬으로 실패 경고·호출 인자·monitor 경로 확인(DEV_LOG 2026-12-10). 실제 팝업: WSLg 세션 버스에 `org.freedesktop.Notifications`가 없어 notify-send 단독으로도 exit 1(ServiceUnknown). 실환경 검증 대기.

### DEC-043. 파일 변경 경로와 생성 판정
- **Related Requirement:** REQ-FILE-3.
- **Issue:** 삭제·이름 변경 훅에서는 `bpf_d_path`를 쓸 수 없어 시스템 호출 인자(상대 경로일 수 있음)만 얻는다. 무엇을 "생성"으로 볼지(이미 있던 파일의 `O_CREAT` open, 실패한 생성)도 PRD에 없다.
- **Decision:** (사용자) 같은 상대 경로를 서로 다른 폴더에서 지웠을 때 대상이 구분돼야 하고, 기준 폴더를 확인할 수 없으면 경로를 추정해 붙이지 말고 상대 경로만 확인됐다고 표시한다. (Claude 가정) 프로브가 호출 시점에 `task->fs->pwd`에서 dentry를 거슬러 올라가며 cwd를 읽는다(`fs->root`에서 멈춤, 마운트 경계 포함, 깊이 64). 읽지 못하면 상대 경로로 저장하고 대시보드가 "relative path only; base directory unknown"을 표시한다. 나중에 읽는 `/proc/<pid>/cwd`는 쓰지 않는다. 디렉터리 fd 기준 상대 경로도 그대로 둔다. 생성은 open이 실제로 파일을 만든 경우(`FMODE_CREATED`)와 `mkdir`이고, 실패한 `O_CREAT` open·mkdir는 결과 코드와 함께 실패한 생성으로 기록한다. 이미 있던 파일을 `O_CREAT`로 연 것은 생성이 아니다. truncate/ftruncate는 x86_64 시스템 호출 진입점에 훅한다(내부 함수가 인라인되어 누락됨, DEV_LOG).
- **Impact:** `process.bpf.c`, `registry.cpp`, README "Not recorded by this build".
- **Decided by:** 사용자 결정(2026-12-10: 기준 폴더를 확보하지 못하면 경로를 추정하지 않고, 상대 경로와 기준 폴더를 모른다는 표시를 남긴다) / Claude 가정(호출 시점 cwd를 읽는 구현 방식)
- **Status:** 확정
- **Verification:** 작업본 특권 테스트 7/7(`41ae4ed`, `SameRelativeDeleteInTwoDirectoriesIsDistinguished` 포함). 실제 데몬 `41ae4ed` + 브라우저: `sh -c 'cd project-a && rm target.txt && cd ../project-b && rm target.txt'` → `unlink /tmp/agent-trace-demo-two-dirs/project-a/target.txt`, `…/project-b/target.txt` 두 줄(DEV_LOG 2026-12-10). 최종 특권 8/8(`FailedOpensInTwoDirectoriesAreDistinguished` 포함). 디렉터리 fd 기준 경로의 "relative path only; base directory unknown" 표시는 실제 커널·브라우저에서 확인(세션 `01a25e5b-04d3-…`). cwd를 읽지 못하는 경우는 단위 테스트로만 확인.

### DEC-044. 경고 카드 제목: 기본 제공 비밀 파일 규칙과 그 밖의 규칙
- **Related Requirement:** REQ-ALERT-3(경고 표시), DEC-030, DEC-040.
- **Issue:** `file_open` 경고 카드 제목이 규칙과 상관없이 "Sensitive file read/opened"라서, `demo-notes` 같은 일반 규칙도 민감 파일처럼 보였다.
- **Decision:** 기본 제공 비밀 파일 규칙(`src/packaging/rules.toml`의 `secret-…`)은 기존 제목을 유지하고, 그 밖의 규칙은 "File access alert"로 표시한다. 카드의 Why 줄에 규칙 id와 규칙 `description`, Observed 줄에 실제 읽음 여부가 나온다. `secret-` 접두사는 기본 제공 규칙의 문구만 정하는 임시 방식이며, 사용자 규칙의 일치·경고 생성에는 아무 영향이 없다(README에 명시).
- **Reason:** 일반 규칙을 민감 파일로 오해하지 않게.
- **Impact:** `src/monitor/server/src/evidence.rs`, README "테스트 규칙 추가 예시".
- **Decided by:** 사용자 결정(2026-12-10: `secret-` 접두사를 제목 선택에 쓰는 임시 방식으로 확정. 사용자 규칙은 접두사가 필요 없다는 점을 README에 설명)
- **Status:** 확정(임시)
- **Verification:** 단위 테스트 `user_rules_get_a_neutral_title`. 브라우저(작업본 `536507b`, 2026-12-10 13:43): `.env` 카드 "Sensitive file read" + `secret-dotenv`, `notes.txt` 카드 "File access alert" + `demo-notes: Demo: notes.txt …`.

### DEC-045. Open Files: 닫힌 fd와 메모리 매핑
- **Related Requirement:** REQ-FILE-4, REQ-DASH-4.
- **Issue:** 목록에서 빼는 시점이 핸들의 마지막 close(`__fput`)였다. 라이브러리·로케일 파일은 `mmap` 후 fd를 닫아도 매핑이 핸들을 붙잡아, `/proc/<pid>/fd`에 없는데도 예전 fd 번호로 남았다.
- **Decision:** (사용자 완료 기준) RUN에서 연 파일은 나오고 닫으면 사라지며, fd를 닫은 매핑 파일은 현재 열린 파일로 보이지 않는다. (Claude 가정) `__x64_sys_close` 진입에서 fd 테이블로 핸들을 찾아, 그 핸들을 연 프로세스가 연 때의 fd 번호를 닫을 때만 이벤트를 보내고 목록에서 뺀다. 닫힘 요약(`file_close`, 읽기·쓰기 합계)은 그대로 마지막 close에 기록한다. 상속된 fd·`dup`은 별도 행이 아니고, `close_range`·`dup2`로 덮어쓴 fd·exec의 CLOEXEC는 다루지 않는다(마지막 close나 세션 종료 때 빠짐).
- **Impact:** `process.bpf.c`(`on_close_enter`, `fd_file`), `kernel_events.h`(`AT_EVENT_FD_CLOSE`), `registry.cpp`, README REQ-FILE-4.
- **Decided by:** 사용자(완료 기준) / Claude 가정(구현 범위) → 사용자 승인(2026-12-10 14:3x: README에 적은 한계 — 상속·복제·특수 닫기, WATCH — 를 남은 범위로 유지하는 조건으로 이번 제출본에 승인)
- **Status:** 확정
- **Verification:** 특권 테스트 9/9(`MappedFileLeavesOpenFilesWhenItsFdCloses`, 커밋 `7594263`, 사용자 실행). 브라우저(데몬 `7594263`) + 같은 시각 `/proc/<pid>/fd` 비교(DEV_LOG 2026-12-10 14:23).

### DEC-046. 보존 기간(REQ-STORE-2) 구현 범위
- **Related Requirement:** REQ-STORE-2, FEAT-012.
- **Issue:** PRD는 `/etc/agent-trace/config.toml`의 `retention_days`(기본 30, 0은 모두 보존)로 종료 후 기간이 지난 세션을 시작 시와 하루 한 번 지우라고 한다. 설정 파일의 다른 키(마스킹 패턴, enable 플래그)와 잘못된 값 처리, 상태별 기준은 정해져 있지 않다.
- **Decision:** (Claude 가정) 이번 제출본은 `retention_days`만 읽고 다른 키는 무시한다. 파일이 없으면 30일. 0 이상의 정수가 아니면 `file:line: reason`으로 시작을 멈춘다(규칙 파일과 같은 방식, DEC-031). 기준은 종료 시각(`ended_at`)이며 ACTIVE가 아닌 모든 상태(ended, stopped, interrupted)가 대상, ACTIVE는 지우지 않는다. 세션과 그 이벤트·경고를 한 트랜잭션에서 지운다. 시작할 때 한 번, 이후 24시간마다(폴링 스레드). 데몬 옵션 `--config <path>` 추가.
- **Impact:** `src/daemon/lib/store/retention.{h,cpp}`, `store.cpp`(`delete_ended_before`), `src/main.cpp`, README.
- **Decided by:** Claude 가정(사용자: 별도 작업본·별도 테스트 DB에서 검증 지시)
- **Status:** 확인 대기
- **Verification:** 단위 테스트 2개. 특권 9/9(사용자, `3c56b72`). 실제 데몬 `3c56b72` + 별도 DB `/var/lib/agent-trace/retention-test.db`, `retention_days = 1`: 오래된 세션 1개 삭제, 최근 세션 유지(API·브라우저, DEV_LOG 2026-12-10). 24시간 반복은 기다려 확인하지 않음.
