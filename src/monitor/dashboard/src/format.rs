//! Display formatting (pure functions, unit tested on the host).

use api_types::{AlertEvidence, EventBody, IoCounters, Observed};

/// Civil date from days since 1970-01-01 (proleptic Gregorian).
fn civil(days: i64) -> (i64, u32, u32) {
    let z = days + 719_468;
    let era = z.div_euclid(146_097);
    let doe = z.rem_euclid(146_097);
    let yoe = (doe - doe / 1460 + doe / 36_524 - doe / 146_096) / 365;
    let doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    let mp = (5 * doy + 2) / 153;
    let d = (doy - (153 * mp + 2) / 5 + 1) as u32;
    let m = if mp < 10 { mp + 3 } else { mp - 9 } as u32;
    (yoe + era * 400 + i64::from(m <= 2), m, d)
}

/// Local wall time parts; tz_offset_min is JavaScript's getTimezoneOffset()
/// (minutes to add to local time to get UTC).
fn parts(unix_ns: i64, tz_offset_min: i64) -> (i64, u32, u32, i64, i64, i64, i64) {
    let local_ms = unix_ns.div_euclid(1_000_000) - tz_offset_min * 60_000;
    let days = local_ms.div_euclid(86_400_000);
    let ms_of_day = local_ms.rem_euclid(86_400_000);
    let (y, m, d) = civil(days);
    (
        y,
        m,
        d,
        ms_of_day / 3_600_000,
        ms_of_day / 60_000 % 60,
        ms_of_day / 1000 % 60,
        ms_of_day % 1000,
    )
}

pub fn date_time(unix_ns: i64, tz_offset_min: i64) -> String {
    let (y, mo, d, h, mi, s, _) = parts(unix_ns, tz_offset_min);
    format!("{y:04}-{mo:02}-{d:02} {h:02}:{mi:02}:{s:02}")
}

pub fn time(unix_ns: i64, tz_offset_min: i64) -> String {
    let (_, _, _, h, mi, s, ms) = parts(unix_ns, tz_offset_min);
    format!("{h:02}:{mi:02}:{s:02}.{ms:03}")
}

/// Quotes an argument for display when it needs it.
fn quote(arg: &str) -> String {
    let plain = !arg.is_empty()
        && arg
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b"@%+=:,./-_*".contains(&b));
    if plain {
        arg.to_string()
    } else {
        format!("'{}'", arg.replace('\'', "'\\''"))
    }
}

/// Event kind label and details text.
pub fn describe(body: &EventBody) -> (&'static str, String) {
    match body {
        EventBody::ProcessCreated {
            parent,
            existing_at_attach,
        } => (
            "process created",
            format!(
                "parent PID {}{}",
                parent.pid,
                if *existing_at_attach {
                    " (snapshot at attach)"
                } else {
                    ""
                }
            ),
        ),
        EventBody::ProcessExec {
            path,
            argv,
            cwd,
            path_truncated,
            argv_truncated,
            ..
        } => {
            let args: Vec<String> = argv.iter().map(|a| quote(a)).collect();
            let mut text = format!(
                "{path}{}  $ {}",
                if *path_truncated { "…" } else { "" },
                args.join(" ")
            );
            if *argv_truncated {
                text.push_str(" …");
            }
            if !cwd.is_empty() {
                text.push_str(&format!("  (cwd {cwd})"));
            }
            ("exec", text)
        }
        EventBody::ProcessExit { exit_code, signal } => (
            "exit",
            match (exit_code, signal) {
                (Some(c), _) => format!("exit code {c}"),
                (None, Some(s)) => format!("killed by signal {s}"),
                _ => String::new(),
            },
        ),
        EventBody::FileOpen {
            path,
            access,
            result,
            fd,
            path_truncated,
            path_best_effort,
            ..
        } => {
            let mut text = format!(
                "{}{}",
                change_path(path),
                if *path_truncated { "…" } else { "" }
            );
            if *result == 0 {
                text.push_str(&format!("  ({}, fd {fd})", access_label(access)));
            } else {
                text.push_str(&format!("  failed: {}", errno_name(-*result)));
                if *path_best_effort {
                    text.push_str(" (path from the call's argument)");
                }
            }
            ("file open", text)
        }
        EventBody::FileClose { path, fd } => ("file close", format!("{path}  (fd {fd})")),
        EventBody::FileIo {
            path,
            fd,
            read,
            write,
            final_,
        } => (
            if *final_ {
                "file I/O total"
            } else {
                "file I/O"
            },
            format!(
                "{path}  (fd {fd})  read: {}  write: {}",
                counters(read),
                counters(write)
            ),
        ),
        EventBody::FileChange {
            op,
            path,
            new_path,
            result,
            ..
        } => ("file change", change_text(op, path, new_path, *result)),
        EventBody::Loss { dropped } => (
            "loss",
            format!("{dropped} events lost (session incomplete)"),
        ),
        EventBody::Other => (
            "other",
            "event type not known to this dashboard".to_string(),
        ),
    }
}

