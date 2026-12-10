//! JSON types of the internal HTTP API between `server` and `dashboard`
//! (monitor.md "Internal HTTP API"). They mirror the contract's messages.
//! 64-bit values stay JSON numbers; the dashboard parses JSON text in Rust,
//! so no precision is lost in the browser.

use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct ProcessRef {
    pub pid: u32,
    pub start_time_ticks: u64,
}

/// "run" | "watch" | "other".
pub type SessionKind = String;
/// "active" | "ended" | "stopped" | "interrupted" | "other".
pub type SessionStatus = String;

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct Session {
    pub id: String,
    pub kind: SessionKind,
    pub status: SessionStatus,
    pub owner_uid: u32,
    pub root: ProcessRef,
    pub command_line: String,
    pub started_at_unix_ns: i64,
    pub ended_at_unix_ns: i64,
    pub event_count: u64,
    pub alert_count: u64,
    pub lost_event_count: u64,
    pub incomplete: bool,
    pub live_process_count: u32,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(tag = "type", rename_all = "snake_case")]
pub enum EventBody {
    ProcessCreated {
        parent: ProcessRef,
        existing_at_attach: bool,
    },
    ProcessExec {
        path: String,
        argv: Vec<String>,
        cwd: String,
        existing_at_attach: bool,
        path_truncated: bool,
        argv_truncated: bool,
    },
    ProcessExit {
        exit_code: Option<i32>,
        signal: Option<i32>,
    },
    FileOpen {
        path: String,
        flags: u32,
        /// "read" | "write" | "read_write" (from flags & O_ACCMODE).
        access: String,
        /// 0 on success, else -errno.
        result: i32,
        /// -1 when the open failed.
        fd: i32,
        path_truncated: bool,
        /// The path comes from the syscall argument (failed open), not the
        /// kernel's resolved path.
        path_best_effort: bool,
    },
    FileClose {
        path: String,
        fd: i32,
    },
    FileIo {
        path: String,
        fd: i32,
        read: IoCounters,
        write: IoCounters,
        /// The summary at close (totals for the handle).
        #[serde(rename = "final")]
        final_: bool,
    },
    FileChange {
        /// "create" | "unlink" | "rename" | "truncate" | "other".
        op: String,
        path: String,
        new_path: String,
        result: i32,
        is_directory: bool,
    },
    Loss {
        dropped: u64,
    },
    /// A body this client does not know (newer daemon).
    Other,
}

