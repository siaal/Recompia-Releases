// SPDX-License-Identifier: GPL-3.0-or-later
//! The window's game thread, status events and window handling.

use std::path::Path;
use std::process::{Child, Command};
use std::sync::Mutex;
use tauri::{AppHandle, Emitter, Manager};

use crate::config::Config;
use crate::coop_launch::{Group, Launch};
use crate::play_run::Run;
use crate::states::States;

pub use crate::play_run::{GameState, Status, REPORT_FILES};

#[derive(Default)]
pub struct PlayState(pub Mutex<Status>);

fn set_status(app: &AppHandle, s: Status) {
    *app.play().0.lock().unwrap() = s.clone();
    let _ = app.emit("game-status", s);
}

/// The first process owns status and the other co-op windows end with it.
pub fn start(app: &AppHandle, dir: &Path, cfg: &Config, without_mods: bool, coop: Option<Group>) -> Result<(), String> {
    if app.play().0.lock().unwrap().state == GameState::Running {
        return Err("The game is already running.".into());
    }
    let run = Run::new(dir, cfg, without_mods)?;
    set_status(app, run.initial_status());
    let app = app.clone();
    let dir = dir.to_path_buf();
    let minimize = cfg.minimize_on_play;
    std::thread::spawn(move || {
        let result = run.run(
            coop.as_ref().map(|g| &g.first),
            |status| set_status(&app, status),
            |command| start_other_windows(coop.as_ref(), command),
            || {
                if minimize {
                    if let Some(w) = app.get_webview_window("main") {
                        let _ = w.minimize();
                    }
                }
                let online = crate::online::Watch::start(&app, &dir);
                move || online.finish()
            },
        );
        match result {
            Ok(status) => {
                set_status(&app, status);
                if minimize {
                    if let Some(w) = app.get_webview_window("main") {
                        let _ = w.unminimize();
                        let _ = w.set_focus();
                    }
                }
            }
            Err(message) => set_status(&app, Status { state: GameState::Exited, crashed: true, message, ..Default::default() }),
        }
    });
    Ok(())
}

fn start_other_windows(coop: Option<&Group>, command: &dyn Fn(&Launch) -> Command) -> (Vec<Child>, String) {
    let mut children = Vec::new();
    let mut notes = String::new();
    for (i, window) in coop.into_iter().flat_map(|group| &group.others).enumerate() {
        match command(window).spawn() {
            Ok(child) => children.push(child),
            Err(e) => notes.push_str(&format!(" Window {} did not start: {}.", i + 2, e)),
        }
    }
    (children, notes)
}

pub fn open_with_shell(path: &Path) -> Result<(), String> {
    // explorer (Linux: xdg-open) opens a file in its default app and a folder in a window
    crate::host::open(path.as_os_str())
}

/// Opens an http(s) link in the default browser.
///
/// Windows: not through explorer.exe as open_with_shell does. explorer splits its argument at `=` and `,`, so a link with a
/// query string (the sign-in link: `...?port=..&state=..`) is not taken as a link at all and the Documents folder opens
/// instead. The URL protocol handler takes the link whole, with no shell in between.
pub fn open_url(url: &str) -> Result<(), String> {
    if cfg!(windows) {
        let mut child = crate::host::command("rundll32.exe")
            .arg("url.dll,FileProtocolHandler")
            .arg(url)
            .spawn()
            .map_err(|e| format!("Could not open {url}: {e}"))?;
        std::thread::spawn(move || child.wait());
        return Ok(());
    }
    crate::host::open(std::ffi::OsStr::new(url))
}
