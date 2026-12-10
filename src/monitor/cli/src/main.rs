//! The agent-trace executable (monitor.md "CLI output and exit codes").
//! This build: `run`, `monitor`, `stop`, `daemon status`. `watch`,
//! `daemon start|stop` are not implemented yet (DECISION.md DEC-017).

mod helper;
mod notify;
mod run;

use std::process::ExitCode;

use clap::{Parser, Subcommand};

pub const DEFAULT_PORT: u16 = 8730;

#[derive(Parser)]
#[command(
    name = "agent-trace",
    version,
    about = "Trace a command and its child processes"
)]
struct Cli {
    #[command(subcommand)]
    command: Command,
}

#[derive(Subcommand)]
enum Command {
    /// Run a command and trace it and its descendants from the first instruction.
    Run {
        /// The command and its arguments.
        #[arg(trailing_var_arg = true, allow_hyphen_values = true, required = true)]
        command: Vec<String>,
    },
    /// Serve the local dashboard on 127.0.0.1.
    Monitor {
        #[arg(long, default_value_t = DEFAULT_PORT)]
        port: u16,
        /// Do not open a browser.
        #[arg(long)]
        no_open: bool,
    },
    /// Stop a session (never signals its processes).
    Stop { session_id: String },
    /// Daemon process management.
    Daemon {
        #[command(subcommand)]
        action: DaemonAction,
    },
    /// Internal: the paused child of `run`.
    #[command(name = "__run-helper", hide = true)]
    RunHelper {
        #[arg(trailing_var_arg = true, allow_hyphen_values = true, required = true)]
        command: Vec<String>,
    },
}

#[derive(Subcommand)]
enum DaemonAction {
    /// Show whether the daemon is running.
    Status,
}

pub fn info(message: &str) {
    eprintln!("agent-trace: {message}");
}

pub fn error(message: &str) {
    eprintln!("agent-trace: error: {message}");
}

fn main() -> ExitCode {
    // `run` exits 125 on its own usage errors (REQ-CLI-3); other commands 2.
    let is_run = std::env::args().nth(1).as_deref() == Some("run");
    let cli = match Cli::try_parse() {
        Ok(cli) => cli,
        Err(e) => {
            let _ = e.print();
            return match e.kind() {
                clap::error::ErrorKind::DisplayHelp | clap::error::ErrorKind::DisplayVersion => {
                    ExitCode::SUCCESS
                }
                _ if is_run => ExitCode::from(125),
                _ => ExitCode::from(2),
            };
        }
    };
    // The helper must not start the async runtime: it only waits and execs.
    if let Command::RunHelper { command } = &cli.command {
        return helper::main(command);
    }
    let runtime = match tokio::runtime::Builder::new_multi_thread()
        .enable_all()
        .build()
    {
        Ok(rt) => rt,
        Err(e) => {
            error(&format!("cannot start the runtime: {e}"));
            return ExitCode::from(1);
        }
    };
    runtime.block_on(async {
        match cli.command {
            Command::Run { command } => run::run(command).await,
            Command::Monitor { port, no_open } => monitor(port, !no_open).await,
            Command::Stop { session_id } => stop(session_id).await,
            Command::Daemon {
                action: DaemonAction::Status,
            } => daemon_status().await,
            Command::RunHelper { .. } => unreachable!("handled above"),
        }
    })
}

async fn connect() -> Result<daemon_client::Client, ()> {
    daemon_client::connect(daemon_client::socket_path())
        .await
        .map_err(|_| {
            error(&daemon_client::describe(
                &tonic::Status::unavailable(""),
                &daemon_client::Subject::None,
            ));
        })
}

async fn monitor(port: u16, open: bool) -> ExitCode {
    let Ok(mut client) = connect().await else {
        return ExitCode::from(1);
    };
    if let Err(status) = client
        .get_daemon_status(daemon_client::v1::GetDaemonStatusRequest {})
        .await
    {
        error(&daemon_client::describe(
            &status,
            &daemon_client::Subject::None,
        ));
        return ExitCode::from(1);
    }
    let listener = match tokio::net::TcpListener::bind(("127.0.0.1", port)).await {
        Ok(l) => l,
        Err(e) => {
            error(&format!("cannot listen on 127.0.0.1:{port}: {e}"));
            return ExitCode::from(1);
        }
    };
    let url = format!("http://127.0.0.1:{port}/");
    info(&format!("dashboard at {url} (Ctrl-C to stop)"));
    if open && webbrowser::open(&url).is_err() {
        info("could not open a browser; open the address above");
    }
    // Desktop notifications for critical alerts of the user's sessions
    // (REQ-ALERT-5).
    tokio::spawn(notify::follow_sessions(client.clone()));
    let state = server::AppState {
        socket: daemon_client::socket_path(),
        port,
    };
    let shutdown = async {
        let _ = tokio::signal::ctrl_c().await;
    };
    match server::serve(listener, state, shutdown).await {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            error(&format!("server failed: {e}"));
            ExitCode::from(1)
        }
    }
}

async fn stop(session_id: String) -> ExitCode {
    let Ok(mut client) = connect().await else {
        return ExitCode::from(1);
    };
    let request = daemon_client::v1::StopSessionRequest {
        session_id: session_id.clone(),
    };
    match client.stop_session(request).await {
        Ok(reply) => {
            let s = reply.into_inner();
            let status = server::convert::status_name(s.status);
            info(&format!("session {} {status}", s.id));
            ExitCode::SUCCESS
        }
        Err(status) => {
            error(&daemon_client::describe(
                &status,
                &daemon_client::Subject::Session(session_id),
            ));
            ExitCode::from(1)
        }
    }
}

async fn daemon_status() -> ExitCode {
    let not_running = || {
        info("daemon is not running");
        ExitCode::from(3)
    };
    let Ok(mut client) = daemon_client::connect(daemon_client::socket_path()).await else {
        return not_running();
    };
    match client
        .get_daemon_status(daemon_client::v1::GetDaemonStatusRequest {})
        .await
    {
        Ok(reply) => {
            let s = reply.into_inner();
            info(&format!(
                "daemon running: version {}, API {}, {} active session(s), tracing {}",
                s.version,
                s.api_version,
                s.active_session_count,
                if s.tracing_available {
                    "available"
                } else {
                    "unavailable"
                }
            ));
            ExitCode::SUCCESS
        }
        Err(status) if daemon_client::error_reason(&status).is_none() => not_running(),
        Err(status) => {
            error(&daemon_client::describe(
                &status,
                &daemon_client::Subject::None,
            ));
            ExitCode::from(1)
        }
    }
}
