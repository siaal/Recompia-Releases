// SPDX-License-Identifier: GPL-3.0-or-later
//! Where the window opens and where it was left.

use tauri::{Manager, WindowEvent};

use crate::config::{load_config, save_config, WindowPlace};
use crate::states::States;

/// A handheld's logical screen is smaller than the default window: there the window starts maximized, which also keeps it clear of the
/// taskbar. On a larger screen the window opens where the player left it (`saved`), else at the default size from tauri.conf.json.
pub fn fit_window(window: &tauri::WebviewWindow, saved: Option<WindowPlace>) -> tauri::Result<()> {
    let Some(monitor) = window.current_monitor()? else { return Ok(()) };
    let scale = monitor.scale_factor();
    let screen = monitor.size().to_logical::<f64>(scale);
    if screen.width <= 1400.0 || screen.height < 800.0 {
        return window.maximize();
    }
    // the size the player left it at, if it still fits this screen (another monitor may be gone since)
    if let Some(p) = saved.filter(|p| p.width >= 900.0 && p.height >= 440.0 && p.width <= screen.width && p.height <= screen.height) {
        window.set_size(tauri::Size::Logical(tauri::LogicalSize::new(p.width, p.height)))?;
        // placed only where a monitor still is; Wayland ignores the position and the compositor places it
        let on_screen = window.available_monitors()?.iter().any(|m| {
            let (o, sz) = (m.position().to_logical::<f64>(m.scale_factor()), m.size().to_logical::<f64>(m.scale_factor()));
            p.x + 40.0 >= o.x && p.y + 20.0 >= o.y && p.x + 40.0 <= o.x + sz.width && p.y + 20.0 <= o.y + sz.height
        });
        if on_screen {
            window.set_position(tauri::Position::Logical(tauri::LogicalPosition::new(p.x, p.y)))?;
        }
    }
    Ok(())
}

/// The window's size and place as it closes, for the next start (fit_window). A maximized window keeps what was saved before.
pub fn place_of(window: &tauri::Window) -> Option<WindowPlace> {
    if window.is_maximized().unwrap_or(true) || window.is_minimized().unwrap_or(true) {
        return None;
    }
    let scale = window.scale_factor().ok()?;
    let size = window.inner_size().ok()?.to_logical::<f64>(scale);
    let pos = window.outer_position().ok()?.to_logical::<f64>(scale);
    // a closing window can report a degenerate size: never let it replace a good saved place
    (size.width >= 900.0 && size.height >= 440.0).then_some(WindowPlace { x: pos.x, y: pos.y, width: size.width, height: size.height })
}

/// A game the launcher started (play.rs, zonith_cmds.rs, crest_cmds.rs) is up: the window gets out of its way when the player asked
/// for that (launcher.json minimize_on_play, passed as `on`). `restore_after_play` brings it back when the game ends.
pub fn minimize_for_play(app: &tauri::AppHandle, on: bool) {
    if let Some(w) = app.get_webview_window("main").filter(|_| on) {
        let _ = w.minimize();
    }
}

/// The game ended: the window minimised for it comes back, in front.
pub fn restore_after_play(app: &tauri::AppHandle, on: bool) {
    if let Some(w) = app.get_webview_window("main").filter(|_| on) {
        let _ = w.unminimize();
        let _ = w.set_focus();
    }
}

/// Close handling: an update that is moving files keeps the window open; otherwise the window's place is saved for the next start.
pub fn on_event(window: &tauri::Window, event: &WindowEvent) {
    if let tauri::WindowEvent::CloseRequested { api, .. } = event {
        if window.updates().applying() {
            api.prevent_close();
            return;
        }
        if let Some(place) = place_of(window) {
            let app = window.app_handle();
            let mut cfg = load_config(app);
            if cfg.window != Some(place) {
                cfg.window = Some(place);
                let _ = save_config(app.clone(), cfg);
            }
        }
        // If a local world server is running, stop it gracefully (so it saves the world) before closing the window.
        let ws = window.world_server().inner().clone();
        if crate::world_server::is_running(&ws) {
            api.prevent_close();
            let win = window.clone();
            std::thread::spawn(move || {
                let _ = crate::world_server::stop_server(&ws);
                let _ = win.destroy();
            });
        }
    }
}
