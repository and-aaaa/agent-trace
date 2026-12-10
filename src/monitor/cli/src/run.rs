//! `agent-trace run -- <command>` (monitor.md "run handshake", REQ-CLI-*):
//! the command is executed only after the daemon has registered its PID.

use std::fs::File;
use std::io::{Read, Write};
use std::os::fd::{AsRawFd, OwnedFd};
use std::os::unix::fs::PermissionsExt;
use std::os::unix::process::ExitStatusExt;
use std::path::{Path, PathBuf};
use std::process::{Command, ExitCode, ExitStatus};
use std::time::Duration;

use daemon_client::{Subject, v1};
use nix::fcntl::{FcntlArg, FdFlag, OFlag, fcntl};
use nix::sys::signal::{Signal, kill};
use nix::unistd::{Pid, pipe2};
use tokio::signal::unix::{SignalKind, signal};

use crate::helper::{FDS_ENV, GO};
use crate::notify::{AlertNotifier, NotifySend, poll_session};
use crate::{DEFAULT_PORT, error, info};

const EXIT_INTERNAL: u8 = 125;

#[derive(Debug, PartialEq, Eq)]
pub enum Resolve {
    Found(PathBuf),
    NotFound,
    NotExecutable,
}

fn is_executable(path: &Path) -> Option<bool> {
    let meta = std::fs::metadata(path).ok()?;
    Some(meta.is_file() && meta.permissions().mode() & 0o111 != 0)
}

/// Resolves the command like a shell: a name with '/' as a path, otherwise
/// the first executable match in PATH.
pub fn resolve(name: &str, path_var: Option<&str>) -> Resolve {
    if name.contains('/') {
        return match is_executable(Path::new(name)) {
            Some(true) => Resolve::Found(PathBuf::from(name)),
            Some(false) => Resolve::NotExecutable,
            None => Resolve::NotFound,
        };
    }
    let mut seen_non_executable = false;
    for dir in path_var.unwrap_or("").split(':').filter(|d| !d.is_empty()) {
        let candidate = Path::new(dir).join(name);
        match is_executable(&candidate) {
            Some(true) => return Resolve::Found(candidate),
            Some(false) => seen_non_executable = true,
            None => {}
        }
    }
    if seen_non_executable {
        Resolve::NotExecutable
    } else {
        Resolve::NotFound
    }
}

/// Field 22 of /proc/<pid>/stat (clock ticks since boot).
pub fn start_time_ticks(stat: &str) -> Option<u64> {
    let after = &stat[stat.rfind(')')? + 1..];
    after.split_whitespace().nth(19)?.parse().ok()
}

fn exit_code(status: ExitStatus) -> u8 {
    match (status.code(), status.signal()) {
        (Some(code), _) => u8::try_from(code & 0xff).unwrap_or(1),
        (None, Some(sig)) => u8::try_from(128 + sig).unwrap_or(255),
        _ => 1,
    }
}

pub fn dashboard_url(session_id: &str) -> String {
    format!("http://127.0.0.1:{DEFAULT_PORT}/#/sessions/{session_id}")
}

/// The end-of-run summary lines (monitor.md "CLI output"). `critical` is the
/// number of critical alerts, None if it could not be read.
pub fn summary(s: &v1::Session, critical: Option<u64>) -> Vec<String> {
    let status = server::convert::status_name(s.status);
    let loss = if s.lost_event_count == 0 && !s.incomplete {
        "none".to_string()
    } else {
        format!("{} events, incomplete", s.lost_event_count)
    };
    // Per-severity counts are not in the Session message (DEC-004 C-2
    // deferred); they are counted from the stored alerts.
    let critical = critical.map_or_else(|| "?".to_string(), |c| c.to_string());
    let mut lines = vec![format!(
        "session {} {status}: {} events, {} alerts ({critical} critical), loss: {loss}",
        s.id, s.event_count, s.alert_count
    )];
    if s.status == v1::SessionStatus::Active as i32 && s.live_process_count > 0 {
        lines.push(format!(
            "{} processes still running; stop with 'agent-trace stop {}'",
            s.live_process_count, s.id
        ));
    }
    lines
}

