//! Desktop notifications for critical alerts (REQ-ALERT-5, DECISION.md
//! DEC-035): `run` and `monitor` call `notify-send` once per critical alert of
//! the user's sessions. When that fails (no notify-send, no notification
//! service, headless system) they warn once and continue; collection and the
//! dashboard's alerts do not depend on it.
//!
//! `AGENT_TRACE_NOTIFY_SEND` replaces the program called (a test hook,
//! DEC-042); its arguments are the same as notify-send's.

use std::collections::{HashMap, HashSet};
use std::process::{Command, Stdio};
use std::time::{Duration, Instant};

use daemon_client::v1;

use crate::run::dashboard_url;

pub const PROGRAM_ENV: &str = "AGENT_TRACE_NOTIFY_SEND";
const TIMEOUT: Duration = Duration::from_secs(5);

pub trait Notifier: Send {
    fn send(&mut self, summary: &str, body: &str) -> Result<(), String>;
}

/// Calls notify-send (or the program named by AGENT_TRACE_NOTIFY_SEND).
pub struct NotifySend {
    program: String,
}

impl NotifySend {
    pub fn from_env() -> Self {
        Self {
            program: std::env::var(PROGRAM_ENV).unwrap_or_else(|_| "notify-send".to_string()),
        }
    }
}

impl Notifier for NotifySend {
    fn send(&mut self, summary: &str, body: &str) -> Result<(), String> {
        let mut child = Command::new(&self.program)
            .args([
                "--app-name=agent-trace",
                "--urgency=critical",
                summary,
                body,
            ])
            .stdin(Stdio::null())
            .stdout(Stdio::null())
            .stderr(Stdio::piped())
            .spawn()
            .map_err(|e| format!("cannot run {}: {e}", self.program))?;
        let deadline = Instant::now() + TIMEOUT;
        loop {
            match child.try_wait() {
                Ok(Some(status)) if status.success() => return Ok(()),
                Ok(Some(status)) => {
                    let mut text = String::new();
                    if let Some(mut err) = child.stderr.take() {
                        let _ = std::io::Read::read_to_string(&mut err, &mut text);
                    }
                    let text = text.lines().next().unwrap_or("").trim().to_string();
                    return Err(format!(
                        "{} failed ({status}){}",
                        self.program,
                        if text.is_empty() {
                            String::new()
                        } else {
                            format!(": {text}")
                        }
                    ));
                }
                Ok(None) if Instant::now() < deadline => {
                    std::thread::sleep(Duration::from_millis(20));
                }
                Ok(None) => {
                    let _ = child.kill();
                    let _ = child.wait();
                    return Err(format!("{} did not finish in 5 s", self.program));
                }
                Err(e) => return Err(format!("{}: {e}", self.program)),
            }
        }
    }
}

/// The notification text of a critical alert.
pub fn message(event: &v1::Event, alert: &v1::Alert) -> (String, String) {
    use v1::event::Body;
    let what = match &event.body {
        Some(Body::FileOpen(f)) => format!("file {}", f.path),
        Some(Body::ProcessExec(x)) => format!("program {}", x.path),
        Some(Body::FileChange(f)) => format!("file {}", f.path),
        _ => String::new(),
    };
    let pid = event.process.map(|p| p.pid).unwrap_or(0);
    let mut body = alert.description.clone();
    if !what.is_empty() {
        body.push_str(&format!("\n{what}"));
    }
    body.push_str(&format!(
        "\nPID {pid}, session {}\n{}",
        event.session_id,
        dashboard_url(&event.session_id)
    ));
    ("agent-trace: critical alert".to_string(), body)
}

/// Sends one notification per critical alert; after the first failure it
/// stops trying and returns the warning to print (once).
pub struct AlertNotifier<N: Notifier> {
    notifier: N,
    disabled: bool,
    pub sent: u64,
}

impl<N: Notifier> AlertNotifier<N> {
    pub fn new(notifier: N) -> Self {
        Self {
            notifier,
            disabled: false,
            sent: 0,
        }
    }

    /// Returns a warning the first time a notification cannot be shown.
    pub fn handle(&mut self, event: &v1::Event) -> Option<String> {
        let mut warning = None;
        for alert in &event.alerts {
            if self.disabled || alert.severity != v1::Severity::Critical as i32 {
                continue;
            }
            let (summary, body) = message(event, alert);
            match self.notifier.send(&summary, &body) {
                Ok(()) => self.sent += 1,
                Err(reason) => {
                    self.disabled = true;
                    warning = Some(format!(
                        "warning: desktop notifications are unavailable ({reason}); alerts are still recorded and shown in the dashboard"
                    ));
                }
            }
        }
        warning
    }
}

