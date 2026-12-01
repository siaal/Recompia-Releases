// SPDX-License-Identifier: GPL-3.0-or-later
//! First-run setup: the build and shader job on a worker thread, its progress and the preflight checks.

use serde::Serialize;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;
use tauri::Emitter;
use tauri::AppHandle;

use crate::states::SetupArg;
use crate::config::{game_dir, load_config};
use crate::guard::{ensure_idle, Need};
use crate::paths::{exe_dir, game_dir_of};
use crate::readiness::setup_started;
use crate::shaders::RunState;
use crate::{gamebuild, play, preflight, setup_run, setuplog, shaders};

/// Shader setup: the running job's progress and its cancel flag.
#[derive(Default)]
pub struct SetupState {
    pub progress: Mutex<shaders::Progress>,
    pub cancel: AtomicBool,
    /// Cancel flag of a running game package unpack.
    pub unpack_cancel: AtomicBool,
}

impl SetupState {
    pub fn running(&self) -> bool {
        self.progress.lock().unwrap().state == RunState::Running
    }
}

#[derive(Serialize)]
pub struct SetupStatus {
    pub progress: shaders::Progress,
    /// setup.json says finished and the cache is there
    pub complete: bool,
    /// an earlier setup started (Set up continues it)
    pub started: bool,
    /// pkp.exe is from an older release whose game code this one changes: Set up rebuilds it
    pub rebuild: bool,
}

#[tauri::command]
pub fn setup_status(app: AppHandle, state: SetupArg) -> SetupStatus {
    let dir = game_dir(&app);
    let progress = state.progress.lock().unwrap().clone();
    let tools_dir = exe_dir().join("tools");
    let options = load_config(&app).build_options();
    let state = if gamebuild::is_package_b(&tools_dir) { gamebuild::built_state(&dir, &tools_dir, options) } else { gamebuild::Built::Current };
    let started = setup_started(&dir);
    SetupStatus {
        progress,
        complete: state == gamebuild::Built::Current && shaders::is_complete(&dir),
        started,
        rebuild: matches!(state, gamebuild::Built::Stale | gamebuild::Built::Relink),
    }
}

/// First-run setup: (a) the pkp.ini paths, (b) in a model (b) release, pkp.exe built from the player's dump
/// (gamebuild.rs), (c) the shader cache in shader_cache/spirv, on a worker thread with "setup-status" events.
#[tauri::command]
pub fn start_setup(app: AppHandle, state: SetupArg, gentle: Option<bool>) -> Result<(), String> {
    ensure_idle(&app, &[Need::Update, Need::Storage])?;
    let cfg = load_config(&app);
    let st = state.inner().clone();
    {
        let mut p = st.progress.lock().unwrap();
        if p.state == RunState::Running {
            return Err("Setup is already running.".into());
        }
        st.cancel.store(false, Ordering::SeqCst);
        *p = setup_run::checking();
    }
    std::thread::spawn(move || {
        let dir = game_dir_of(&cfg);
        let mut emit = |p: shaders::Progress| {
            *st.progress.lock().unwrap() = p.clone();
            let _ = app.emit("setup-status", p);
        };
        let end = setup_run::run(&dir, &cfg, gentle.unwrap_or(cfg.gentle_build), &st.cancel, &mut emit);
        emit(end);
    });
    Ok(())
}

/// The checks shown before Set up starts (preflight.rs). Reads the disk and loads Vulkan, so it runs off the UI thread.
#[tauri::command]
pub async fn preflight(app: AppHandle) -> Result<preflight::Report, String> {
    let cfg = load_config(&app);
    let dir = game_dir_of(&cfg);
    let compact = !cfg.loose_shaders;
    let tools_dir = exe_dir().join("tools");
    tauri::async_runtime::spawn_blocking(move || {
        let build_pending = gamebuild::is_package_b(&tools_dir) && !gamebuild::is_built(&dir, &tools_dir, cfg.build_options());
        let facts = preflight::probe(&dir, &preflight::remaining_of(&dir, build_pending, compact));
        let report = preflight::evaluate(&facts);
        // into the setup log too: a failed setup report then shows what the PC looked like
        let log = setuplog::SetupLog::open(&dir);
        for c in &report.checks {
            log.line(&format!("preflight {:?}: {}: {}", c.level, c.title, c.detail));
        }
        report
    })
    .await
    .map_err(|e| e.to_string())
}

/// Opens setup.log (next to pkp.exe) in the default editor.
#[tauri::command]
pub fn open_setup_log(app: AppHandle) -> Result<(), String> {
    let path = setuplog::path_of(&game_dir(&app));
    if !path.is_file() {
        return Err("There is no setup log yet: it is written when Set up starts.".into());
    }
    play::open_with_shell(&path)
}

#[tauri::command]
pub fn cancel_setup(state: SetupArg) {
    state.cancel.store(true, Ordering::SeqCst);
}
