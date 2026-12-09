//! `agent-trace __run-helper -- <command>`: the paused child of `run`
//! (monitor.md "run handshake"). It waits for a go byte, then execs the
//! command in place, keeping its PID and start time so the registration in
//! the daemon stays valid. No async runtime runs in this process.

use std::fs::File;
use std::io::{Read, Write};
use std::os::fd::{FromRawFd, OwnedFd, RawFd};
use std::os::unix::process::CommandExt;
use std::process::{Command, ExitCode};

use nix::fcntl::{FcntlArg, FdFlag, fcntl};

pub const FDS_ENV: &str = "AGENT_TRACE_RUN_FDS";
pub const GO: u8 = b'g';

fn parse_fds(value: &str) -> Option<(RawFd, RawFd)> {
    let (go, err) = value.split_once(',')?;
    let go: RawFd = go.parse().ok()?;
    let err: RawFd = err.parse().ok()?;
    (go > 2 && err > 2 && go != err).then_some((go, err))
}

pub fn main(command: &[String]) -> ExitCode {
    let Some((go_fd, err_fd)) = std::env::var(FDS_ENV).ok().as_deref().and_then(parse_fds) else {
        crate::error("__run-helper is internal to 'agent-trace run'");
        return ExitCode::from(125);
    };
    // SAFETY: the two descriptors were created by the parent `agent-trace run`
    // for this process alone and passed through AGENT_TRACE_RUN_FDS; nothing
    // else in this process owns them.
    let (go, err) = unsafe { (OwnedFd::from_raw_fd(go_fd), OwnedFd::from_raw_fd(err_fd)) };
    let mut go = File::from(go);
    let mut byte = [0_u8; 1];
    // A stop byte or a closed pipe: registration failed, do not execute.
    if !matches!(go.read(&mut byte), Ok(1)) || byte[0] != GO {
        return ExitCode::from(125);
    }
    drop(go);
    // Closes on a successful exec, so the parent reads EOF; stays open for the
    // errno if exec fails.
    if fcntl(&err, FcntlArg::F_SETFD(FdFlag::FD_CLOEXEC)).is_err() {
        return ExitCode::from(125);
    }
    let failure = Command::new(&command[0])
        .args(&command[1..])
        .env_remove(FDS_ENV)
        .exec();
    let errno = failure.raw_os_error().unwrap_or(0);
    let _ = File::from(err).write_all(&errno.to_le_bytes());
    if failure.kind() == std::io::ErrorKind::NotFound {
        ExitCode::from(127)
    } else {
        ExitCode::from(126)
    }
}

#[cfg(test)]
mod tests {
    use super::parse_fds;

    #[test]
    fn fds_are_validated() {
        assert_eq!(parse_fds("5,6"), Some((5, 6)));
        assert_eq!(parse_fds("1,6"), None);
        assert_eq!(parse_fds("5,5"), None);
        assert_eq!(parse_fds("x"), None);
    }
}
