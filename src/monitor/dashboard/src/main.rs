//! Dashboard SPA (Dioxus web). Pages: session list (REQ-DASH-1) and session
//! detail with a timeline that updates while the session is active and shows
//! the stored history once it ended (REQ-DASH-2), filters (REQ-DASH-3), the
//! loss marker and alert highlight by severity (REQ-DASH-5), alert evidence
//! (which program, when, which file, what it did, which rule), the Open Files
//! view of a live session (REQ-DASH-4), and light/dark themes (REQ-DASH-6).
//!
//! Data comes from the local server's JSON API. Browser calls go through
//! `document::eval`; JSON text is parsed in Rust so 64-bit values stay exact.

mod format;

use api_types::{
    AlertEvidence, ApiError, DaemonStatus, Event, EventBody, EventPage, OpenFile, Session,
    SessionList,
};
use dioxus::prelude::*;
use serde::de::DeserializeOwned;

const CSS: &str = include_str!("../assets/style.css");
const LIVE_POLL_MS: u32 = 1000;
const LIST_POLL_MS: u32 = 5000;

fn main() {
    dioxus::launch(App);
}

// --- browser helpers -------------------------------------------------------

/// GET (or POST) a JSON API route; errors carry the API's reason.
async fn api<T: DeserializeOwned>(method: &str, url: &str) -> Result<T, ApiError> {
    let script = format!(
        "const r = await fetch({url}, {{method: {method}}}); return [r.status, await r.text()];",
        url = serde_json::to_string(url).unwrap_or_default(),
        method = serde_json::to_string(method).unwrap_or_default(),
    );
    let network = |m: String| ApiError {
        reason: "NETWORK".into(),
        message: m,
    };
    let (status, text): (u16, String) = document::eval(&script)
        .join()
        .await
        .map_err(|e| network(format!("cannot reach the local server: {e}")))?;
    if (200..300).contains(&status) {
        serde_json::from_str(&text).map_err(|e| network(format!("bad response: {e}")))
    } else {
        Err(serde_json::from_str::<ApiError>(&text)
            .unwrap_or_else(|_| network(format!("HTTP {status}"))))
    }
}

async fn sleep_ms(ms: u32) {
    let _ = document::eval(&format!(
        "await new Promise(r => setTimeout(r, {ms})); return 0;"
    ))
    .join::<u32>()
    .await;
}

fn set_hash(hash: &str) {
    let _ = document::eval(&format!(
        "location.hash = {};",
        serde_json::to_string(hash).unwrap_or_default()
    ));
}

fn encode(value: &str) -> String {
    let mut out = String::new();
    for b in value.bytes() {
        if b.is_ascii_alphanumeric() || b"-_.~*/".contains(&b) {
            out.push(b as char);
        } else {
            out.push_str(&format!("%{b:02X}"));
        }
    }
    out
}

/// Route from the URL fragment: "#/sessions/<id>" or the session list.
#[derive(Clone, PartialEq)]
enum Route {
    List,
    Session(String),
}

fn parse_route(hash: &str) -> Route {
    let path = hash.trim_start_matches('#');
    let path = path.split('?').next().unwrap_or("");
    match path.strip_prefix("/sessions/") {
        Some(id) if !id.is_empty() => Route::Session(id.to_string()),
        _ => Route::List,
    }
}

// --- app -------------------------------------------------------------------

