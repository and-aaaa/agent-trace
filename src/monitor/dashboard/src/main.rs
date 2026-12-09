//! Dashboard SPA (Dioxus web). Pages: session list (REQ-DASH-1) and session
//! detail with a timeline that updates while the session is active and shows
//! the stored history once it ended (REQ-DASH-2), filters (REQ-DASH-3), the
//! loss marker (REQ-DASH-5), and light/dark themes (REQ-DASH-6).
//!
//! Data comes from the local server's JSON API. Browser calls go through
//! `document::eval`; JSON text is parsed in Rust so 64-bit values stay exact.

mod format;

use api_types::{ApiError, DaemonStatus, Event, EventBody, EventPage, Session, SessionList};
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
    category: String, // "" | "process_exec" | "process_created" | "process_exit" | "loss"
    pid: String,      // "" or "<pid>:<ticks>"
    path: String,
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

    let stop_id = id.clone();
    let stop = move |_| {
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
                            button { class: "stop", onclick: stop, "Stop session" }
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
    rsx! {
        p { a { href: "#/", "← All sessions" } }
        {header}
        div { class: "filters",
            label { "Type "
                select {
                    value: "{filter().category}",
                    onchange: move |e| filter.write().category = e.value(),
                    option { value: "", "All" }
                    option { value: "process_exec", "Process exec" }
                    option { value: "process_created", "Process created" }
                    option { value: "process_exit", "Process exit" }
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
    rsx! {
        tr { class: "{class}",
            td { class: "num", "{e.seq}" }
            td { class: "mono", {format::time(e.time_unix_ns, tz)} }
            td { class: "mono", "{process}" }
            td { span { class: "kind", "{kind}" } }
            td { class: "mono details", "{details}" }
        }
    }
}
