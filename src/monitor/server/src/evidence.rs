//! Alert evidence: for each alert of a session, the facts a user needs to
//! follow it — which program, when, which file, what it did — computed from
//! the session's stored events.
//!
//! A `file_open` alert means the file was opened in a mode the rule names
//! (rules.toml `access`). For the shipped secret rules (rule id `secret-…`)
//! it is titled "Sensitive file read" only when a read of that handle
//! returned data, otherwise "Sensitive file opened". Any other rule gets the
//! neutral "File access alert"; the card shows the rule's own description and
//! what was observed. The `secret-` prefix only picks this wording for the
//! shipped rules (DEC-044): a user rule needs no prefix to match or alert.

use std::collections::HashMap;

use api_types::{AlertEvidence, Event, EventBody, IoCounters, Observed, ProcessRef};

pub const TITLE_READ: &str = "Sensitive file read";
pub const TITLE_OPENED: &str = "Sensitive file opened";
pub const TITLE_FILE_ALERT: &str = "File access alert";

/// Shipped secret rules (src/packaging/rules.toml) are named `secret-…`.
fn is_secret_rule(rule_id: &str) -> bool {
    rule_id.starts_with("secret-")
}

type Key = (u32, u64);

fn key(p: &ProcessRef) -> Key {
    (p.pid, p.start_time_ticks)
}

/// Evidence for every alert in `events` (all events of one session, in seq
/// order), in event order.
pub fn alert_evidence(events: &[Event]) -> Vec<AlertEvidence> {
    // Last exec of each process up to each event.
    let mut programs: HashMap<Key, (String, Vec<String>)> = HashMap::new();
    let mut out = Vec::new();
    for (i, e) in events.iter().enumerate() {
        if let EventBody::ProcessExec { path, argv, .. } = &e.body {
            programs.insert(key(&e.process), (path.clone(), argv.clone()));
        }
        if e.alerts.is_empty() {
            continue;
        }
        let (executable, argv) = programs.get(&key(&e.process)).cloned().unwrap_or_default();
        let (path, access, fd) = match &e.body {
            EventBody::FileOpen {
                path, access, fd, ..
            } => (path.clone(), access.clone(), *fd),
            EventBody::ProcessExec { path, .. } => (path.clone(), String::new(), -1),
            EventBody::FileClose { path, fd } | EventBody::FileIo { path, fd, .. } => {
                (path.clone(), String::new(), *fd)
            }
            EventBody::FileChange { path, .. } => (path.clone(), String::new(), -1),
            _ => (String::new(), String::new(), -1),
        };
        let is_open = matches!(e.body, EventBody::FileOpen { result: 0, .. });
        let (observed, read, close_seq) = if is_open {
            handle_activity(&events[i + 1..], e, &path, fd)
        } else {
            (Observed::NotApplicable, IoCounters::default(), 0)
        };
        for alert in &e.alerts {
            let title = match observed {
                Observed::NotApplicable => alert.description.clone(),
                _ if !is_secret_rule(&alert.rule_id) => TITLE_FILE_ALERT.to_string(),
                Observed::Read => TITLE_READ.to_string(),
                Observed::OpenedNotRead | Observed::OpenNoReadYet => TITLE_OPENED.to_string(),
            };
            out.push(AlertEvidence {
                alert: alert.clone(),
                title,
                event_seq: e.seq,
                time_unix_ns: e.time_unix_ns,
                event_type: e.body.type_name().to_string(),
                process: e.process.clone(),
                executable: executable.clone(),
                argv: argv.clone(),
                path: path.clone(),
                access: access.clone(),
                fd,
                observed: observed.clone(),
                read: read.clone(),
                close_seq,
            });
        }
    }
    out
}

/// Reads of the handle opened by `open`: its I/O summaries until its close.
fn handle_activity(
    later: &[Event],
    open: &Event,
    path: &str,
    fd: i32,
) -> (Observed, IoCounters, u64) {
    let same =
        |e: &Event, p: &str, f: i32| key(&e.process) == key(&open.process) && p == path && f == fd;
    let mut read = IoCounters::default();
    for e in later {
        match &e.body {
            EventBody::FileIo {
                path: p,
                fd: f,
                read: r,
                ..
            } if same(e, p, *f) => {
                // Summaries carry totals since the open.
                if r.calls >= read.calls {
                    read = r.clone();
                }
            }
            EventBody::FileClose { path: p, fd: f } if same(e, p, *f) => {
                let observed = if read.actual_bytes > 0 {
                    Observed::Read
                } else {
                    Observed::OpenedNotRead
                };
                return (observed, read, e.seq);
            }
            _ => {}
        }
    }
    let observed = if read.actual_bytes > 0 {
        Observed::Read
    } else {
        Observed::OpenNoReadYet
    };
    (observed, read, 0)
}

#[cfg(test)]
mod tests {
    use super::*;
    use api_types::Alert;

    fn ev(seq: u64, pid: u32, body: EventBody, alerts: Vec<Alert>) -> Event {
        Event {
            session_id: "s".into(),
            seq,
            time_unix_ns: 1000 + seq as i64,
            process: ProcessRef {
                pid,
                start_time_ticks: 5,
            },
            tid: pid,
            body,
            alerts,
        }
    }