#[component]
fn App() -> Element {
    let mut route = use_signal(|| Route::List);
    let mut tz_offset_min = use_context_provider(|| Signal::new(0_i64));
    let mut theme = use_signal(|| "light".to_string());
    let mut daemon = use_signal(|| None::<Result<DaemonStatus, ApiError>>);

    // Follow the URL fragment.
    use_future(move || async move {
        let mut eval = document::eval(
            "dioxus.send(location.hash);
             window.addEventListener('hashchange', () => dioxus.send(location.hash));
             await new Promise(() => {});",
        );
        while let Ok(hash) = eval.recv::<String>().await {
            route.set(parse_route(&hash));
        }
    });
    // Theme: stored choice, else the OS setting; time zone for display.
    use_future(move || async move {
        let script = "const saved = localStorage.getItem('agent-trace-theme');
            const t = saved || (matchMedia('(prefers-color-scheme: dark)').matches ? 'dark' : 'light');
            document.documentElement.dataset.theme = t;
            return [t, new Date().getTimezoneOffset()];";
        if let Ok((t, offset)) = document::eval(script).join::<(String, i64)>().await {
            theme.set(t);
            tz_offset_min.set(offset);
        }
    });
    use_future(move || async move {
        loop {
            daemon.set(Some(api::<DaemonStatus>("GET", "/api/status").await));
            sleep_ms(LIST_POLL_MS).await;
        }
    });

    let toggle_theme = move |_| {
        let next = if theme() == "dark" { "light" } else { "dark" };
        theme.set(next.to_string());
        let _ = document::eval(&format!(
            "document.documentElement.dataset.theme = '{next}'; localStorage.setItem('agent-trace-theme', '{next}');"
        ));
    };

    rsx! {
        style { {CSS} }
        header { class: "top",
            a { class: "brand", href: "#/", "agent-trace" }
            span { class: "daemon",
                match daemon() {
                    None => rsx! { "connecting…" },
                    Some(Ok(s)) => rsx! {
                        span { class: "dot ok" }
                        "daemon {s.version} · {s.active_session_count} active"
                    },
                    Some(Err(e)) => rsx! {
                        span { class: "dot bad" }
                        "{e.message}"
                    },
                }
            }
            button { class: "theme", onclick: toggle_theme,
                if theme() == "dark" { "Light theme" } else { "Dark theme" }
            }
        }
        main {
            match route() {
                Route::List => rsx! { SessionListPage {} },
                Route::Session(id) => rsx! { SessionPage { key: "{id}", id: id.clone() } },
            }
        }
    }
}

// --- session list ----------------------------------------------------------

#[component]
fn SessionListPage() -> Element {
    let mut sessions = use_signal(|| None::<Result<SessionList, ApiError>>);
    let tz: Signal<i64> = use_context();
    use_future(move || async move {
        loop {
            sessions.set(Some(api::<SessionList>("GET", "/api/sessions").await));
            sleep_ms(LIST_POLL_MS).await;
        }
    });
    let content = match sessions() {
        None => rsx! { p { class: "muted", "Loading sessions…" } },
        Some(Err(e)) => rsx! { p { class: "error", "Cannot load sessions: {e.message}" } },
        Some(Ok(list)) if list.sessions.is_empty() => rsx! {
            p { class: "muted", "No sessions yet. Start one with: agent-trace run -- <command>" }
        },
        Some(Ok(list)) => rsx! {
            table { class: "sessions",
                thead { tr {
                    th { "Started" } th { "Ended" } th { "Command" } th { "Status" }
                    th { class: "num", "Events" } th { class: "num", "Alerts" } th { "Loss" }
                } }
                tbody {
                    for s in list.sessions {
                        SessionRow { key: "{s.id}", session: s, tz: tz() }
                    }
                }
            }
        },
    };
    rsx! {
        h1 { "Sessions" }
        {content}
    }
}

#[component]
fn SessionRow(session: Session, tz: i64) -> Element {
    let s = session;
    let href = format!("#/sessions/{}", s.id);
    let ended = if s.ended_at_unix_ns == 0 {
        "—".to_string()
    } else {
        format::date_time(s.ended_at_unix_ns, tz)
    };
    rsx! {
        tr { class: "row",
            onclick: move |_| set_hash(&href),
            td { {format::date_time(s.started_at_unix_ns, tz)} }
            td { {ended} }
            td { class: "mono", {s.command_line.clone()} }
            td { StatusBadge { status: s.status.clone() } }
            td { class: "num", "{s.event_count}" }
            td { class: "num", "{s.alert_count}" }
            td { LossMarker { session: s.clone() } }
        }
    }
}

#[component]
fn StatusBadge(status: String) -> Element {
    rsx! { span { class: "badge {status}", "{status}" } }
}

