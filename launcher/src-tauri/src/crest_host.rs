// SPDX-License-Identifier: GPL-3.0-or-later
//! Crest's own launcher (`Crest-launcher` in the install folder), run without its window (Crest docs/HOSTING.md): `--status`,
//! `--describe-settings` and `--prepare --json`. Each runs with no console window, its stderr discarded (not part of the contract, and a
//! pipe nobody reads could fill), and tied to this launcher's life (proc_tree.rs). `--status` and `--describe-settings` are waited for
//! with a time limit and ended past it. `--prepare` is stopped the way the contract asks: the line `cancel` on its stdin; it is ended
//! outright only if it has not stopped long after that. The pure part is crest.rs.

use serde_json::Value;
use std::io::{Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering::SeqCst};
use std::sync::mpsc;
use std::time::{Duration, Instant};

use crate::crest::{self, HostStatus, PrepareProgress};

/// --status runs fefw_build.py --check with the bundled Python: "a moment", allowed a minute on a slow disk.
const STATUS_LIMIT: Duration = Duration::from_secs(90);
const DESCRIBE_LIMIT: Duration = Duration::from_secs(30);
/// How long prepare gets to stop after `cancel` before it is ended.
const CANCEL_GRACE: Duration = Duration::from_secs(60);

pub fn host_exe(install: &Path) -> PathBuf {
    install.join(crest::HOST_EXE)
}

fn command(install: &Path) -> Command {
    let exe = host_exe(install);
    #[cfg(windows)]
    let mut cmd = {
        use std::os::windows::process::CommandExt;
        let mut c = Command::new(&exe);
        c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
        c
    };
    #[cfg(not(windows))]
    let mut cmd = crate::host::command(&exe);
    cmd.current_dir(install).stderr(Stdio::null());
    cmd
}

/// Runs `cmd` with stdout read whole, ended past `limit`. Gives (exit code, stdout).
fn run_timed(mut cmd: Command, limit: Duration, what: &str) -> Result<(Option<i32>, String), String> {
    let mut child = crate::proc_tree::spawn(cmd.stdin(Stdio::null()).stdout(Stdio::piped())).map_err(|e| format!("Could not start Crest's launcher for {what}: {e}"))?;
    let mut out = child.stdout.take().ok_or("no stdout")?;
    let reader = std::thread::spawn(move || {
        let mut s = String::new();
        let _ = out.read_to_string(&mut s);
        s
    });
    let start = Instant::now();
    let status = loop {
        match child.try_wait().map_err(|e| e.to_string())? {
            Some(s) => break s,
            None if start.elapsed() > limit => {
                let _ = child.kill();
                let _ = child.wait();
                return Err(format!("Crest's launcher did not answer {what} in time."));
            }
            None => std::thread::sleep(Duration::from_millis(50)),
        }
    };
    Ok((status.code(), reader.join().unwrap_or_default()))
}

/// `--status --game=<dump>`: exit 0 (ready) and 3 (not ready) are both answers; anything else is a failure.
pub fn status(install: &Path, dump: &str) -> Result<HostStatus, String> {
    let mut cmd = command(install);
    cmd.arg("--status").arg(format!("--game={dump}"));
    let (code, out) = run_timed(cmd, STATUS_LIMIT, "its status")?;
    match code {
        Some(0) | Some(3) => crest::parse_status(&out),
        c => Err(format!("Crest's launcher could not tell its status (exit {}).", c.map_or("none".to_string(), |c| c.to_string()))),
    }
}

/// `--describe-settings`: the settings document, refused when its format is not one this launcher reads.
pub fn describe(install: &Path) -> Result<Value, String> {
    let mut cmd = command(install);
    cmd.arg("--describe-settings");
    let (code, out) = run_timed(cmd, DESCRIBE_LIMIT, "its settings")?;
    if code != Some(0) {
        return Err("Crest's launcher could not describe its settings.".into());
    }
    let v: Value = serde_json::from_str(out.trim()).map_err(|e| format!("Crest's settings could not be read: {e}"))?;
    if v.get("format").and_then(Value::as_u64) != Some(crest::FORMAT) {
        return Err("Crest's settings are in a newer format. Update this launcher.".into());
    }
    Ok(v)
}

/// `--prepare --json --game=<dump>` to its end. `report` gets every new progress; `cancel` set sends `cancel`. Gives the last progress
/// (done, error or cancelled).
pub fn prepare(install: &Path, dump: &str, cancel: &AtomicBool, report: &mut dyn FnMut(&PrepareProgress)) -> Result<PrepareProgress, String> {
    let mut cmd = command(install);
    cmd.arg("--prepare").arg("--json").arg(format!("--game={dump}"));
    let mut child: Child = crate::proc_tree::spawn(cmd.stdin(Stdio::piped()).stdout(Stdio::piped())).map_err(|e| format!("Could not start Crest's Set up: {e}"))?;
    let mut stdin = child.stdin.take();
    let out = child.stdout.take().ok_or("no stdout")?;
    let (tx, rx) = mpsc::channel();
    std::thread::spawn(move || {
        for line in crate::child_lines::lines(out) {
            if tx.send(line).is_err() {
                break;
            }
        }
    });
    let mut now = PrepareProgress { state: "running".into(), pct: Some(0.0), ..Default::default() };
    let mut asked: Option<Instant> = None;
    loop {
        match rx.recv_timeout(Duration::from_millis(200)) {
            Ok(line) => {
                if let Some(l) = crest::parse_prepare_line(&line) {
                    let next = now.after(&l);
                    if next != now {
                        now = next;
                        report(&now);
                    }
                }
            }
            Err(mpsc::RecvTimeoutError::Disconnected) => break,
            Err(mpsc::RecvTimeoutError::Timeout) => {}
        }
        if cancel.load(SeqCst) && asked.is_none() {
            asked = Some(Instant::now());
            if let Some(mut s) = stdin.take() {
                let _ = s.write_all(b"cancel\n");
                let _ = s.flush();
            }
        }
        if asked.is_some_and(|t| t.elapsed() > CANCEL_GRACE) {
            eprintln!("crest: prepare did not stop after cancel; ending it");
            let _ = child.kill();
            break;
        }
    }
    let code = child.wait().ok().and_then(|s| s.code());
    if now.running() {
        // no done or error line: it ended some other way
        now = if asked.is_some() {
            PrepareProgress { state: "cancelled".into(), ..Default::default() }
        } else {
            PrepareProgress { state: "error".into(), kind: Some("setup".into()), message: format!("Set up stopped without saying why (exit {}). See setup.log in Crest's folder.", code.map_or("none".to_string(), |c| c.to_string())), pct: None }
        };
    }
    Ok(now)
}
