//! Local web server of `agent-trace monitor` (monitor.md "Internal HTTP API"):
//! JSON routes backed by CON-daemon-api, and the embedded dashboard SPA.
//! Binds 127.0.0.1 only; rejects other Host values and cross-site POSTs
//! (NFR-PRIV-2, PRD 10.4).

pub mod convert;
pub mod evidence;

use std::path::PathBuf;
use std::sync::Arc;

use api_types as api;
use axum::Router;
use axum::extract::{Path, Query, Request, State};
use axum::http::{HeaderMap, Method, StatusCode, header};
use axum::middleware::{self, Next};
use axum::response::{IntoResponse, Json, Response};
use axum::routing::{get, post};
use daemon_client::v1;
use rust_embed::RustEmbed;
use serde::Deserialize;

#[derive(RustEmbed)]
#[folder = "$AGENT_TRACE_DASHBOARD_DIST"]
struct Assets;

#[derive(Clone)]
pub struct AppState {
    pub socket: PathBuf,
    pub port: u16,
}

/// An HTTP error with the API's JSON body.
#[derive(Debug)]
pub struct HttpError {
    pub status: StatusCode,
    pub body: api::ApiError,
}

impl IntoResponse for HttpError {
    fn into_response(self) -> Response {
        (self.status, Json(self.body)).into_response()
    }
}

impl HttpError {
    fn new(status: StatusCode, reason: &str, message: impl Into<String>) -> Self {
        Self {
            status,
            body: api::ApiError {
                reason: reason.to_string(),
                message: message.into(),
            },
        }
    }

    fn unavailable() -> Self {
        Self::new(
            StatusCode::SERVICE_UNAVAILABLE,
            "DAEMON_UNAVAILABLE",
            "the daemon cannot be reached",
        )
    }

    /// gRPC status -> HTTP status, keeping the contract reason.
    pub fn from_status(status: &tonic::Status) -> Self {
        let reason = daemon_client::error_reason(status);
        if reason.is_none() && status.code() == tonic::Code::Unavailable {
            return Self::unavailable();
        }
        let http = match status.code() {
            tonic::Code::InvalidArgument => StatusCode::BAD_REQUEST,
            tonic::Code::NotFound => StatusCode::NOT_FOUND,
            tonic::Code::PermissionDenied => StatusCode::FORBIDDEN,
            tonic::Code::AlreadyExists | tonic::Code::FailedPrecondition => StatusCode::CONFLICT,
            tonic::Code::ResourceExhausted => StatusCode::TOO_MANY_REQUESTS,
            tonic::Code::Unavailable => StatusCode::SERVICE_UNAVAILABLE,
            tonic::Code::Unimplemented => StatusCode::NOT_IMPLEMENTED,
            _ => StatusCode::INTERNAL_SERVER_ERROR,
        };
        let reason = reason
            .map(|r| r.reason)
            .unwrap_or_else(|| "INTERNAL".to_string());
        Self::new(http, &reason, status.message())
    }
}

type HttpResult<T> = Result<Json<T>, HttpError>;

async fn client(state: &AppState) -> Result<daemon_client::Client, HttpError> {
    daemon_client::connect(state.socket.clone())
        .await
        .map_err(|_| HttpError::unavailable())
}

pub fn router(state: AppState) -> Router {
    let state = Arc::new(state);
    Router::new()
        .route("/api/status", get(status))
        .route("/api/sessions", get(list_sessions))
        .route("/api/sessions/{id}", get(get_session))
        .route("/api/sessions/{id}/stop", post(stop_session))
        .route("/api/sessions/{id}/events", get(list_events))
        .route("/api/sessions/{id}/alerts", get(list_alerts))
        .route("/api/sessions/{id}/open-files", get(list_open_files))
        .fallback(get(static_asset))
        .layer(middleware::from_fn_with_state(state.clone(), guard))
        .with_state(state)
}

