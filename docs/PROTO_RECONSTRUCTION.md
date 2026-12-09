# proto 재구성 계약 결정 항목 (D-2 → P-9)

대상: `src/proto/agenttrace/v1/daemon.proto` (package `agenttrace.v1`, service `DaemonService`), `src/proto/google/rpc/{status,error_details}.proto`. (2026-12-09 DEC-021로 `proto/`에서 이동. 아래 본문의 경로는 이동 전 표기.)
근거 문서: PRD v3.0 PDF — CON-daemon-api(“Data types” 발췌, Operations 표, Error contract, Guarantees), daemon.md 저장소 스키마, monitor.md HTTP API, architecture/contract changelog.
상태: **결정 대기**. 아래 항목에 답을 받은 뒤 `.proto`를 작성하고 protoc로 검증한다.

## A. PDF 그대로 옮기는 부분 (결정 불필요, 확인만)

| 메시지 | 필드(번호) |
|---|---|
| ProcessRef | pid=1 (uint32), start_time_ticks=2 (uint64) |
| SessionKind | UNSPECIFIED=0, RUN=1, WATCH=2 (값 이름은 `SESSION_KIND_` 접두사) |
| SessionStatus | UNSPECIFIED=0, ACTIVE=1, ENDED=2, STOPPED=3, INTERRUPTED=4 (`SESSION_STATUS_` 접두사) |
| Session | id=1, kind=2, status=3, owner_uid=4, root=5, command_line=6, started_at_unix_ns=7, ended_at_unix_ns=8, event_count=9, alert_count=10, lost_event_count=11, incomplete=12, live_process_count=13, joined_existing=14 |
| Event | session_id=1, seq=2, time_unix_ns=3, process=4, tid=5, alerts=6 (repeated Alert); oneof body: process_created=10, process_exec=11, process_exit=12, file_open=20, file_close=21, file_io=22, file_change=23, tcp=30, udp=31, dns=32, unix_connect=33, loss=40 |
| Alert | rule_id=1, description=2, severity=3, session_id=4, event_seq=5, time_unix_ns=6 |
| EventFilter | types=1 (repeated EventType, OR), process=2, path_glob=3, domain_glob=4, alerts_only=5 |
| 오류 | ErrorInfo domain "agenttrace", reason 8종과 gRPC code 매핑(PDF 표) |

## B. 결정 항목 (PDF에 번호·타입·이름이 없음)

각 항목: 근거 / 선택지 / 추천. “추천안 일괄 승인 + 예외만 지정” 방식으로 답해도 된다.

**C-1. 미기재 필드 번호 정책**
- 근거: 발췌는 “some fields and messages are omitted”. 원본 번호를 알 수 없음.
- 선택지: (a) 메시지마다 PDF 최대 번호 다음부터 순서대로 부여 (b) 15부터 등 큰 간격으로 부여.
- 추천: (a). 재구성본은 원본과 wire 호환을 주장하지 않는다고 파일 머리에 명시.

**C-2. Session의 severity별 알림 수** (changelog “per-severity alert counts”, 스키마 critical_alert_count·warn_alert_count)
- 추천: `uint64 critical_alert_count = 15; uint64 warn_alert_count = 16;` (info/other = alert_count − critical − warn, monitor.md 정책과 일치).

**C-3. DaemonStatus** (Operations: version, API version "v1", start time, boot time, active own sessions, tracing available)
- 추천: `string version=1; string api_version=2; int64 started_at_unix_ns=3; int64 boot_time_unix_ns=4; uint32 active_session_count=5; bool tracing_available=6;`
- 선택점: “active own sessions”를 개수로 할지 ID 목록으로 할지 → 추천은 개수(`daemon status`가 “active session count”를 출력, REQ-CLI-1).

**C-4. 요청/응답 메시지**
- StartSessionRequest: `kind=1, pid=2 (uint32), expected_start_time_ticks=3 (uint64), command_line=4`.
- StopSessionRequest / GetSessionRequest: `session_id=1`.
- ListSessionsRequest: `repeated SessionStatus statuses=1; int64 started_after_unix_ns=2; int64 started_before_unix_ns=3; uint32 page_size=4; string page_token=5;` → Response `repeated Session sessions=1; string next_page_token=2;`
- ListEventsRequest: `session_id=1, filter=2, after_seq=3 (uint64), page_size=4` → Response `repeated Event events=1; bool has_more=2;` (선택점: 다음 커서를 별도 필드로 줄지 — 추천은 마지막 event.seq를 클라이언트가 after_seq로 사용, `has_more`만 추가).
- StreamEventsRequest: `session_id=1, filter=2, after_seq=3`.
- ListProcessesRequest: `session_id=1, page_size=2, page_token=3` → Response `repeated ProcessInfo processes=1; string next_page_token=2;` (page token = 마지막 first_seq, contract 명시).
- ListOpenFilesRequest: `session_id=1` → Response `repeated OpenFile files=1;`
- StreamAlertsRequest: `Severity min_severity=1` (해당 이상만).
- 범위 시간 필드: 0이면 제한 없음.