#[component]
fn LossMarker(session: Session) -> Element {
    if !session.incomplete {
        return rsx! { span { class: "muted", "none" } };
    }
    let text = if session.lost_event_count > 0 {
        format!("incomplete · {} lost", session.lost_event_count)
    } else {
        "incomplete".to_string()
    };
    rsx! { span { class: "loss", "⚠ {text}" } }
}

// --- session detail --------------------------------------------------------

#[derive(Clone, PartialEq, Default)]
struct Filter {
    category: String, // "" | a contract event type name (api_types::EVENT_TYPE_NAMES)
    pid: String,      // "" or "<pid>:<ticks>"
    path: String,
    alerts_only: bool,
}

impl Filter {
    fn query(&self) -> String {
        let mut q = String::new();
        if !self.category.is_empty() {
            q += &format!("&types={}", self.category);
        }
        if !self.pid.is_empty() {
            q += &format!("&pid={}", encode(&self.pid));
        }
        if !self.path.is_empty() {
            q += &format!("&path={}", encode(&self.path));
        }
        if self.alerts_only {
            q += "&alerts_only=true";
        }
        q
    }
    fn is_empty(&self) -> bool {
        *self == Filter::default()
    }
}

#[component]
fn SessionPage(id: String) -> Element {
    let tz: Signal<i64> = use_context();
    let mut session = use_signal(|| None::<Result<Session, ApiError>>);
    let mut events = use_signal(Vec::<Event>::new);
    let mut processes = use_signal(Vec::<(String, String)>::new); // (pid:ticks, label)
    let mut filter = use_signal(Filter::default);
    let mut load_error = use_signal(|| None::<String>);
    let mut path_input = use_signal(String::new);

    let session_id = id.clone();
    // Load stored events, then follow new ones while the session is active.
    use_future(move || {
        let id = session_id.clone();
        async move {
            let mut applied: Option<Filter> = None;
            let mut after_seq = 0_u64;
            loop {
                let current = filter();
                if applied.as_ref() != Some(&current) {
                    events.set(Vec::new());
                    after_seq = 0;
                    applied = Some(current.clone());
                }
                let s = api::<Session>("GET", &format!("/api/sessions/{id}")).await;
                let active = matches!(&s, Ok(s) if s.status == "active");
                let found = s.is_ok();
                session.set(Some(s));
                if found {
                    // Read every page after the last seq seen.
                    loop {
                        let url = format!(
                            "/api/sessions/{id}/events?after_seq={after_seq}&page_size=500{}",
                            current.query()
                        );
                        match api::<EventPage>("GET", &url).await {
                            Ok(page) => {
                                load_error.set(None);
                                if let Some(last) = page.events.last() {
                                    after_seq = last.seq;
                                }
                                let mut known = processes();
                                for e in &page.events {
                                    let key =
                                        format!("{}:{}", e.process.pid, e.process.start_time_ticks);
                                    if !known.iter().any(|(k, _)| *k == key) {
                                        let label = match &e.body {
                                            EventBody::ProcessExec { path, .. } => {
                                                format!("{} {}", e.process.pid, path)
                                            }
                                            _ => e.process.pid.to_string(),
                                        };
                                        known.push((key, label));
                                    } else if let EventBody::ProcessExec { path, .. } = &e.body
                                        && let Some(entry) =
                                            known.iter_mut().find(|(k, _)| *k == key)
                                    {
                                        entry.1 = format!("{} {}", e.process.pid, path);
                                    }
                                }
                                processes.set(known);
                                events.write().extend(page.events);
                                if !page.has_more {
                                    break;
                                }
                            }
                            Err(e) => {
                                load_error.set(Some(e.message));
                                break;
                            }
                        }
                    }
                }
                // Ended sessions are complete after one read; keep watching
                // for filter changes only.
                if !active && found {
                    while filter() == current {
                        sleep_ms(300).await;
                    }
                    continue;
                }
                sleep_ms(LIVE_POLL_MS).await;
            }
        }
    });

    // PRD figure 9: Stop asks first, because it ends recording only and the
    // observed program keeps running.
    let mut confirm_stop = use_signal(|| false);
    let stop_id = id.clone();
    let stop = move |_| {
        confirm_stop.set(false);
        let id = stop_id.clone();
        spawn(async move {
            if let Err(e) = api::<Session>("POST", &format!("/api/sessions/{id}/stop")).await {
                load_error.set(Some(e.message));
            }
        });
    };

    let header = match session() {
        None => rsx! { p { class: "muted", "Loading session…" } },
        Some(Err(e)) => rsx! { p { class: "error", "Cannot load session {id}: {e.message}" } },
        Some(Ok(s)) => {
            let ended = if s.ended_at_unix_ns == 0 {
                "—".to_string()
            } else {
                format::date_time(s.ended_at_unix_ns, tz())
            };
            rsx! {
                div { class: "session-head",
                    h1 { class: "mono", {s.command_line.clone()} }
                    div { class: "facts",
                        StatusBadge { status: s.status.clone() }
                        span { "started {format::date_time(s.started_at_unix_ns, tz())}" }
                        span { "ended {ended}" }
                        span { "{s.event_count} events" }
                        span { "{s.alert_count} alerts" }
                        span { "root PID {s.root.pid}" }
                        if s.status == "active" {
                            span { "{s.live_process_count} live processes" }
                        }
                        LossMarker { session: s.clone() }
                        if s.status == "active" {
                            button { class: "stop", onclick: move |_| confirm_stop.set(true), "Stop session" }
                        }
                    }
                    if s.status == "active" && confirm_stop() {
                        div { class: "confirm-backdrop",
                            div {
                                class: "confirm",
                                role: "alertdialog",
                                aria_modal: "true",
                                aria_labelledby: "stop-confirm-title",
                                h2 { id: "stop-confirm-title", "Stop observing this session?" }
                                p { "Only recording stops. The running program keeps running." }
                                p { class: "muted small", "기록만 중지되며, 실행 중인 프로그램은 계속 실행됩니다." }
                                div { class: "confirm-actions",
                                    button { autofocus: true, onclick: move |_| confirm_stop.set(false), "Cancel" }
                                    button { class: "stop", onclick: stop, "Stop" }
                                }
                            }
                        }
                    }
                    p { class: "muted small", "Session {s.id}" }
                }
            }
        }
    };

    let shown = events();
    let count = shown.len();
    let filtered = !filter().is_empty();
    let active = matches!(session(), Some(Ok(ref s)) if s.status == "active");
    rsx! {
        p { a { href: "#/", "← All sessions" } }
        {header}
        ScopeNote {}
        AlertsPanel { id: id.clone() }
        if active {
            OpenFilesPanel { id: id.clone() }
        }
        h2 { "Timeline" }
        div { class: "filters",
            label { "Type "
                select {
                    value: "{filter().category}",
                    onchange: move |e| filter.write().category = e.value(),
                    option { value: "", "All" }
                    option { value: "process_exec", "Process exec" }
                    option { value: "process_created", "Process created" }
                    option { value: "process_exit", "Process exit" }
                    option { value: "file_open", "File open" }
                    option { value: "file_io", "File I/O" }
                    option { value: "file_close", "File close" }
                    option { value: "file_change", "File change" }
                    option { value: "loss", "Loss" }
                }
            }
            label { "Process "
                select {
                    value: "{filter().pid}",
                    onchange: move |e| filter.write().pid = e.value(),
                    option { value: "", "All" }
                    for (key, label) in processes() {
                        option { key: "{key}", value: "{key}", "{label}" }
                    }
                }
            }
            label { "Path "
                input {
                    r#type: "text",
                    placeholder: "/usr/bin/*  or  **/.env",
                    value: "{path_input}",
                    oninput: move |e| path_input.set(e.value()),
                    onkeydown: move |e| if e.key() == Key::Enter { filter.write().path = path_input(); },
                }
            }
            button { onclick: move |_| filter.write().path = path_input(), "Apply" }
            label { class: "check",
                input {
                    r#type: "checkbox",
                    checked: filter().alerts_only,
                    onchange: move |e| filter.write().alerts_only = e.checked(),
                }
                " Only events with alerts"
            }
            if filtered {
                button { onclick: move |_| { path_input.set(String::new()); filter.set(Filter::default()); }, "Clear" }
            }
        }
        if let Some(e) = load_error() {
            p { class: "error", "{e}" }
        }
        p { class: "muted small",
            if filtered { "{count} loaded (filtered; loss events are always shown)" } else { "{count} events" }
        }
        table { class: "timeline",
            thead { tr { th { class: "num", "#" } th { "Time" } th { "Process" } th { "Event" } th { "Details" } } }
            tbody {
                for e in shown {
                    EventRow { key: "{e.seq}", event: e, tz: tz() }
                }
            }
        }
        if count == 0 && session().is_some() {
            p { class: "muted",
                if filtered { "No event matches this filter. Filters combine with AND." } else { "No events recorded yet." }
            }
        }
    }
}