/// Serves the API and the dashboard until `shutdown` completes.
pub async fn serve(
    listener: tokio::net::TcpListener,
    state: AppState,
    shutdown: impl std::future::Future<Output = ()> + Send + 'static,
) -> std::io::Result<()> {
    axum::serve(listener, router(state))
        .with_graceful_shutdown(shutdown)
        .await
}

/// Host check on every request; Origin check on POST.
async fn guard(State(state): State<Arc<AppState>>, request: Request, next: Next) -> Response {
    let allowed_hosts = [
        format!("127.0.0.1:{}", state.port),
        format!("localhost:{}", state.port),
    ];
    let host = request
        .headers()
        .get(header::HOST)
        .and_then(|h| h.to_str().ok())
        .unwrap_or("");
    if !allowed_hosts.iter().any(|h| h == host) {
        return HttpError::new(StatusCode::FORBIDDEN, "FORBIDDEN", "unexpected Host")
            .into_response();
    }
    if request.method() == Method::POST {
        let origin = request
            .headers()
            .get(header::ORIGIN)
            .and_then(|h| h.to_str().ok())
            .unwrap_or("");
        if !allowed_hosts
            .iter()
            .any(|h| origin == format!("http://{h}"))
        {
            return HttpError::new(StatusCode::FORBIDDEN, "FORBIDDEN", "cross-origin request")
                .into_response();
        }
    }
    next.run(request).await
}

async fn status(State(state): State<Arc<AppState>>) -> HttpResult<api::DaemonStatus> {
    let mut c = client(&state).await?;
    let reply = c
        .get_daemon_status(v1::GetDaemonStatusRequest {})
        .await
        .map_err(|s| HttpError::from_status(&s))?;
    Ok(Json(convert::daemon_status(reply.into_inner())))
}

#[derive(Deserialize, Default)]
struct SessionQuery {
    status: Option<String>,
    page_token: Option<String>,
}

async fn list_sessions(
    State(state): State<Arc<AppState>>,
    Query(q): Query<SessionQuery>,
) -> HttpResult<api::SessionList> {
    let mut statuses = Vec::new();
    for name in q
        .status
        .iter()
        .flat_map(|s| s.split(','))
        .filter(|s| !s.is_empty())
    {
        let value = convert::status_value(name).ok_or_else(|| {
            HttpError::new(
                StatusCode::BAD_REQUEST,
                "INVALID_ARGUMENT",
                format!("unknown status {name}"),
            )
        })?;
        statuses.push(value as i32);
    }
    let mut c = client(&state).await?;
    let reply = c
        .list_sessions(v1::ListSessionsRequest {
            statuses,
            page_token: q.page_token.unwrap_or_default(),
            ..Default::default()
        })
        .await
        .map_err(|s| HttpError::from_status(&s))?
        .into_inner();
    Ok(Json(api::SessionList {
        sessions: reply.sessions.into_iter().map(convert::session).collect(),
        next_page_token: reply.next_page_token,
    }))
}

async fn get_session(
    State(state): State<Arc<AppState>>,
    Path(id): Path<String>,
) -> HttpResult<api::Session> {
    let mut c = client(&state).await?;
    let reply = c
        .get_session(v1::GetSessionRequest { session_id: id })
        .await
        .map_err(|s| HttpError::from_status(&s))?;
    Ok(Json(convert::session(reply.into_inner())))
}

async fn stop_session(
    State(state): State<Arc<AppState>>,
    Path(id): Path<String>,
) -> HttpResult<api::Session> {
    let mut c = client(&state).await?;
    let reply = c
        .stop_session(v1::StopSessionRequest { session_id: id })
        .await
        .map_err(|s| HttpError::from_status(&s))?;
    Ok(Json(convert::session(reply.into_inner())))
}

/// `pid` is "<pid>:<start_time_ticks>" (a ProcessRef); `types` is a
/// comma-separated list of api_types::EVENT_TYPE_NAMES.
#[derive(Deserialize, Default)]
struct EventQuery {
    after_seq: Option<u64>,
    page_size: Option<u32>,
    types: Option<String>,
    pid: Option<String>,
    path: Option<String>,
    domain: Option<String>,
    alerts_only: Option<bool>,
}