/// A file path that is not absolute was recorded without the directory it
/// was relative to: it is shown as such rather than joined with a guess.
fn change_path(path: &str) -> String {
    if path.starts_with('/') {
        path.to_string()
    } else {
        format!("{path} (relative path only; base directory unknown)")
    }
}

pub fn change_text(op: &str, path: &str, new_path: &str, result: i32) -> String {
    let mut text = if new_path.is_empty() {
        format!("{op} {}", change_path(path))
    } else {
        format!("{op} {} → {}", change_path(path), change_path(new_path))
    };
    if result != 0 {
        text.push_str(&format!("  failed: {}", errno_name(-result)));
    }
    text
}

fn access_label(access: &str) -> &'static str {
    match access {
        "read" => "opened for reading",
        "write" => "opened for writing",
        "read_write" => "opened for reading and writing",
        _ => "opened",
    }
}

fn errno_name(errno: i32) -> String {
    match errno {
        1 => "EPERM (operation not permitted)".into(),
        30 => "EROFS (read-only file system)".into(),
        36 => "ENAMETOOLONG (name too long)".into(),
        40 => "ELOOP (too many symbolic links)".into(),
        2 => "ENOENT (no such file)".into(),
        13 => "EACCES (permission denied)".into(),
        17 => "EEXIST (already exists)".into(),
        20 => "ENOTDIR (not a directory)".into(),
        21 => "EISDIR (is a directory)".into(),
        n => format!("error {n}"),
    }
}

fn bytes(n: u64) -> String {
    if n == 1 {
        "1 byte".into()
    } else {
        format!("{n} bytes")
    }
}

fn counters(c: &IoCounters) -> String {
    if c.calls == 0 {
        return "none".into();
    }
    let mut text = format!(
        "{} calls, {} of {} requested",
        c.calls,
        bytes(c.actual_bytes),
        c.requested_bytes
    );
    if c.errors > 0 {
        text.push_str(&format!(", {} errors", c.errors));
    }
    text
}

/// What was observed on the handle, in words.
pub fn observed(e: &AlertEvidence) -> String {
    match e.observed {
        Observed::Read => format!(
            "Read {} from the file in {} read calls (totals for this open handle).",
            bytes(e.read.actual_bytes),
            e.read.calls
        ),
        Observed::OpenedNotRead => {
            "Opened, then closed without any read returning data.".to_string()
        }
        Observed::OpenNoReadYet => "Still open; no read has returned data so far.".to_string(),
        Observed::NotApplicable => String::new(),
    }
}

/// "the program /usr/bin/cat (PID 42) ran: cat .env"
pub fn program(e: &AlertEvidence) -> String {
    let exe = if e.executable.is_empty() {
        "an unknown program".to_string()
    } else {
        e.executable.clone()
    };
    let mut text = format!("{exe} (PID {})", e.process.pid);
    if !e.argv.is_empty() {
        let args: Vec<String> = e.argv.iter().map(|a| quote(a)).collect();
        text.push_str(&format!("  $ {}", args.join(" ")));
    }
    text
}