fn set_inheritable(fd: &OwnedFd) -> nix::Result<()> {
    fcntl(fd, FcntlArg::F_SETFD(FdFlag::empty())).map(|_| ())
}

/// Critical alerts stored for a session.
async fn critical_alerts(client: &mut daemon_client::Client, id: &str) -> Option<u64> {
    let mut count = 0;
    let mut after_seq = 0;
    loop {
        let request = v1::ListEventsRequest {
            session_id: id.to_string(),
            filter: Some(v1::EventFilter {
                alerts_only: true,
                ..Default::default()
            }),
            after_seq,
            page_size: 1000,
        };
        let page = client.list_events(request).await.ok()?.into_inner();
        for e in &page.events {
            count += e
                .alerts
                .iter()
                .filter(|a| a.severity == v1::Severity::Critical as i32)
                .count() as u64;
        }
        match page.events.last() {
            Some(last) if page.has_more => after_seq = last.seq,
            _ => return Some(count),
        }
    }
}

/// True when the session holds the exit event of its root process.
async fn root_exit_recorded(client: &mut daemon_client::Client, s: &v1::Session) -> bool {
    let request = v1::ListEventsRequest {
        session_id: s.id.clone(),
        filter: Some(v1::EventFilter {
            types: vec![v1::EventType::ProcessExit as i32],
            process: s.root,
            ..Default::default()
        }),
        after_seq: 0,
        page_size: 0,
    };
    match client.list_events(request).await {
        // Loss events pass every filter; look for the exit body itself.
        Ok(reply) => reply
            .into_inner()
            .events
            .iter()
            .any(|e| matches!(e.body, Some(v1::event::Body::ProcessExit(_)))),
        Err(_) => false,
    }
}