fn event_filter(q: &EventQuery) -> Result<v1::EventFilter, HttpError> {
    let bad = |m: String| HttpError::new(StatusCode::BAD_REQUEST, "INVALID_ARGUMENT", m);
    let mut filter = v1::EventFilter::default();
    for name in q
        .types
        .iter()
        .flat_map(|s| s.split(','))
        .filter(|s| !s.is_empty())
    {
        let value = convert::event_type_value(name)
            .ok_or_else(|| bad(format!("unknown event type {name}")))?;
        filter.types.push(value as i32);
    }
    if let Some(pid) = q.pid.as_deref().filter(|p| !p.is_empty()) {
        let (pid, ticks) = pid
            .split_once(':')
            .ok_or_else(|| bad("pid must be <pid>:<start_time_ticks>".into()))?;
        filter.process = Some(v1::ProcessRef {
            pid: pid.parse().map_err(|_| bad("bad pid".into()))?,
            start_time_ticks: ticks.parse().map_err(|_| bad("bad start time".into()))?,
        });
    }
    filter.path_glob = q.path.clone().unwrap_or_default();
    filter.domain_glob = q.domain.clone().unwrap_or_default();
    filter.alerts_only = q.alerts_only.unwrap_or(false);
    Ok(filter)
}

async fn list_events(
    State(state): State<Arc<AppState>>,
    Path(id): Path<String>,
    Query(q): Query<EventQuery>,
) -> HttpResult<api::EventPage> {
    let filter = event_filter(&q)?;
    let mut c = client(&state).await?;
    let reply = c
        .list_events(v1::ListEventsRequest {
            session_id: id,
            filter: Some(filter),
            after_seq: q.after_seq.unwrap_or(0),
            page_size: q.page_size.unwrap_or(0),
        })
        .await
        .map_err(|s| HttpError::from_status(&s))?
        .into_inner();
    Ok(Json(api::EventPage {
        events: reply.events.into_iter().map(convert::event).collect(),
        has_more: reply.has_more,
    }))
}

/// Every alert of a session with its evidence (evidence.rs).
async fn list_alerts(
    State(state): State<Arc<AppState>>,
    Path(id): Path<String>,
) -> HttpResult<Vec<api::AlertEvidence>> {
    let mut c = client(&state).await?;
    let mut events = Vec::new();
    let mut after_seq = 0;
    loop {
        let reply = c
            .list_events(v1::ListEventsRequest {
                session_id: id.clone(),
                filter: None,
                after_seq,
                page_size: 1000,
            })
            .await
            .map_err(|s| HttpError::from_status(&s))?
            .into_inner();
        if let Some(last) = reply.events.last() {
            after_seq = last.seq;
        }
        let done = !reply.has_more || reply.events.is_empty();
        events.extend(reply.events.into_iter().map(convert::event));
        if done {
            break;
        }
    }
    Ok(Json(evidence::alert_evidence(&events)))
}

/// Files open in a live session (REQ-FILE-4, REQ-DASH-4); empty once ended.
async fn list_open_files(
    State(state): State<Arc<AppState>>,
    Path(id): Path<String>,
) -> HttpResult<Vec<api::OpenFile>> {
    let mut c = client(&state).await?;
    let reply = c
        .list_open_files(v1::ListOpenFilesRequest { session_id: id })
        .await
        .map_err(|s| HttpError::from_status(&s))?
        .into_inner();
    Ok(Json(
        reply.files.into_iter().map(convert::open_file).collect(),
    ))
}

async fn static_asset(uri: axum::http::Uri) -> Response {
    let path = uri.path().trim_start_matches('/');
    let path = if path.is_empty() { "index.html" } else { path };
    let (file, name) = match Assets::get(path) {
        Some(f) => (f, path),
        // SPA routes live in the URL fragment, so any other path gets the page.
        None => match Assets::get("index.html") {
            Some(f) => (f, "index.html"),
            None => return StatusCode::NOT_FOUND.into_response(),
        },
    };
    let mut headers = HeaderMap::new();
    headers.insert(
        header::CONTENT_TYPE,
        content_type(name).parse().expect("static header value"),
    );
    headers.insert(
        header::X_CONTENT_TYPE_OPTIONS,
        "nosniff".parse().expect("static header value"),
    );
    (headers, file.data.into_owned()).into_response()
}

