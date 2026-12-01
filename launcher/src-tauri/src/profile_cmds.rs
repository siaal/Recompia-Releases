// SPDX-License-Identifier: GPL-3.0-or-later
//! Profile commands (profiles.rs holds the logic, play_time.rs the play time).

use std::collections::HashMap;
use std::path::PathBuf;
use tauri::AppHandle;

use crate::config::{self, game_dir, load_config};
use crate::guard::{ensure_idle, Need};
use crate::{play_time, profile_store, profiles};

/// The profiles (names and ids) and which one plays.
#[tauri::command]
pub fn profiles_list(app: AppHandle) -> profiles::Store {
    profiles::load(&game_dir(&app))
}

/// Seconds played by each profile, by id, as the game counts them; a profile without a time yet is left out.
#[tauri::command]
pub fn profiles_play_time(app: AppHandle) -> HashMap<String, u64> {
    play_time::of_profiles(&game_dir(&app))
}

/// A running game holds the save of the profile pkp.ini names (the command line says the same, cli.rs).
pub const PROFILE_GAME_RUNNING: &str = "The game is running. Close it first, then change profiles.";

/// A change of profiles rewrites pkp.ini, the profile's files and the mods' plan: nothing that reads or writes the game folder may run.
pub fn profiles_guard(app: &AppHandle) -> Result<PathBuf, String> {
    ensure_idle(app, &[
        Need::Game(PROFILE_GAME_RUNNING),
        Need::Setup("Setup is running. Wait for it to finish, then change your mods."),
        Need::Update,
        Need::Storage,
        Need::Dlss,
    ])?;
    Ok(game_dir(app))
}

#[tauri::command]
pub fn profile_add(app: AppHandle, name: String) -> Result<profiles::Store, String> {
    let dir = profiles_guard(&app)?;
    // the player who is active now decides what the new one starts with (config.rs new_player_part: the theme)
    let current = load_config(&app);
    let s = profiles::add(&dir, &name)?;
    if let Some(new) = s.profiles.last() {
        profile_store::set_launcher(&dir, &new.id, config::new_player_part(&current))?;
    }
    Ok(s)
}

#[tauri::command]
pub fn profile_rename(app: AppHandle, id: String, name: String) -> Result<profiles::Store, String> {
    let dir = profiles_guard(&app)?;
    let s = profiles::rename(&dir, &id, &name)?;
    profiles::apply_active(&dir)?;
    Ok(s)
}

#[tauri::command]
pub fn profile_remove(app: AppHandle, id: String) -> Result<profiles::Store, String> {
    let dir = profiles_guard(&app)?;
    let profiles = profiles::remove(&dir, &id)?;
    crate::cloud_signin::profile_switched();
    crate::mods::refresh_plan(&dir)?;
    Ok(profiles)
}

#[tauri::command]
pub fn profile_select(app: AppHandle, id: String) -> Result<profiles::Store, String> {
    let dir = profiles_guard(&app)?;
    let profiles = profiles::select(&dir, &id)?;
    crate::cloud_signin::profile_switched();
    crate::mods::refresh_plan(&dir)?;
    Ok(profiles)
}