    fn critical() -> Vec<Alert> {
        vec![Alert {
            rule_id: "secret-dotenv".into(),
            description: "Sensitive file: environment secrets (.env)".into(),
            severity: "critical".into(),
        }]
    }

    fn exec(seq: u64, pid: u32, path: &str) -> Event {
        ev(
            seq,
            pid,
            EventBody::ProcessExec {
                path: path.into(),
                argv: vec![path.rsplit('/').next().unwrap().into(), ".env".into()],
                cwd: "/home/demo".into(),
                existing_at_attach: false,
                path_truncated: false,
                argv_truncated: false,
            },
            vec![],
        )
    }

    fn open(seq: u64, pid: u32, fd: i32) -> Event {
        ev(
            seq,
            pid,
            EventBody::FileOpen {
                path: "/srv/app/.env".into(),
                flags: 0,
                access: "read".into(),
                result: 0,
                fd,
                path_truncated: false,
                path_best_effort: false,
            },
            critical(),
        )
    }

    fn io(seq: u64, pid: u32, fd: i32, bytes: u64, final_: bool) -> Event {
        ev(
            seq,
            pid,
            EventBody::FileIo {
                path: "/srv/app/.env".into(),
                fd,
                read: IoCounters {
                    calls: if bytes > 0 { 2 } else { 0 },
                    requested_bytes: if bytes > 0 { 262_144 } else { 0 },
                    actual_bytes: bytes,
                    errors: 0,
                },
                write: IoCounters::default(),
                final_,
            },
            vec![],
        )
    }

    fn close(seq: u64, pid: u32, fd: i32) -> Event {
        ev(
            seq,
            pid,
            EventBody::FileClose {
                path: "/srv/app/.env".into(),
                fd,
            },
            vec![],
        )
    }

    #[test]
    fn user_rules_get_a_neutral_title() {
        let mut opened = open(2, 10, 3);
        opened.alerts = vec![Alert {
            rule_id: "demo-notes".into(),
            description: "Test rule: demo notes file read".into(),
            severity: "warn".into(),
        }];
        let events = vec![
            exec(1, 10, "/usr/bin/cat"),
            opened,
            io(3, 10, 3, 35, true),
            close(4, 10, 3),
        ];
        let ev = alert_evidence(&events);
        assert_eq!(ev.len(), 1);
        assert_eq!(ev[0].title, TITLE_FILE_ALERT);
        assert_eq!(ev[0].observed, Observed::Read);
        assert_eq!(ev[0].alert.description, "Test rule: demo notes file read");
    }

    #[test]
    fn read_and_open_only_are_told_apart() {
        let events = vec![
            exec(1, 10, "/bin/sh"),
            open(2, 10, 3), // the shell opens .env as fd 3 and never reads it
            exec(3, 11, "/usr/bin/cat"),
            open(4, 11, 3), // cat opens and reads it
            io(5, 11, 3, 41, true),
            close(6, 11, 3),
            io(7, 10, 3, 0, true),
            close(8, 10, 3),
        ];
        let ev = alert_evidence(&events);
        assert_eq!(ev.len(), 2);
        assert_eq!(ev[0].title, TITLE_OPENED);
        assert_eq!(ev[0].observed, Observed::OpenedNotRead);
        assert_eq!(ev[0].executable, "/bin/sh");
        assert_eq!(ev[0].close_seq, 8);
        assert_eq!(ev[0].read.actual_bytes, 0);
        assert_eq!(ev[1].title, TITLE_READ);
        assert_eq!(ev[1].observed, Observed::Read);
        assert_eq!(ev[1].executable, "/usr/bin/cat");
        assert_eq!(ev[1].argv, vec!["cat".to_string(), ".env".to_string()]);
        assert_eq!(ev[1].path, "/srv/app/.env");
        assert_eq!(ev[1].access, "read");
        assert_eq!(ev[1].fd, 3);
        assert_eq!(ev[1].read.actual_bytes, 41);
        assert_eq!(ev[1].close_seq, 6);
        assert_eq!(ev[1].event_seq, 4);
        assert_eq!(ev[1].alert.severity, "critical");
    }

    #[test]
    fn a_reused_fd_after_close_is_not_counted() {
        let events = vec![
            open(1, 10, 3),
            close(2, 10, 3),
            open(3, 10, 3),
            io(4, 10, 3, 9, true),
            close(5, 10, 3),
        ];
        let ev = alert_evidence(&events);
        assert_eq!(ev[0].observed, Observed::OpenedNotRead);
        assert_eq!(ev[1].observed, Observed::Read);
    }

    #[test]
    fn still_open_without_reads() {
        let ev = alert_evidence(&[open(1, 10, 3)]);
        assert_eq!(ev[0].observed, Observed::OpenNoReadYet);
        assert_eq!(ev[0].title, TITLE_OPENED);
        assert_eq!(ev[0].close_seq, 0);
        assert_eq!(ev[0].executable, "");
    }

    #[test]
    fn other_alerts_use_the_rule_description() {
        let mut e = exec(1, 10, "/usr/bin/nc");
        e.alerts = critical();
        let ev = alert_evidence(&[e]);
        assert_eq!(ev[0].observed, Observed::NotApplicable);
        assert_eq!(ev[0].title, "Sensitive file: environment secrets (.env)");
        assert_eq!(ev[0].event_type, "process_exec");
    }
}
