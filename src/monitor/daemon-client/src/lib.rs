//! Client of CON-daemon-api: code generated from `proto/` at build time, a
//! Unix-socket connector, and the contract's error reasons.

use std::path::PathBuf;

use hyper_util::rt::TokioIo;
use tokio::net::UnixStream;
use tonic::transport::{Channel, Endpoint, Uri};
use tonic_types::StatusExt;

/// Generated messages and service stubs of `agenttrace.v1`.
pub mod v1 {
    tonic::include_proto!("agenttrace.v1");
}

pub type Client = v1::daemon_service_client::DaemonServiceClient<Channel>;

pub const DEFAULT_SOCKET: &str = "/run/agent-trace/agent-trace.sock";
pub const API_VERSION: &str = "v1";

/// Socket path: `AGENT_TRACE_SOCKET` if set, else the default.
pub fn socket_path() -> PathBuf {
    std::env::var_os("AGENT_TRACE_SOCKET")
        .map(PathBuf::from)
        .unwrap_or_else(|| PathBuf::from(DEFAULT_SOCKET))
}

/// Connects to the daemon's Unix socket. Fails (without ErrorInfo) when the
/// daemon is not running.
pub async fn connect(path: PathBuf) -> Result<Client, tonic::transport::Error> {
    // The URI is required by the endpoint but unused: the connector dials the
    // socket.
    let channel = Endpoint::from_static("http://agent-traced.local")
        .connect_with_connector(tower::service_fn(move |_: Uri| {
            let path = path.clone();
            async move { Ok::<_, std::io::Error>(TokioIo::new(UnixStream::connect(path).await?)) }
        }))
        .await?;
    Ok(Client::new(channel))
}

/// Contract error reason and metadata of a status (domain "agenttrace").
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct ErrorReason {
    pub reason: String,
    pub metadata: std::collections::HashMap<String, String>,
}

pub fn error_reason(status: &tonic::Status) -> Option<ErrorReason> {
    let info = status.get_details_error_info()?;
    (info.domain == "agenttrace").then_some(ErrorReason {
        reason: info.reason,
        metadata: info.metadata,
    })
}

/// True when the daemon cannot be reached or cannot trace: no socket
/// (UNAVAILABLE without ErrorInfo) or TRACING_UNAVAILABLE.
pub fn is_unavailable(status: &tonic::Status) -> bool {
    match error_reason(status) {
        Some(r) => r.reason == "TRACING_UNAVAILABLE",
        None => status.code() == tonic::Code::Unavailable,
    }
}

/// The CLI message for an error (monitor.md "CLI output and exit codes"),
/// without the "agent-trace: error: " prefix. `subject` names the PID or
/// session the request was about.
pub fn describe(status: &tonic::Status, subject: &Subject) -> String {
    let reason = error_reason(status);
    let reason = reason.as_ref().map(|r| r.reason.as_str());
    match (reason, subject) {
        (Some("NOT_OWNER"), Subject::Process(pid)) => {
            format!("process {pid} belongs to another user")
        }
        (Some("NOT_OWNER"), Subject::Session(id)) => {
            format!("session {id} belongs to another user")
        }
        (Some("PROCESS_NOT_FOUND"), Subject::Process(pid)) => format!("no process with PID {pid}"),
        (Some("PROCESS_IDENTITY_MISMATCH"), Subject::Process(pid)) => {
            format!("PID {pid} now belongs to a different process")
        }
        (Some("PROCESS_IN_SESSION"), Subject::Process(pid)) => {
            let session = error_reason(status)
                .and_then(|r| r.metadata.get("session_id").cloned())
                .unwrap_or_default();
            format!("process {pid} is already traced in session {session}")
        }
        (Some("SESSION_NOT_FOUND"), Subject::Session(id)) => format!("no session {id}"),
        _ if is_unavailable(status) => {
            "daemon is not running or cannot trace; start it with 'sudo agent-traced'".to_string()
        }
        _ => format!("unexpected daemon error: {}", status.message()),
    }
}

pub enum Subject {
    Process(u32),
    Session(String),
    None,
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn unreachable_socket_is_unavailable() {
        let status = tonic::Status::unavailable("connect failed");
        assert!(is_unavailable(&status));
        assert!(describe(&status, &Subject::None).starts_with("daemon is not running"));
        assert!(!is_unavailable(&tonic::Status::internal("x")));
    }

    #[test]
    fn reason_from_error_info() {
        let status = tonic::Status::with_error_details(
            tonic::Code::NotFound,
            "no such session",
            tonic_types::ErrorDetails::with_error_info("SESSION_NOT_FOUND", "agenttrace", []),
        );
        assert_eq!(error_reason(&status).unwrap().reason, "SESSION_NOT_FOUND");
        assert_eq!(
            describe(&status, &Subject::Session("abc".into())),
            "no session abc"
        );
    }
}
