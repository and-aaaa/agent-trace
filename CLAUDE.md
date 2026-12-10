# CLAUDE.md — agent-trace 과제 작업·기록 규칙

이 파일은 이 과제(PRD 기반 프로토타입 구현)의 작업 규칙이다. PRD가 말하는 원본 harness(root/daemon/monitor CLAUDE.md)는 제공되지 않았다(DECISION.md DEC-002).

## 역할과 일정
- 구현은 Claude, 제품 요구사항 해석과 PRD 빈칸의 최종 결정은 사용자가 한다.
- 제출 마감 2026-12-10 16:00 KST(14:08에 15:00에서 변경). 13:30 기능 동결은 취소(DEC-036). 14:08 이후에는 새 기능 없이 미검증 항목 확인과 문서 마무리. 마감까지 검증하지 못한 변경은 마지막으로 검증된 제출본에 섞지 않는다.
- 제출 기준: WSL `~/agent-trace` Git 저장소.
- 사용자에게 보내는 모든 답변·보고·질문은 한국어로 쓴다. 기능 ID(FEAT-, REQ-, NFR-, DEC-)와 기술 용어, 명령어는 원문 표기를 유지한다. 코드·주석·커밋 메시지는 영어.

## 원문과 기록
- `PRD.md`: 제공된 PDF(agent-trace-PRD-en-comprehensive.pdf)의 변환본. **수정하지 않는다.** 보완·해석은 넣지 않는다. 판단이 갈리면 PDF가 기준.
- `DECISION.md`(루트, 기준 파일): PRD의 누락·모호함·충돌·예외 처리, 기술 제약으로 달라진 요구사항, Claude가 가정해 정한 기능·구현 방식을 기록한다.
  - 필드: Decision ID(DEC-NNN), Related Requirement, Issue, Options, Decision, Reason, Impact, Decided by, Status, Verification.
  - `Decided by`: 사용자 / Claude 가정 / 미결정. `Status`: PRD 작성자 사후 검토 전에는 `확인 대기`, 사용자 결정 전에는 `결정 대기`. 구현 검증 결과는 `Verification`에 따로 적는다.
  - 기존 D-/P-/C- 번호는 대응표로만 추적한다. `docs/DECISIONS.md`는 이력 보존용이며 더 수정하지 않는다.
- `docs/DEV_LOG.md`: 목표, 변경 파일, 선택 이유, 실행 명령과 결과(종료 코드), 미실행 테스트와 이유, 다음 완료 기준. 일반적인 빌드 오류 수정과 테스트 출력은 여기에 적는다.
- `docs/PROTO_RECONSTRUCTION.md`: proto 재구성 결정 항목(C-n) 상세.

## 확인 없이 진행하는 일
파일 조회, 코드 수정, 일반(비특권) 빌드·테스트, DEV_LOG 업데이트, 이미 확정된 결정의 기록. 조회·검증은 한 번에 묶어 실행한다.

## 반드시 사용자에게 묶어서 묻는 일
- sudo/root 실행: Claude는 실행하지 않는다. 실행 폴더, 정확한 명령, 기대 출력을 준다.
- 삭제, 광범위한 권한 변경(chmod 등), 기존 작업을 덮어쓸 수 있는 복사.
- PRD 빈칸에 대한 새 결정, 제출 범위 변경, 기술 스택이나 공개 CLI/API 변경, 핵심 기능·보안·비용에 영향을 주는 새 결정.
- 물을 때는 실행할 일, 영향받는 파일, 판단할 항목을 한 묶음으로 보여 준다. 답을 기다리는 동안 독립 작업은 계속하되 해당 사항은 임의로 확정하지 않는다.

## 검증 보고
- 생성한 예시 이벤트를 실제 수집 검증으로 보고하지 않는다.
- 다음을 구분해 보고한다: (a) 빌드 성공 (b) 실제 eBPF 부착 (c) 실제 이벤트 관측(세션 수집). 사용자가 특권 테스트를 실행해 결과를 주기 전에는 (b)(c)를 통과로 처리하지 않는다.
- 실행하지 않은 테스트는 이유와 함께 목록으로 남긴다.

## 보안·개인정보
- 민감값 마스킹, 로컬 저장, 로컬 대시보드(127.0.0.1), 일반 사용자와 데몬의 권한 분리를 설계 초기부터 반영한다.
- 데모와 테스트에는 가짜 민감값만 쓴다. 실제 비밀, 개인 경로, 비공개 주소를 넣지 않는다.
- 외부 서비스로 사용자 정보를 보내지 않는다.

## 계약과 범위
- `src/proto/`는 PDF에서 재구성한다(DEC-003). PDF에 없는 번호·타입은 DEC-004 결정 후 확정한다. 확정 후 v1은 additive 변경만.
- 기능별 Scope Lock(PRD의 FEAT 스펙)을 따른다. 범위 밖 파일이 필요하면 먼저 알린다. 과제 제출 문서는 예외(DEC-015).
- 소스 위치: `src/daemon/`, `src/monitor/`, `src/proto/`(DEC-021). 빌드 산출물은 루트 `build/`.
- PID는 agent-traced가 실행되는 PID namespace 기준이다(DEC-005).

## 작업 환경
- 작업 사본: WSL Ubuntu-24.04 `/home/dev/agent-trace`. 빌드·테스트는 여기서만 한다. OneDrive 원본(`C:\Users\ASUS\OneDrive\Desktop\Work\agent-trace`)은 보존하고 수정하지 않는다(DEC-007).
- Windows Git Bash에서 WSL 명령 실행: 스크립트 파일을 만들고 `MSYS_NO_PATHCONV=1 wsl.exe -d Ubuntu-24.04 -- bash /mnt/c/.../script.sh`. 인라인 `bash -c '...$var...'`는 변수가 사라진다.
- `\\wsl.localhost\...` 경로로 파일을 편집하면 기존 0777 파일이 0644로 바뀔 수 있다. 권한을 유지해야 하는 파일은 WSL 안에서 `sed -i` 등으로 고치고, 바뀐 경우 DEV_LOG에 남긴다.
- 커밋·푸시는 사용자가 요청할 때만 한다. 브랜치는 `feature/<NNN>-<slug>`.
