//! A fake daemon for checking the dashboard UI without root. It serves one
//! fixed, ended RUN session with made-up events on a Unix socket. Not a
//! tracing test: nothing here comes from the kernel.
//!
//! cargo run -p daemon-client --features test-support --example fake_daemon -- /tmp/fake.sock

use daemon_client::v1::{
    self,
    daemon_service_server::{DaemonService, DaemonServiceServer},
};
use tonic::{Request, Response, Status};

const SESSION: &str = "0190f000-0000-7000-8000-000000000001";
const T0: i64 = 1_796_801_405_000_000_000;

struct Fake;

fn session() -> v1::Session {
    v1::Session {
        id: SESSION.into(),
        kind: v1::SessionKind::Run as i32,
        status: v1::SessionStatus::Ended as i32,
        owner_uid: 1000,
        root: Some(v1::ProcessRef {
            pid: 100,
            start_time_ticks: 5000,
        }),
        command_line: "sh -c '/bin/true --token=***; exit 3'".into(),
        started_at_unix_ns: T0,
        ended_at_unix_ns: T0 + 20_000_000,
        event_count: 5,
        ..Default::default()
    }
}

fn event(seq: u64, pid: u32, body: v1::event::Body) -> v1::Event {
    v1::Event {
        session_id: SESSION.into(),
        seq,
        time_unix_ns: T0 + seq as i64 * 1_000_000,
        process: Some(v1::ProcessRef {
            pid,
            start_time_ticks: 5000 + u64::from(pid),
        }),
        tid: pid,
        body: Some(body),
        ..Default::default()
    }
}

fn events() -> Vec<v1::Event> {
    use v1::event::Body;
    let exec = |path: &str, argv: &[&str]| {
        Body::ProcessExec(v1::ProcessExec {
            path: path.into(),
            argv: argv.iter().map(|s| s.to_string()).collect(),
            cwd: "/home/demo".into(),
            ..Default::default()
        })
    };
    let exit = |code| {
        Body::ProcessExit(v1::ProcessExit {
            status: Some(v1::process_exit::Status::ExitCode(code)),
        })
    };
    vec![
        event(
            1,
            100,
            exec(
                "/usr/bin/sh",
                &["sh", "-c", "/bin/true --token=***; exit 3"],
            ),
        ),
        event(
            2,
            101,
            Body::ProcessCreated(v1::ProcessCreated {
                parent: Some(v1::ProcessRef {
                    pid: 100,
                    start_time_ticks: 5100,
                }),
                existing_at_attach: false,
            }),
        ),
        event(3, 101, exec("/usr/bin/true", &["/bin/true", "--token=***"])),
        event(4, 101, exit(0)),
        event(5, 100, exit(3)),
    ]
}

#[tonic::async_trait]
impl DaemonService for Fake {
    async fn get_daemon_status(
        &self,
        _: Request<v1::GetDaemonStatusRequest>,
    ) -> Result<Response<v1::DaemonStatus>, Status> {
        Ok(Response::new(v1::DaemonStatus {
            version: "fake".into(),
            api_version: "v1".into(),
            tracing_available: true,
            ..Default::default()
        }))
    }
    async fn start_session(
        &self,
        _: Request<v1::StartSessionRequest>,
    ) -> Result<Response<v1::Session>, Status> {
        Err(Status::unimplemented("fake daemon"))
    }
    async fn stop_session(
        &self,
        _: Request<v1::StopSessionRequest>,
    ) -> Result<Response<v1::Session>, Status> {
        Err(Status::unimplemented("fake daemon"))
    }
    async fn list_sessions(
        &self,
        _: Request<v1::ListSessionsRequest>,
    ) -> Result<Response<v1::ListSessionsResponse>, Status> {
        Ok(Response::new(v1::ListSessionsResponse {
            sessions: vec![session()],
            next_page_token: String::new(),
        }))
    }
    async fn get_session(
        &self,
        r: Request<v1::GetSessionRequest>,
    ) -> Result<Response<v1::Session>, Status> {
        if r.get_ref().session_id == SESSION {
            Ok(Response::new(session()))
        } else {
            Err(Status::not_found("no session"))
        }
    }
    async fn list_events(
        &self,
        r: Request<v1::ListEventsRequest>,
    ) -> Result<Response<v1::ListEventsResponse>, Status> {
        let after = r.get_ref().after_seq;
        let types = r
            .get_ref()
            .filter
            .as_ref()
            .map(|f| f.types.clone())
            .unwrap_or_default();
        let events = events()
            .into_iter()
            .filter(|e| e.seq > after)
            .filter(|e| {
                use v1::event::Body;
                let t = match e.body {
                    Some(Body::ProcessCreated(_)) => v1::EventType::ProcessCreated,
                    Some(Body::ProcessExec(_)) => v1::EventType::ProcessExec,
                    Some(Body::ProcessExit(_)) => v1::EventType::ProcessExit,
                    _ => v1::EventType::Loss,
                } as i32;
                types.is_empty() || types.contains(&t)
            })
            .collect();
        Ok(Response::new(v1::ListEventsResponse {
            events,
            has_more: false,
        }))
    }
    async fn list_open_files(
        &self,
        _: Request<v1::ListOpenFilesRequest>,
    ) -> Result<Response<v1::ListOpenFilesResponse>, Status> {
        Ok(Response::new(v1::ListOpenFilesResponse::default()))
    }
    type StreamEventsStream = tonic::codegen::BoxStream<v1::Event>;
    async fn stream_events(
        &self,
        _: Request<v1::StreamEventsRequest>,
    ) -> Result<Response<Self::StreamEventsStream>, Status> {
        Err(Status::unimplemented("fake daemon"))
    }
}

#[tokio::main]
async fn main() -> Result<(), Box<dyn std::error::Error>> {
    let path = std::env::args()
        .nth(1)
        .ok_or("usage: fake_daemon <socket>")?;
    let _ = std::fs::remove_file(&path);
    let listener = tokio::net::UnixListener::bind(&path)?;
    eprintln!("fake daemon (sample data only) on {path}");
    tonic::transport::Server::builder()
        .add_service(DaemonServiceServer::new(Fake))
        .serve_with_incoming(tokio_stream::wrappers::UnixListenerStream::new(listener))
        .await?;
    Ok(())
}