#[component]
fn EventRow(event: Event, tz: i64) -> Element {
    let e = event;
    let (kind, details) = format::describe(&e.body);
    let class = format!("ev {}", e.body.category());
    let tid = if e.tid != 0 && e.tid != e.process.pid {
        format!(" (tid {})", e.tid)
    } else {
        String::new()
    };
    let process = if matches!(e.body, EventBody::Loss { .. }) {
        "—".to_string()
    } else {
        format!("{}{tid}", e.process.pid)
    };
    let severity = top_severity(e.alerts.iter().map(|a| a.severity.as_str()));
    let class = if severity.is_empty() {
        class
    } else {
        format!("{class} alerted sev-{severity}")
    };
    rsx! {
        tr { class: "{class}", id: "ev-{e.seq}",
            td { class: "num", "{e.seq}" }
            td { class: "mono", {format::time(e.time_unix_ns, tz)} }
            td { class: "mono", "{process}" }
            td { span { class: "kind", "{kind}" } }
            td { class: "mono details",
                "{details}"
                for a in e.alerts.iter() {
                    span { class: "alert-tag sev-{a.severity}", title: "{a.description}",
                        "⚠ {a.severity}: {a.rule_id}"
                    }
                }
            }
        }
    }
}

/// The most severe of the given severities ("" if none).
fn top_severity<'a>(severities: impl Iterator<Item = &'a str>) -> &'static str {
    let mut top = "";
    for s in severities {
        top = match (top, s) {
            (_, "critical") | ("critical", _) => "critical",
            (_, "warn") | ("warn", _) => "warn",
            (_, "info") | ("info", _) => "info",
            _ => "other",
        };
    }
    top
}