**C-5. enum**
- Severity: `SEVERITY_UNSPECIFIED=0, SEVERITY_INFO=1, SEVERITY_WARN=2, SEVERITY_CRITICAL=3`.
- EventType: body 종류와 1:1 — `EVENT_TYPE_UNSPECIFIED=0, PROCESS_CREATED=1, PROCESS_EXEC=2, PROCESS_EXIT=3, FILE_OPEN=4, FILE_CLOSE=5, FILE_IO=6, FILE_CHANGE=7, TCP=8, UDP=9, DNS=10, UNIX_CONNECT=11, LOSS=12` (모두 `EVENT_TYPE_` 접두사).
- 선택점: 대시보드 필터 단위(“process / file / network”)를 별도 enum으로 둘지 → 추천은 위 세분 enum, 묶음은 UI에서 처리.

**C-6. body 메시지 필드** (PDF 주석의 필드 목록을 타입으로 확정)
- ProcessCreated: `parent=1 (ProcessRef), existing_at_attach=2`.
- ProcessExec: `path=1, repeated string argv=2 (masked), cwd=3, existing_at_attach=4, path_truncated=5, argv_truncated=6`.
- ProcessExit: `oneof { int32 exit_code=1; int32 signal=2; }`, `bool core_dumped=3` (선택점: core dump 표시 — PDF에 없음, 추천은 제외).
- FileOpen: `path=1, uint32 flags=2 (open(2) 원값), int32 result=3 (0 또는 -errno), int32 fd=4, path_truncated=5, path_best_effort=6` (실패한 open의 경로는 best-effort, PRD 5.3).
- FileClose: `path=1, fd=2`.
- FileIoSummary: `path=1, fd=2, IoCounters read=3, IoCounters write=4, bool final=5`; `IoCounters { calls=1, requested_bytes=2, actual_bytes=3, errors=4 }` (모두 uint64).
- FileChange: `enum op {CREATE, UNLINK, RENAME, TRUNCATE}=1, path=2, new_path=3, int32 result=4` (선택점: mkdir을 CREATE로 볼지 — 훅 목록에 mkdir 포함, 추천은 CREATE에 포함하고 `is_directory=5` 추가).
- TcpEvent: `enum op {CONNECT, ACCEPT, CLOSE}=1, Endpoint local=2, Endpoint peer=3, uint64 bytes_sent=4, uint64 bytes_received=5, int32 result=6, string domain=7, bool domain_best_effort=8`; `Endpoint { bytes address=1 (4 또는 16바이트); uint32 port=2; }`.
- UdpFlow: `peer=1, datagrams_sent=2, datagrams_received=3, bytes_sent=4, bytes_received=5, first_unix_ns=6, last_unix_ns=7, domain=8, domain_best_effort=9`.
- DnsQuery: `name=1, uint32 type=2 (QTYPE 숫자), repeated bytes answers=3, bool truncated=4`.
- UnixConnect: `path=1, int32 result=2`.
- Loss: `uint64 dropped=1` (직전 Loss 이후 수).

**C-7. ProcessInfo** (ListProcesses: parent, latest exec, exit, first_seq; 스키마 processes 테이블)
- 추천: `process=1, parent=2, path=3, repeated argv=4, cwd=5, existing_at_attach=6, uint64 first_seq=7, int64 first_seen_unix_ns=8, bool exited=9, oneof {exit_code=10, signal=11}, int64 exited_at_unix_ns=12`.

**C-8. OpenFile** (ListOpenFiles, 와이어프레임 Process/FD/Path/Access)
- 추천: `process=1, int32 fd=2, path=3, uint32 flags=4, bool existing_at_attach=5`. 접근 모드(read/write)는 flags에서 UI가 계산.

**C-9. EventFilter.include_descendants** (changelog 추가 항목) → 추천 `bool include_descendants = 6;`

**C-10. ErrorInfo metadata 키**
- 추천: PROCESS_IN_SESSION → `session_id`; SLOW_CONSUMER → `last_seq`(StreamEvents), StreamAlerts에서는 생략. 그 외 reason은 metadata 없음.

**C-11. google/rpc 파일 출처**
- 추천: googleapis GitHub 기본 브랜치의 특정 commit에서 `google/rpc/status.proto`, `google/rpc/error_details.proto`를 수정 없이 복사하고 commit hash를 README/리포트에 기록. (`error_details.proto`는 protoc 내장 `google/protobuf/duration.proto`를 import.)

**C-12. 언어별 옵션**
- 추천: `option go_package` 등 다른 언어 옵션은 넣지 않음. C++ namespace는 package에서 자동(`agenttrace::v1`).

## C. proto와 별도로 이미 걸려 있는 해석 문제

- P-10(“host PID namespace” 해석)은 ProcessRef.pid 의미에 직접 영향 → C 항목과 함께 결정 필요.