fn content_type(name: &str) -> &'static str {
    match name.rsplit('.').next() {
        Some("html") => "text/html; charset=utf-8",
        Some("js") => "text/javascript",
        Some("wasm") => "application/wasm",
        Some("css") => "text/css",
        Some("svg") => "image/svg+xml",
        Some("png") => "image/png",
        Some("ico") => "image/x-icon",
        Some("json") => "application/json",
        _ => "application/octet-stream",
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::body::Body;
    use tower::ServiceExt;

    fn app() -> Router {
        router(AppState {
            socket: PathBuf::from("/nonexistent/agent-trace.sock"),
            port: 8730,
        })
    }

    async fn call(method: Method, uri: &str, headers: &[(&str, &str)]) -> (StatusCode, String) {
        let mut request = Request::builder().method(method).uri(uri);
        for (k, v) in headers {
            request = request.header(*k, *v);
        }
        let response = app()
            .oneshot(request.body(Body::empty()).unwrap())
            .await
            .unwrap();
        let status = response.status();
        let body = axum::body::to_bytes(response.into_body(), 1 << 20)
            .await
            .unwrap();
        (status, String::from_utf8_lossy(&body).into_owned())
    }

    #[tokio::test]
    async fn rejects_unexpected_host() {
        let (status, body) =
            call(Method::GET, "/api/status", &[("host", "evil.example:8730")]).await;
        assert_eq!(status, StatusCode::FORBIDDEN);
        assert!(body.contains("FORBIDDEN"));
        let (status, _) = call(Method::GET, "/", &[("host", "127.0.0.1:9999")]).await;
        assert_eq!(status, StatusCode::FORBIDDEN);
    }

    #[tokio::test]
    async fn post_needs_matching_origin() {
        let host = ("host", "127.0.0.1:8730");
        let (status, _) = call(Method::POST, "/api/sessions/x/stop", &[host]).await;
        assert_eq!(status, StatusCode::FORBIDDEN);
        let (status, _) = call(
            Method::POST,
            "/api/sessions/x/stop",
            &[host, ("origin", "http://evil.example")],
        )
        .await;
        assert_eq!(status, StatusCode::FORBIDDEN);
        // Matching origin passes the guard; the daemon is unreachable here.
        let (status, body) = call(
            Method::POST,
            "/api/sessions/x/stop",
            &[host, ("origin", "http://127.0.0.1:8730")],
        )
        .await;
        assert_eq!(status, StatusCode::SERVICE_UNAVAILABLE);
        assert!(body.contains("DAEMON_UNAVAILABLE"));
    }

    #[tokio::test]
    async fn serves_the_page_for_any_other_path() {
        let (status, body) =
            call(Method::GET, "/sessions/abc", &[("host", "localhost:8730")]).await;
        assert_eq!(status, StatusCode::OK);
        assert!(body.contains("<html"));
    }

    #[test]
    fn filter_parsing() {
        let q = EventQuery {
            types: Some("process_exec,loss".into()),
            pid: Some("42:1234".into()),
            path: Some("/usr/**".into()),
            ..Default::default()
        };
        let f = event_filter(&q).unwrap();
        assert_eq!(
            f.types,
            vec![
                v1::EventType::ProcessExec as i32,
                v1::EventType::Loss as i32
            ]
        );
        assert_eq!(
            f.process,
            Some(v1::ProcessRef {
                pid: 42,
                start_time_ticks: 1234
            })
        );
        assert_eq!(f.path_glob, "/usr/**");
        assert!(
            event_filter(&EventQuery {
                pid: Some("42".into()),
                ..Default::default()
            })
            .is_err()
        );
        assert!(
            event_filter(&EventQuery {
                types: Some("bogus".into()),
                ..Default::default()
            })
            .is_err()
        );
    }
}