impl EventBody {
    /// Contract EventType name, used in filters (`types=`).
    pub fn type_name(&self) -> &'static str {
        match self {
            EventBody::ProcessCreated { .. } => "process_created",
            EventBody::ProcessExec { .. } => "process_exec",
            EventBody::ProcessExit { .. } => "process_exit",
            EventBody::FileOpen { .. } => "file_open",
            EventBody::FileClose { .. } => "file_close",
            EventBody::FileIo { .. } => "file_io",
            EventBody::FileChange { .. } => "file_change",
            EventBody::Loss { .. } => "loss",
            EventBody::Other => "other",
        }
    }

    /// Dashboard grouping of event types (the contract has no groups).
    pub fn category(&self) -> &'static str {
        match self {
            EventBody::ProcessCreated { .. }
            | EventBody::ProcessExec { .. }
            | EventBody::ProcessExit { .. } => "process",
            EventBody::FileOpen { .. }
            | EventBody::FileClose { .. }
            | EventBody::FileIo { .. }
            | EventBody::FileChange { .. } => "file",
            EventBody::Loss { .. } => "loss",
            EventBody::Other => "other",
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct Event {
    pub session_id: String,
    pub seq: u64,
    pub time_unix_ns: i64,
    pub process: ProcessRef,
    pub tid: u32,
    pub body: EventBody,
    /// Alerts raised by this event (rules evaluated before storage).
    #[serde(default)]
    pub alerts: Vec<Alert>,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct IoCounters {
    pub calls: u64,
    pub requested_bytes: u64,
    pub actual_bytes: u64,
    pub errors: u64,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct Alert {
    pub rule_id: String,
    pub description: String,
    /// "info" | "warn" | "critical" | "other".
    pub severity: String,
}

/// What was observed about a handle that raised a `file_open` alert.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
pub enum Observed {
    /// A read of the handle returned data ("Sensitive file read").
    Read,
    /// Closed without any read returning data ("Sensitive file opened").
    OpenedNotRead,
    /// Still open and no data read so far.
    OpenNoReadYet,
    /// Not a file_open alert.
    NotApplicable,
}

/// An alert with the facts behind it: which program, when, which file, what
/// it did, and the rule that matched.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct AlertEvidence {
    pub alert: Alert,
    /// "Sensitive file read" / "Sensitive file opened" for file_open alerts,
    /// else the rule description.
    pub title: String,
    pub event_seq: u64,
    pub time_unix_ns: i64,
    pub event_type: String,
    pub process: ProcessRef,
    /// The program's last exec path and masked arguments ("" if unknown).
    pub executable: String,
    pub argv: Vec<String>,
    pub path: String,
    pub access: String,
    pub fd: i32,
    pub observed: Observed,
    /// Totals of reads on that handle (all processes sharing it).
    pub read: IoCounters,
    /// seq of the close, 0 if not closed (yet).
    pub close_seq: u64,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct OpenFile {
    pub process: ProcessRef,
    pub fd: i32,
    pub path: String,
    pub access: String,
    pub existing_at_attach: bool,
}

/// Access mode name of open(2) flags.
pub fn access_name(flags: u32) -> &'static str {
    match flags & 0o3 {
        0 => "read",
        1 => "write",
        _ => "read_write",
    }
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct SessionList {
    pub sessions: Vec<Session>,
    pub next_page_token: String,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct EventPage {
    pub events: Vec<Event>,
    pub has_more: bool,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize, Deserialize)]
pub struct DaemonStatus {
    pub version: String,
    pub api_version: String,
    pub started_at_unix_ns: i64,
    pub boot_time_unix_ns: i64,
    pub active_session_count: u32,
    pub tracing_available: bool,
}

/// Error body: the contract reason (or DAEMON_UNAVAILABLE, FORBIDDEN, ...)
/// and a human-readable message.
#[derive(Debug, Clone, PartialEq, Eq, Serialize, Deserialize)]
pub struct ApiError {
    pub reason: String,
    pub message: String,
}

/// Event types accepted by the `types=` filter (comma-separated).
pub const EVENT_TYPE_NAMES: [&str; 8] = [
    "process_created",
    "process_exec",
    "process_exit",
    "file_open",
    "file_close",
    "file_io",
    "file_change",
    "loss",
];

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn event_json_round_trip_keeps_64_bit_values() {
        let event = Event {
            session_id: "s".into(),
            seq: 7,
            time_unix_ns: 1_765_000_000_123_456_789,
            process: ProcessRef {
                pid: 42,
                start_time_ticks: 1234,
            },
            tid: 43,
            body: EventBody::ProcessExec {
                path: "/usr/bin/true".into(),
                argv: vec!["true".into(), "--token=***".into()],
                cwd: "/home/demo".into(),
                existing_at_attach: false,
                path_truncated: false,
                argv_truncated: false,
            },
            alerts: vec![],
        };
        let text = serde_json::to_string(&event).unwrap();
        assert!(text.contains("\"type\":\"process_exec\""));
        assert!(text.contains("1765000000123456789"));
        assert_eq!(serde_json::from_str::<Event>(&text).unwrap(), event);
    }

    #[test]
    fn file_io_uses_final_key_and_access_names() {
        let body = EventBody::FileIo {
            path: "/a".into(),
            fd: 3,
            read: IoCounters::default(),
            write: IoCounters::default(),
            final_: true,
        };
        let text = serde_json::to_string(&body).unwrap();
        assert!(text.contains("\"type\":\"file_io\""));
        assert!(text.contains("\"final\":true"));
        assert_eq!(serde_json::from_str::<EventBody>(&text).unwrap(), body);
        assert_eq!(access_name(0), "read");
        assert_eq!(access_name(0o1 | 0o1000), "write");
        assert_eq!(access_name(0o2), "read_write");
    }

    #[test]
    fn exit_body_has_code_or_signal() {
        let body = EventBody::ProcessExit {
            exit_code: None,
            signal: Some(9),
        };
        let text = serde_json::to_string(&body).unwrap();
        assert_eq!(
            text,
            r#"{"type":"process_exit","exit_code":null,"signal":9}"#
        );
    }
}