/// Reads a session's events with alerts after `after_seq`, notifies, and
/// advances `after_seq`.
pub async fn poll_session<N: Notifier>(
    client: &mut daemon_client::Client,
    session_id: &str,
    after_seq: &mut u64,
    notifier: &mut AlertNotifier<N>,
) -> Result<(), tonic::Status> {
    loop {
        let page = client
            .list_events(v1::ListEventsRequest {
                session_id: session_id.to_string(),
                filter: Some(v1::EventFilter {
                    alerts_only: true,
                    ..Default::default()
                }),
                after_seq: *after_seq,
                page_size: 500,
            })
            .await?
            .into_inner();
        for e in &page.events {
            if let Some(w) = notifier.handle(e) {
                crate::info(&w);
            }
        }
        if let Some(last) = page.events.last() {
            *after_seq = (*after_seq).max(last.seq);
        }
        if !page.has_more || page.events.is_empty() {
            return Ok(());
        }
    }
}

/// `monitor`: follows the user's sessions and notifies for critical alerts
/// raised after it started (alerts already stored are not repeated).
pub async fn follow_sessions(mut client: daemon_client::Client) {
    let mut notifier = AlertNotifier::new(NotifySend::from_env());
    let mut after: HashMap<String, u64> = HashMap::new();
    let mut done: HashSet<String> = HashSet::new();
    let mut first = true;
    loop {
        if let Ok(reply) = client
            .list_sessions(v1::ListSessionsRequest::default())
            .await
        {
            for s in reply.into_inner().sessions {
                if done.contains(&s.id) {
                    continue;
                }
                // A run session is notified by its own `agent-trace run`;
                // notifying it here too would show each alert twice.
                if s.kind == v1::SessionKind::Run as i32 {
                    done.insert(s.id.clone());
                    continue;
                }
                let active = s.status == v1::SessionStatus::Active as i32;
                if first {
                    // Existing sessions: only alerts from now on.
                    if active {
                        after.insert(s.id.clone(), s.event_count);
                    } else {
                        done.insert(s.id.clone());
                    }
                    continue;
                }
                let seq = after.entry(s.id.clone()).or_insert(0);
                if poll_session(&mut client, &s.id, seq, &mut notifier)
                    .await
                    .is_ok()
                    && !active
                {
                    done.insert(s.id.clone());
                    after.remove(&s.id);
                }
            }
            first = false;
        }
        tokio::time::sleep(Duration::from_secs(1)).await;
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[derive(Default)]
    struct Fake {
        calls: Vec<(String, String)>,
        fail: bool,
    }
    impl Notifier for &mut Fake {
        fn send(&mut self, summary: &str, body: &str) -> Result<(), String> {
            self.calls.push((summary.into(), body.into()));
            if self.fail {
                Err("no notification service".into())
            } else {
                Ok(())
            }
        }
    }

    fn event(severities: &[v1::Severity]) -> v1::Event {
        v1::Event {
            session_id: "s1".into(),
            seq: 4,
            process: Some(v1::ProcessRef {
                pid: 42,
                start_time_ticks: 1,
            }),
            body: Some(v1::event::Body::FileOpen(v1::FileOpen {
                path: "/srv/app/.env".into(),
                ..Default::default()
            })),
            alerts: severities
                .iter()
                .map(|s| v1::Alert {
                    rule_id: "r".into(),
                    description: "Sensitive file: environment secrets (.env)".into(),
                    severity: *s as i32,
                    ..Default::default()
                })
                .collect(),
            ..Default::default()
        }
    }

    #[test]
    fn notifies_critical_alerts_only() {
        let mut fake = Fake::default();
        let mut n = AlertNotifier::new(&mut fake);
        assert_eq!(
            n.handle(&event(&[v1::Severity::Critical, v1::Severity::Warn])),
            None
        );
        assert_eq!(n.sent, 1);
        assert_eq!(fake.calls.len(), 1);
        assert_eq!(fake.calls[0].0, "agent-trace: critical alert");
        assert_eq!(
            fake.calls[0].1,
            "Sensitive file: environment secrets (.env)\nfile /srv/app/.env\nPID 42, session s1\nhttp://127.0.0.1:8730/#/sessions/s1"
        );
    }

    #[test]
    fn warns_once_then_stops() {
        let mut fake = Fake {
            fail: true,
            ..Default::default()
        };
        let mut n = AlertNotifier::new(&mut fake);
        let w = n.handle(&event(&[v1::Severity::Critical, v1::Severity::Critical]));
        assert!(
            w.unwrap()
                .contains("desktop notifications are unavailable (no notification service)")
        );
        assert_eq!(n.handle(&event(&[v1::Severity::Critical])), None);
        assert_eq!(n.sent, 0);
        assert_eq!(fake.calls.len(), 1); // no retries after the first failure
    }

    #[test]
    fn missing_program_is_a_failure() {
        let mut n = NotifySend {
            program: "/nonexistent/notify-send".into(),
        };
        assert!(
            n.send("s", "b")
                .unwrap_err()
                .contains("cannot run /nonexistent/notify-send")
        );
        let mut f = NotifySend {
            program: "false".into(),
        };
        assert!(f.send("s", "b").unwrap_err().contains("false failed"));
        let mut t = NotifySend {
            program: "true".into(),
        };
        assert_eq!(t.send("s", "b"), Ok(()));
    }
}
