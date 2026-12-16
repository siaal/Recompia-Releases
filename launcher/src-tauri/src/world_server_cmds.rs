// SPDX-License-Identifier: GPL-3.0-or-later
//! Thin Tauri commands for the World Server (co-op v3) screens.

use tauri::AppHandle;

use crate::config::game_dir;
use crate::states::WorldServerArg;
use crate::world_server::{self, ServerStatus, StartOptions, WorldBackup, WorldFolder};

#[tauri::command]
pub fn world_server_status(state: WorldServerArg, tail_lines: Option<usize>) -> ServerStatus {
    world_server::status(&state, tail_lines)
}

#[tauri::command]
pub fn world_server_worlds(app: AppHandle) -> Vec<WorldFolder> {
    world_server::list_worlds(&game_dir(&app))
}

#[tauri::command]
pub fn world_server_create_from_save(app: AppHandle, name: String, source_dir: Option<String>) -> Result<WorldFolder, String> {
    world_server::create_world_from_save(&game_dir(&app), &name, source_dir.as_deref())
}

#[tauri::command]
pub fn world_server_has_starter(app: AppHandle) -> bool {
    world_server::has_starter_world(&game_dir(&app))
}

#[tauri::command]
pub fn world_server_create_new(app: AppHandle, name: String) -> Result<WorldFolder, String> {
    world_server::create_new_world(&game_dir(&app), &name)
}

#[tauri::command]
pub fn world_server_init_world(app: AppHandle, state: WorldServerArg, world_dir: String) -> Result<(), String> {
    world_server::init_new_world(&state, &game_dir(&app), &world_dir)
}

#[tauri::command]
pub fn world_server_start(app: AppHandle, state: WorldServerArg, opts: StartOptions) -> Result<ServerStatus, String> {
    world_server::start_server(&state, &game_dir(&app), &opts)
}

#[tauri::command]
pub async fn world_server_stop(state: WorldServerArg<'_>) -> Result<ServerStatus, String> {
    let st = state.inner().clone();
    tauri::async_runtime::spawn_blocking(move || world_server::stop_server(&st))
        .await
        .map_err(|e| format!("Stop task failed: {e}"))?
}

#[tauri::command]
pub fn world_server_send(state: WorldServerArg, command: String) -> Result<(), String> {
    world_server::send_command(&state, &command)
}

#[tauri::command]
pub fn world_server_join(
    app: AppHandle,
    address: String,
    port: u16,
    password: String,
    relay: Option<String>,
    server_id: Option<String>,
) -> Result<(), String> {
    world_server::join_server(&game_dir(&app), &address, port, &password, relay.as_deref(), server_id.as_deref())
}

#[tauri::command]
pub fn world_server_open_dir(app: AppHandle, path: Option<String>) -> Result<(), String> {
    world_server::open_world_dir(&game_dir(&app), path.as_deref())
}

#[tauri::command]
pub fn world_server_backups(world_dir: String) -> Vec<WorldBackup> {
    world_server::list_backups(&world_dir)
}

#[tauri::command]
pub fn world_server_backup_now(state: WorldServerArg, world_dir: String) -> Result<WorldBackup, String> {
    world_server::backup_world_now(&state, &world_dir)
}
