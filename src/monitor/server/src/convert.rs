//! Contract messages -> internal HTTP API JSON types.

use api_types as api;
use daemon_client::v1;

pub fn process(p: Option<&v1::ProcessRef>) -> api::ProcessRef {
    p.map(|p| api::ProcessRef {
        pid: p.pid,
        start_time_ticks: p.start_time_ticks,
    })
    .unwrap_or_default()
}

pub fn status_name(status: i32) -> String {
    match v1::SessionStatus::try_from(status) {
        Ok(v1::SessionStatus::Active) => "active",
        Ok(v1::SessionStatus::Ended) => "ended",
        Ok(v1::SessionStatus::Stopped) => "stopped",
        Ok(v1::SessionStatus::Interrupted) => "interrupted",
        _ => "other",
    }
    .to_string()
}

pub fn status_value(name: &str) -> Option<v1::SessionStatus> {
    match name {
        "active" => Some(v1::SessionStatus::Active),
        "ended" => Some(v1::SessionStatus::Ended),
        "stopped" => Some(v1::SessionStatus::Stopped),
        "interrupted" => Some(v1::SessionStatus::Interrupted),
        _ => None,
    }
}

pub fn event_type_value(name: &str) -> Option<v1::EventType> {
    match name {
        "process_created" => Some(v1::EventType::ProcessCreated),
        "process_exec" => Some(v1::EventType::ProcessExec),
        "process_exit" => Some(v1::EventType::ProcessExit),
        "file_open" => Some(v1::EventType::FileOpen),
        "file_close" => Some(v1::EventType::FileClose),
        "file_io" => Some(v1::EventType::FileIo),
        "file_change" => Some(v1::EventType::FileChange),
        "loss" => Some(v1::EventType::Loss),
        _ => None,
    }
}

pub fn session(s: v1::Session) -> api::Session {
    let kind = match v1::SessionKind::try_from(s.kind) {
        Ok(v1::SessionKind::Run) => "run",
        Ok(v1::SessionKind::Watch) => "watch",
        _ => "other",
    };
    api::Session {
        kind: kind.to_string(),
        status: status_name(s.status),
        root: process(s.root.as_ref()),
        id: s.id,
        owner_uid: s.owner_uid,
        command_line: s.command_line,
        started_at_unix_ns: s.started_at_unix_ns,
        ended_at_unix_ns: s.ended_at_unix_ns,
        event_count: s.event_count,
        alert_count: s.alert_count,
        lost_event_count: s.lost_event_count,
        incomplete: s.incomplete,
        live_process_count: s.live_process_count,
    }
}

pub fn event(e: v1::Event) -> api::Event {
    use v1::event::Body;
    use v1::process_exit::Status;
    let body = match e.body {
        Some(Body::ProcessCreated(b)) => api::EventBody::ProcessCreated {
            parent: process(b.parent.as_ref()),
            existing_at_attach: b.existing_at_attach,
        },
        Some(Body::ProcessExec(b)) => api::EventBody::ProcessExec {
            path: b.path,
            argv: b.argv,
            cwd: b.cwd,
            existing_at_attach: b.existing_at_attach,
            path_truncated: b.path_truncated,
            argv_truncated: b.argv_truncated,
        },
        Some(Body::ProcessExit(b)) => match b.status {
            Some(Status::ExitCode(code)) => api::EventBody::ProcessExit {
                exit_code: Some(code),
                signal: None,
            },
            Some(Status::Signal(sig)) => api::EventBody::ProcessExit {
                exit_code: None,
                signal: Some(sig),
            },
            None => api::EventBody::ProcessExit {
                exit_code: None,
                signal: None,
            },
        },
        Some(Body::FileOpen(b)) => api::EventBody::FileOpen {
            access: api::access_name(b.flags).to_string(),
            path: b.path,
            flags: b.flags,
            result: b.result,
            fd: b.fd,
            path_truncated: b.path_truncated,
            path_best_effort: b.path_best_effort,
        },
        Some(Body::FileClose(b)) => api::EventBody::FileClose {
            path: b.path,
            fd: b.fd,
        },
        Some(Body::FileIo(b)) => api::EventBody::FileIo {
            path: b.path,
            fd: b.fd,
            read: counters(b.read.as_ref()),
            write: counters(b.write.as_ref()),
            final_: b.r#final,
        },
        Some(Body::FileChange(b)) => api::EventBody::FileChange {
            op: match v1::file_change::Op::try_from(b.op) {
                Ok(v1::file_change::Op::Create) => "create",
                Ok(v1::file_change::Op::Unlink) => "unlink",
                Ok(v1::file_change::Op::Rename) => "rename",
                Ok(v1::file_change::Op::Truncate) => "truncate",
                _ => "other",
            }
            .to_string(),
            path: b.path,
            new_path: b.new_path,
            result: b.result,
            is_directory: b.is_directory,
        },
        Some(Body::Loss(b)) => api::EventBody::Loss { dropped: b.dropped },
        None => api::EventBody::Other,
    };
    let alerts = e.alerts.into_iter().map(alert).collect();
    api::Event {
        process: process(e.process.as_ref()),
        session_id: e.session_id,
        seq: e.seq,
        time_unix_ns: e.time_unix_ns,
        tid: e.tid,
        body,
        alerts,
    }
}

fn counters(c: Option<&v1::IoCounters>) -> api::IoCounters {
    c.map(|c| api::IoCounters {
        calls: c.calls,
        requested_bytes: c.requested_bytes,
        actual_bytes: c.actual_bytes,
        errors: c.errors,
    })
    .unwrap_or_default()
}

pub fn alert(a: v1::Alert) -> api::Alert {
    let severity = match v1::Severity::try_from(a.severity) {
        Ok(v1::Severity::Info) => "info",
        Ok(v1::Severity::Warn) => "warn",
        Ok(v1::Severity::Critical) => "critical",
        _ => "other",
    };
    api::Alert {
        rule_id: a.rule_id,
        description: a.description,
        severity: severity.to_string(),
    }
}

pub fn open_file(f: v1::OpenFile) -> api::OpenFile {
    api::OpenFile {
        process: process(f.process.as_ref()),
        fd: f.fd,
        access: api::access_name(f.flags).to_string(),
        path: f.path,
        existing_at_attach: f.existing_at_attach,
    }
}

pub fn daemon_status(s: v1::DaemonStatus) -> api::DaemonStatus {
    api::DaemonStatus {
        version: s.version,
        api_version: s.api_version,
        started_at_unix_ns: s.started_at_unix_ns,
        boot_time_unix_ns: s.boot_time_unix_ns,
        active_session_count: s.active_session_count,
        tracing_available: s.tracing_available,
    }
}
