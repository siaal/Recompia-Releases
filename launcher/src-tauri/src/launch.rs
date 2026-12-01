// SPDX-License-Identifier: GPL-3.0-or-later
//! Play and the game's state.

use serde::Serialize;
use tauri::{AppHandle, Emitter};

use crate::states::{PlayArg, States};
use crate::config::load_config;
use crate::guard::{ensure_idle, Need};
use crate::paths::game_dir_of;
use crate::{play, play_run};

/// `without_mods`: this one start runs without mods (the runtime's [mods] off, passed in the game's environment only).
#[tauri::command]
pub fn play(app: AppHandle, without_mods: Option<bool>) -> Result<(), String> {
    // an update may be preparing: Play waits only for its swap, and holds it off until this game has started (play::start)
    let updates = app.updates();
    let _swap = updates.hold_swap();
    let (dir, cfg) = prepare(&app)?;
    play_run::prepare_singleplayer(&dir)?;
    play::start(&app, &dir, &cfg, without_mods.unwrap_or(false), None)
}

/// A one-off message for the player's toast (store.js `launcher-notice`).
#[derive(Serialize, Clone)]
struct Notice {
    message: String,
}

/// What every start needs before the game runs (singleplayer Play, co-op Play): nothing busy, setup finished, the game's paths in
/// pkp.ini. The caller holds `hold_swap` (see `play`) until its game has started. Returns the game folder and the launcher's config.
pub fn prepare(app: &AppHandle) -> Result<(std::path::PathBuf, crate::config::Config), String> {
    ensure_idle(app, &[Need::Swap, Need::Storage])?;
    let cfg = load_config(app);
    let dir = game_dir_of(&cfg);
    play_run::prepare(&dir, &cfg, |message| {
        let _ = app.emit("launcher-notice", Notice { message });
    })?;
    Ok((dir, cfg))
}

#[tauri::command]
pub fn game_status(state: PlayArg) -> play::Status {
    state.0.lock().unwrap().clone()
}