/// What this record covers, so that "no alert" is not read as "nothing
/// happened" (collection scope of this build, and rules being optional).
#[component]
fn ScopeNote() -> Element {
    rsx! {
        details { class: "scope",
            summary { "What this record covers — and what it does not" }
            ul {
                li { "Recorded: programs started and ended (exec, fork, exit), files opened and closed, per-open-file read/write totals (read, write, pread64, pwrite64, readv, writev), and file creation, deletion, rename and truncation." }
                li { "Not recorded by this build: network activity, and file data moved by memory mapping, sendfile, splice, or io_uring." }
                li { "Alerts come only from the rules in /etc/agent-trace/rules.toml. If the daemon started without that file it printed \"risk alerts are disabled\", and no alerts are raised. Zero alerts does not mean nothing risky happened." }
                li { "\"Sensitive file opened\": the file was opened in a mode that allows reading. \"Sensitive file read\": a read of that open file returned data." }
            }
        }
    }
}

#[component]
fn AlertsPanel(id: String) -> Element {
    let tz: Signal<i64> = use_context();
    let mut alerts = use_signal(|| None::<Result<Vec<AlertEvidence>, ApiError>>);
    let session_id = id.clone();
    use_future(move || {
        let id = session_id.clone();
        async move {
            loop {
                alerts.set(Some(
                    api::<Vec<AlertEvidence>>("GET", &format!("/api/sessions/{id}/alerts")).await,
                ));
                let active = matches!(
                    api::<Session>("GET", &format!("/api/sessions/{id}")).await,
                    Ok(s) if s.status == "active"
                );
                if !active {
                    break;
                }
                sleep_ms(LIVE_POLL_MS * 2).await;
            }
        }
    });
    let body = match alerts() {
        None => rsx! { p { class: "muted", "Loading alerts…" } },
        Some(Err(e)) => rsx! { p { class: "error", "Cannot load alerts: {e.message}" } },
        Some(Ok(list)) if list.is_empty() => rsx! {
            p { class: "muted", "No alerts in this session. See \"What this record covers\" above for what rules can and cannot see." }
        },
        Some(Ok(list)) => rsx! {
            for (i, a) in list.into_iter().enumerate() {
                AlertCard { key: "{a.event_seq}-{i}", evidence: a, tz: tz() }
            }
        },
    };
    rsx! {
        h2 { "Alerts" }
        div { class: "alerts", {body} }
    }
}

