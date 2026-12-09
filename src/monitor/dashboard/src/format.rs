//! Display formatting (pure functions, unit tested on the host).

use api_types::EventBody;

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

#[cfg(test)]
mod tests {
    use super::*;
    use api_types::ProcessRef;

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