pub async fn run(command: Vec<String>) -> ExitCode {
    let path_var = std::env::var("PATH").ok();
    match resolve(&command[0], path_var.as_deref()) {
        Resolve::Found(_) => {}
        Resolve::NotFound => {
            error(&format!("{}: command not found", command[0]));
            return ExitCode::from(127);
        }
        Resolve::NotExecutable => {
            error(&format!("{}: permission denied", command[0]));
            return ExitCode::from(126);
        }
    }

    // 1. Daemon reachable and speaking v1.
    let Ok(mut client) = daemon_client::connect(daemon_client::socket_path()).await else {
        error(&daemon_client::describe(
            &tonic::Status::unavailable(""),
            &Subject::None,
        ));
        return ExitCode::from(EXIT_INTERNAL);
    };
    match client
        .get_daemon_status(v1::GetDaemonStatusRequest {})
        .await
    {
        Ok(reply) if reply.get_ref().api_version == daemon_client::API_VERSION => {}
        Ok(reply) => {
            error(&format!(
                "daemon speaks API {}, this client v1",
                reply.get_ref().api_version
            ));
            return ExitCode::from(EXIT_INTERNAL);
        }
        Err(status) => {
            error(&daemon_client::describe(&status, &Subject::None));
            return ExitCode::from(EXIT_INTERNAL);
        }
    }

    // 2. The paused helper: go pipe (parent writes), err pipe (parent reads).
    let pipes = pipe2(OFlag::O_CLOEXEC).and_then(|go| pipe2(OFlag::O_CLOEXEC).map(|err| (go, err)));
    let Ok(((go_read, go_write), (err_read, err_write))) = pipes else {
        error("cannot create pipes");
        return ExitCode::from(EXIT_INTERNAL);
    };
    if set_inheritable(&go_read).is_err() || set_inheritable(&err_write).is_err() {
        error("cannot prepare pipes");
        return ExitCode::from(EXIT_INTERNAL);
    }
    let exe = match std::env::current_exe() {
        Ok(exe) => exe,
        Err(e) => {
            error(&format!("cannot find this executable: {e}"));
            return ExitCode::from(EXIT_INTERNAL);
        }
    };
    let spawned = Command::new(exe)
        .arg("__run-helper")
        .arg("--")
        .args(&command)
        .env(
            FDS_ENV,
            format!("{},{}", go_read.as_raw_fd(), err_write.as_raw_fd()),
        )
        .spawn();
    drop(go_read);
    drop(err_write);
    let mut child = match spawned {
        Ok(child) => child,
        Err(e) => {
            error(&format!("cannot start the helper: {e}"));
            return ExitCode::from(EXIT_INTERNAL);
        }
    };
    let pid = child.id();

    // 3. Register the helper's PID and start time.
    let ticks = std::fs::read_to_string(format!("/proc/{pid}/stat"))
        .ok()
        .as_deref()
        .and_then(start_time_ticks);
    let request = v1::StartSessionRequest {
        kind: v1::SessionKind::Run as i32,
        pid,
        expected_start_time_ticks: ticks.unwrap_or(0),
        command_line: shlex::try_join(command.iter().map(String::as_str))
            .unwrap_or_else(|_| command.join(" ")),
    };
    let session = match client.start_session(request).await {
        Ok(reply) => reply.into_inner(),
        Err(status) => {
            drop(go_write); // the helper exits without executing the command
            let _ = child.wait();
            error(&daemon_client::describe(&status, &Subject::Process(pid)));
            return ExitCode::from(EXIT_INTERNAL);
        }
    };
    if session.joined_existing {
        info(&format!(
            "command joined session {} (dashboard: {}, run 'agent-trace monitor')",
            session.id,
            dashboard_url(&session.id)
        ));
    } else {
        info(&format!(
            "session {} started (dashboard: {}, run 'agent-trace monitor')",
            session.id,
            dashboard_url(&session.id)
        ));
    }

    // Desktop notifications for critical alerts while the command runs
    // (REQ-ALERT-5); a final read after it ended.
    let (stop_notify, mut stopped) = tokio::sync::oneshot::channel::<()>();
    let notify_task = {
        let mut client = client.clone();
        let id = session.id.clone();
        tokio::spawn(async move {
            let mut notifier = AlertNotifier::new(NotifySend::from_env());
            let mut after_seq = 0;
            loop {
                let _ = poll_session(&mut client, &id, &mut after_seq, &mut notifier).await;
                tokio::select! {
                    _ = &mut stopped => break,
                    _ = tokio::time::sleep(Duration::from_secs(1)) => {}
                }
            }
            let _ = poll_session(&mut client, &id, &mut after_seq, &mut notifier).await;
        })
    };

    // 4. Signals from now on: SIGINT/SIGQUIT reach the command through the
    // terminal and are ignored here; SIGTERM/SIGHUP are forwarded.
    let signals = (
        signal(SignalKind::interrupt()),
        signal(SignalKind::quit()),
        signal(SignalKind::terminate()),
        signal(SignalKind::hangup()),
    );
    let (Ok(mut sigint), Ok(mut sigquit), Ok(mut sigterm), Ok(mut sighup)) = signals else {
        error("cannot set up signal handling");
        drop(go_write);
        let _ = child.wait();
        return ExitCode::from(EXIT_INTERNAL);
    };

    // 5. Release the helper; it execs the command.
    let mut go = File::from(go_write);
    let released = go.write_all(&[GO]).is_ok();
    drop(go);
    let exec_errno = tokio::task::spawn_blocking(move || {
        let mut buf = [0_u8; 4];
        match File::from(err_read).read_exact(&mut buf) {
            Ok(()) => Some(i32::from_le_bytes(buf)),
            Err(_) => None, // EOF: the exec succeeded (close-on-exec)
        }
    })
    .await
    .ok()
    .flatten();

    let wait = tokio::task::spawn_blocking(move || child.wait());
    tokio::pin!(wait);
    let status = loop {
        tokio::select! {
            result = &mut wait => break result,
            _ = sigint.recv() => {}
            _ = sigquit.recv() => {}
            _ = sigterm.recv() => { let _ = kill(Pid::from_raw(pid as i32), Signal::SIGTERM); }
            _ = sighup.recv() => { let _ = kill(Pid::from_raw(pid as i32), Signal::SIGHUP); }
        }
    };
    let code = match status {
        Ok(Ok(status)) => exit_code(status),
        _ => {
            error("cannot wait for the command");
            EXIT_INTERNAL
        }
    };
    if !released || exec_errno.is_some() {
        let reason = exec_errno.map(std::io::Error::from_raw_os_error);
        error(&format!(
            "cannot execute {}: {}",
            command[0],
            reason
                .map(|e| e.to_string())
                .unwrap_or_else(|| "helper did not start".to_string())
        ));
        let _ = client
            .stop_session(v1::StopSessionRequest {
                session_id: session.id.clone(),
            })
            .await;
    }

    // 6. Summary. The daemon records exits asynchronously, so wait until the
    // session ended or the root's exit is stored (then descendants really
    // outlive it), at most 2 s.
    let mut last = None;
    for _ in 0..40 {
        match client
            .get_session(v1::GetSessionRequest {
                session_id: session.id.clone(),
            })
            .await
        {
            Ok(reply) => {
                let s = reply.into_inner();
                let settled = s.status != v1::SessionStatus::Active as i32
                    || root_exit_recorded(&mut client, &s).await;
                last = Some(s);
                if settled {
                    break;
                }
            }
            Err(_) => break,
        }
        tokio::time::sleep(Duration::from_millis(50)).await;
    }
    let _ = stop_notify.send(());
    let _ = notify_task.await;
    match last {
        Some(s) => {
            let critical = critical_alerts(&mut client, &s.id).await;
            summary(&s, critical).iter().for_each(|line| info(line))
        }
        None => info("warning: cannot read the session summary"),
    }
    ExitCode::from(code)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn resolves_like_a_shell() {
        assert_eq!(
            resolve("sh", Some("/nonexistent:/bin:/usr/bin")),
            Resolve::Found("/bin/sh".into())
        );
        assert_eq!(
            resolve("no-such-command-xyz", Some("/bin")),
            Resolve::NotFound
        );
        assert_eq!(resolve("/etc/hostname", None), Resolve::NotExecutable);
        assert_eq!(resolve("/no/such/file", None), Resolve::NotFound);
    }

    #[test]
    fn stat_start_time() {
        let stat = "77 (a b) c) S 1 77 77 0 -1 0 0 0 0 0 0 0 0 0 20 0 1 0 4242 0 0";
        assert_eq!(start_time_ticks(stat), Some(4242));
        assert_eq!(start_time_ticks("garbage"), None);
    }

    #[test]
    fn summary_lines() {
        let mut s = v1::Session {
            id: "abc".into(),
            status: v1::SessionStatus::Ended as i32,
            event_count: 5,
            ..Default::default()
        };
        assert_eq!(
            summary(&s, Some(0)),
            vec!["session abc ended: 5 events, 0 alerts (0 critical), loss: none"]
        );
        s.alert_count = 3;
        assert_eq!(
            summary(&s, Some(2))[0],
            "session abc ended: 5 events, 3 alerts (2 critical), loss: none"
        );
        assert_eq!(
            summary(&s, None)[0],
            "session abc ended: 5 events, 3 alerts (? critical), loss: none"
        );
        s.alert_count = 0;
        s.status = v1::SessionStatus::Active as i32;
        s.live_process_count = 2;
        s.lost_event_count = 3;
        s.incomplete = true;
        assert_eq!(
            summary(&s, Some(0)),
            vec![
                "session abc active: 5 events, 0 alerts (0 critical), loss: 3 events, incomplete",
                "2 processes still running; stop with 'agent-trace stop abc'",
            ]
        );
    }

    #[test]
    fn exit_codes() {
        assert_eq!(exit_code(ExitStatus::from_raw(3 << 8)), 3);
        assert_eq!(exit_code(ExitStatus::from_raw(9)), 137);
    }
}