#[component]
fn AlertCard(evidence: AlertEvidence, tz: i64) -> Element {
    let a = evidence;
    let seq = a.event_seq;
    let observed = format::observed(&a);
    let access = format!(
        "opened for {} (fd {})",
        a.access.replace('_', " and "),
        a.fd
    );
    let program = format::program(&a);
    let when = format::date_time(a.time_unix_ns, tz);
    let show = move |_| {
        let _ = document::eval(&format!(
            "const r = document.getElementById('ev-{seq}'); if (r) {{ r.scrollIntoView({{block: 'center'}}); r.classList.add('flash'); setTimeout(() => r.classList.remove('flash'), 1500); }}"
        ));
    };
    rsx! {
        div { class: "alert-card sev-{a.alert.severity}",
            div { class: "alert-title",
                span { class: "sev", "{a.alert.severity}" }
                strong { "{a.title}" }
                span { class: "muted", " · {when}" }
            }
            dl {
                dt { "File" } dd { class: "mono", "{a.path}" }
                if !a.access.is_empty() {
                    dt { "Access" } dd { "{access}" }
                }
                dt { "Program" } dd { class: "mono", "{program}" }
                if !observed.is_empty() {
                    dt { "Observed" } dd { "{observed}" }
                }
                dt { "Why" } dd { "Rule ", span { class: "mono", "{a.alert.rule_id}" }, ": {a.alert.description}" }
            }
            button { class: "link", onclick: show, "Show event #{seq} in the timeline" }
        }
    }
}

/// Files open right now in a live session (REQ-DASH-4).
#[component]
fn OpenFilesPanel(id: String) -> Element {
    let mut files = use_signal(|| None::<Result<Vec<OpenFile>, ApiError>>);
    let session_id = id.clone();
    use_future(move || {
        let id = session_id.clone();
        async move {
            loop {
                files.set(Some(
                    api::<Vec<OpenFile>>("GET", &format!("/api/sessions/{id}/open-files")).await,
                ));
                sleep_ms(LIVE_POLL_MS).await;
            }
        }
    });
    let body = match files() {
        None => rsx! { p { class: "muted", "Loading open files…" } },
        Some(Err(e)) => rsx! { p { class: "error", "Cannot load open files: {e.message}" } },
        Some(Ok(list)) if list.is_empty() => {
            rsx! { p { class: "muted", "No files opened by this session are open now." } }
        }
        Some(Ok(list)) => rsx! {
            table { class: "open-files",
                thead { tr { th { "PID" } th { class: "num", "FD" } th { "Access" } th { "Path" } } }
                tbody {
                    for f in list {
                        tr { key: "{f.process.pid}-{f.fd}-{f.path}",
                            td { class: "mono", "{f.process.pid}" }
                            td { class: "num", "{f.fd}" }
                            td { "{f.access}" }
                            td { class: "mono", "{f.path}" }
                        }
                    }
                }
            }
        },
    };
    rsx! {
        h2 { "Open files (live)" }
        p { class: "muted small", "Files opened during this session and not yet closed; updated every second. Files opened before the session started are not listed." }
        {body}
    }
}