#[cfg(test)]
mod tests {
    use super::*;
    use api_types::ProcessRef;

    #[test]
    fn change_paths_are_absolute_or_marked_relative() {
        assert_eq!(
            change_text("unlink", "/tmp/a/target.txt", "", 0),
            "unlink /tmp/a/target.txt"
        );
        assert_eq!(
            change_text("unlink", "target.txt", "", -2),
            "unlink target.txt (relative path only; base directory unknown)  failed: ENOENT (no such file)"
        );
        assert_eq!(
            change_text("rename", "/tmp/a", "b", 0),
            "rename /tmp/a → b (relative path only; base directory unknown)"
        );
    }

    #[test]
    fn failed_opens_show_the_reason_and_unknown_base() {
        let open = |path: &str, result: i32| EventBody::FileOpen {
            path: path.into(),
            flags: 0,
            access: "read".into(),
            result,
            fd: -1,
            path_truncated: false,
            path_best_effort: true,
        };
        let (_, a) = describe(&open("/srv/a/missing.txt", -2));
        assert_eq!(
            a,
            "/srv/a/missing.txt  failed: ENOENT (no such file) (path from the call's argument)"
        );
        let (_, b) = describe(&open("locked.txt", -13));
        assert_eq!(
            b,
            "locked.txt (relative path only; base directory unknown)  failed: EACCES (permission denied) (path from the call's argument)"
        );
    }

    #[test]
    fn formats_times() {
        // 2026-12-09 07:30:05.123 UTC
        let ns = 1_796_801_405_123_000_000;
        assert_eq!(date_time(ns, 0), "2026-12-09 07:30:05");
        assert_eq!(time(ns, -540), "16:30:05.123"); // KST = UTC+9
        assert_eq!(date_time(0, 0), "1970-01-01 00:00:00");
    }

    #[test]
    fn describes_events() {
        let exec = EventBody::ProcessExec {
            path: "/bin/sh".into(),
            argv: vec!["sh".into(), "-c".into(), "true --token=***".into()],
            cwd: "/home/demo".into(),
            existing_at_attach: false,
            path_truncated: false,
            argv_truncated: false,
        };
        assert_eq!(
            describe(&exec).1,
            "/bin/sh  $ sh -c 'true --token=***'  (cwd /home/demo)"
        );
        let created = EventBody::ProcessCreated {
            parent: ProcessRef {
                pid: 7,
                start_time_ticks: 1,
            },
            existing_at_attach: false,
        };
        assert_eq!(describe(&created).1, "parent PID 7");
        let open = EventBody::FileOpen {
            path: "/srv/.env".into(),
            flags: 0,
            access: "read".into(),
            result: 0,
            fd: 3,
            path_truncated: false,
            path_best_effort: false,
        };
        assert_eq!(describe(&open).1, "/srv/.env  (opened for reading, fd 3)");
        let failed = EventBody::FileOpen {
            path: "/home/demo/x/.env".into(),
            flags: 0,
            access: "read".into(),
            result: -2,
            fd: -1,
            path_truncated: false,
            path_best_effort: true,
        };
        assert_eq!(
            describe(&failed).1,
            "/home/demo/x/.env  failed: ENOENT (no such file) (path from the call's argument)"
        );
        let io = EventBody::FileIo {
            path: "/srv/.env".into(),
            fd: 3,
            read: IoCounters {
                calls: 2,
                requested_bytes: 262_144,
                actual_bytes: 41,
                errors: 0,
            },
            write: IoCounters::default(),
            final_: true,
        };
        assert_eq!(
            describe(&io),
            (
                "file I/O total",
                "/srv/.env  (fd 3)  read: 2 calls, 41 bytes of 262144 requested  write: none"
                    .to_string()
            )
        );
        assert_eq!(
            describe(&EventBody::ProcessExit {
                exit_code: None,
                signal: Some(9)
            })
            .1,
            "killed by signal 9"
        );
    }
}
