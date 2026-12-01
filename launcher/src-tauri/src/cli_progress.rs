// SPDX-License-Identifier: GPL-3.0-or-later
//! Weighted Set up progress and the stdout heartbeat for long-running tools.

use std::io::{self, Write};
use std::sync::{mpsc, Mutex};
use std::time::{Duration, Instant};

const HEARTBEAT: Duration = Duration::from_secs(3 * 60);

// Native Set up includes link data in extraction and translation. Windows can also top up an existing cache.
const WEIGHTS: &[(&str, u8)] = &[
    ("import", 10), ("dlc", 3), ("check", 2), ("tools", 9), ("verify", 2), ("lift", 13),
    ("compile", 23), ("link", 3), ("extract", 8), ("recheck", 4), ("translate", 18), ("linkdata", 2), ("warmup", 2),
];

fn percent(phase: &str, done: u64, total: u64) -> Option<u8> {
    let fraction = if total == 0 { 0.0 } else { done.min(total) as f64 / total as f64 };
    if phase == "profile" {
        // The optimized build reports three PGO steps interleaved with the ordinary build phases.
        let start = percent("lift", 0, 0).unwrap();
        let end = percent("link", 1, 1).unwrap();
        return Some(start + (f64::from(end - start) * fraction).round() as u8);
    }
    let phase = if phase == "finish" { "link" } else { phase };
    let mut start = 0;
    for &(name, weight) in WEIGHTS {
        if name == phase {
            return Some(start + (f64::from(weight) * fraction).round() as u8);
        }
        start += weight;
    }
    None
}

/// A message as one line: RecompLauncher shows the step's last lines, and a progress line ends at its newline.
pub fn one_line(text: &str) -> String {
    text.lines().map(str::trim).filter(|line| !line.is_empty()).collect::<Vec<_>>().join(" ")
}

/// One line in RecompLauncher's setup step format: `progress <0..1> <text>` (its docs/DEVELOPERS.md, `prepare`).
pub fn print(percent: u8, message: &str) {
    let mut out = io::stdout().lock();
    let _ = writeln!(out, "progress {:.2} {}", f64::from(percent) / 100.0, message);
    let _ = out.flush();
}

struct Line {
    percent: u8,
    message: String,
    printed: Instant,
}

/// The progress lines of one `--set-up`: printed when the overall percentage moves or the message changes.
pub struct Output(Mutex<Line>);

impl Output {
    /// Runs `work` and repeats the last line every few minutes while it is quiet: a long compile prints nothing, and RecompLauncher
    /// stops a step that has printed nothing for an hour.
    pub fn with_heartbeat<T>(work: impl FnOnce(&Self) -> T) -> T {
        let message = "Checking setup options...".to_string();
        print(0, &message);
        let output = Self(Mutex::new(Line { percent: 0, message, printed: Instant::now() }));
        let (stop, keep_alive) = mpsc::channel::<()>();
        std::thread::scope(|scope| {
            let output = &output;
            scope.spawn(move || {
                let mut next = HEARTBEAT;
                while let Err(mpsc::RecvTimeoutError::Timeout) = keep_alive.recv_timeout(next) {
                    let mut line = output.0.lock().unwrap();
                    let elapsed = line.printed.elapsed();
                    if elapsed >= HEARTBEAT {
                        print(line.percent, &line.message);
                        line.printed = Instant::now();
                    }
                    next = HEARTBEAT.saturating_sub(line.printed.elapsed());
                }
            });
            let result = work(output);
            drop(stop);
            result
        })
    }

    /// A step of Set up (its phase, done of total, message), as the overall percentage of WEIGHTS; it never goes back.
    pub fn report(&self, phase: &str, done: u64, total: u64, message: &str) {
        let mut line = self.0.lock().unwrap();
        let next = percent(phase, done, total).unwrap_or(line.percent).max(line.percent);
        let message = one_line(message);
        let message = if message.is_empty() { &line.message } else { &message };
        if next > line.percent || message != &line.message {
            print(next, message);
            *line = Line { percent: next, message: message.to_string(), printed: Instant::now() };
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn setup_phases_span_the_weight_table_and_reserve_completion() {
        let mut last = 0;
        for &(name, _) in WEIGHTS {
            assert_eq!(percent(name, 0, 0), Some(last));
            last = percent(name, 10, 10).unwrap();
        }
        assert_eq!(last, 99);
        assert_eq!(percent("translate", 1, 2), Some(86));
        assert_eq!(percent("linkdata", 10, 1), Some(97));
        assert_eq!(percent("profile", 3, 3), percent("link", 1, 1));
        assert_eq!(percent("finish", 1, 1), percent("link", 1, 1));
        assert_eq!(percent("unknown", 1, 1), None);
    }
}
