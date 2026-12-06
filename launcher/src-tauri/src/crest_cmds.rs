// SPDX-License-Identifier: GPL-3.0-or-later
//! Crest's commands. The launcher installs and updates Crest's release package (gh_product_job.rs, placed by crest::install_over),
//! sets the game up from the player's files through the package's own launcher (crest_host.rs `--prepare`), keeps its answer to
//! `--status`, edits the keys of Crest.ini and controls.ini that `--describe-settings` offers, and starts Crest.exe itself. Crest's own
//! launcher window is never opened. The pure part is crest.rs.
//!
//! One job at a time (the product's claim): a download or a Set up. `--status` is asked when the page asks for it (`check`: the page
//! opened) and after a download, a Set up, a change of the game files or a game that asked for Set up again; in between its last answer
//! is kept. Events: `crest-progress` (gh_product::Progress) while a download runs, `crest-prepare` (crest::PrepareProgress) while Set
//! up runs, `crest-game` { state: running | exited, code, message, setup } for the game.

use serde::Serialize;
use serde_json::Value;
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, Ordering::SeqCst};
use std::sync::Mutex;
use tauri::{AppHandle, Emitter};

use crate::config::{load_config, store_config};
use crate::crest::{self, Current, HostStatus, PrepareProgress};
use crate::crest_host;
use crate::gh_product::{self, Latest, Progress, ReleaseRow};
use crate::gh_product_job::GhProduct;
use crate::states::States;

static CREST: GhProduct = GhProduct::new("crest", "Crest", crest::RELEASES_URL);

/// The last --status answer and what it was asked for (the release and the game files): another release or dump asks again.
struct Asked {
    tag: String,
    dump: String,
    answer: Result<HostStatus, String>,
}

static STATUS: Mutex<Option<Asked>> = Mutex::new(None);
static PREPARE: Mutex<Option<PrepareProgress>> = Mutex::new(None);
/// --describe-settings of the installed release (by tag)
static DESCRIPTION: Mutex<Option<(String, Value)>> = Mutex::new(None);
static GAME: AtomicBool = AtomicBool::new(false);

fn lock<T>(m: &Mutex<T>) -> std::sync::MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

/// A Crest download or Set up runs (the launcher's own update waits for it).
pub fn job_running() -> bool {
    CREST.running()
}

fn forget_status() {
    *lock(&STATUS) = None;
}

#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Installed {
    pub tag: String,
    pub path: String,
}

#[derive(Serialize)]
pub struct CrestStatus {
    pub supported: bool,
    pub releases: Vec<ReleaseRow>,
    pub latest: Option<Latest>,
    pub release_error: Option<String>,
    pub installed: Option<Installed>,
    pub update: bool,
    /// the game files chosen (launcher.json crest.dump), "" for none
    pub dump: String,
    /// --status, once asked; host_error when it could not be asked
    pub host: Option<HostStatus>,
    pub host_error: Option<String>,
    pub job: Option<Progress>,
    pub prepare: Option<PrepareProgress>,
    pub running: bool,
}

fn installed() -> Option<(Current, PathBuf)> {
    let dir = CREST.dir().ok()?;
    crest::read_current(&dir).map(|c| (c, dir.join(crest::INSTALL_DIR)))
}

fn version(app: &AppHandle) -> String {
    app.package_info().version.to_string()
}

fn latest_of(list: &[gh_product::GhRelease]) -> Option<Latest> {
    gh_product::latest(list, crest::ASSET_SUFFIX, "Crest", crest::hosts)
}

/// --status for the install and the dump, asked again when `check` or when what it was asked for changed. Never while a job runs or
/// the game plays (Set up and the game write what it reads); the last answer stands then.
fn host_status(install: &Path, tag: &str, dump: &str, check: bool) -> Option<Result<HostStatus, String>> {
    let mut asked = lock(&STATUS);
    let same = asked.as_ref().is_some_and(|a| a.tag == tag && a.dump == dump);
    if dump.is_empty() || ((same && !check) || CREST.running() || GAME.load(SeqCst)) {
        return asked.as_ref().filter(|_| same && !dump.is_empty()).map(|a| a.answer.clone());
    }
    let answer = crest_host::status(install, dump);
    if let Err(e) = &answer {
        eprintln!("crest: --status: {e}");
    }
    *asked = Some(Asked { tag: tag.into(), dump: dump.into(), answer: answer.clone() });
    Some(answer)
}


fn status(app: &AppHandle, refresh: bool, check: bool) -> CrestStatus {
    let (list, release_error) = if crest::SUPPORTED { CREST.releases(&version(app), refresh) } else { (Vec::new(), None) };
    let latest = latest_of(&list);
    let dump = load_config(app).crest.dump;
    let inst = installed();
    let host = inst.as_ref().and_then(|(c, dir)| host_status(dir, &c.tag, &dump, check));
    let update = match (&inst, &latest) {
        (Some((c, _)), Some(l)) => crate::releases::is_newer(&l.tag, &c.tag),
        _ => false,
    };
    CrestStatus {
        supported: crest::SUPPORTED,
        releases: gh_product::rows(&list, "Crest"),
        latest,
        release_error,
        installed: inst.map(|(c, d)| Installed { tag: c.tag, path: crate::dump::fwd(&d) }),
        update,
        dump,
        host_error: host.as_ref().and_then(|h| h.as_ref().err().cloned()),
        host: host.and_then(Result::ok),
        job: CREST.job(),
        prepare: lock(&PREPARE).clone().filter(|_| CREST.running()),
        running: GAME.load(SeqCst),
    }
}

/// `refresh`: ask GitHub again; `check`: ask Crest's launcher for its status again.
#[tauri::command]
pub async fn crest_status(app: AppHandle, refresh: Option<bool>, check: Option<bool>) -> Result<CrestStatus, String> {
    let (refresh, check) = (refresh.unwrap_or(false), check.unwrap_or(false));
    tauri::async_runtime::spawn_blocking(move || status(&app, refresh, check)).await.map_err(|e| e.to_string())
}

fn idle(app: &AppHandle) -> Result<(), String> {
    if GAME.load(SeqCst) {
        return Err("Crest is running. Close the game first.".into());
    }
    if CREST.running() {
        return Err("Crest is busy downloading or setting up. Let it finish first.".into());
    }
    if app.updates().busy() {
        return Err("The launcher is updating. Let it finish first.".into());
    }
    Ok(())
}

/// Installs or updates Crest's newest release. Async: the release lookup can take up to its timeout.
#[tauri::command]
pub async fn crest_download(app: AppHandle) -> Result<(), String> {
    tauri::async_runtime::spawn_blocking(move || start_download(app)).await.map_err(|e| e.to_string())?
}

fn start_download(app: AppHandle) -> Result<(), String> {
    if !crest::SUPPORTED {
        return Err("Crest runs on Windows and Linux only.".into());
    }
    idle(&app)?;
    let claim = CREST.claim().ok_or("Crest is busy downloading or setting up. Let it finish first.")?;
    let (list, err) = CREST.releases(&version(&app), true);
    let Some(latest) = latest_of(&list) else {
        return Err(match err.as_deref() {
            Some("not_public") => "Crest has not been released yet.".to_string(),
            Some(_) => "Could not reach GitHub for the Crest release. Check the internet connection, then try again.".to_string(),
            None => "No Crest release this launcher can install for this system is out yet.".to_string(),
        });
    };
    let root = CREST.dir()?;
    let tag = latest.tag.clone();
    CREST.download(
        app,
        claim,
        latest,
        Box::new(move |top: &Path, _cancel: &AtomicBool| {
            crest::install_over(&root.join(crest::INSTALL_DIR), top, &root.join("old"))?;
            crate::settings::write_atomic(&root.join(crest::CURRENT_FILE), &serde_json::to_string(&Current { tag }).map_err(|e| e.to_string())?)
                .map_err(|e| format!("Could not record the Crest release: {e}"))?;
            forget_status();
            *lock(&DESCRIPTION) = None;
            Ok(())
        }),
    )
}

/// Stops the download or Set up that runs.
#[tauri::command]
pub fn crest_cancel() {
    CREST.cancel();
}

/// Records the player's game files for Crest (a .nup or a dump folder).
#[tauri::command]
pub fn crest_set_dump(app: AppHandle, path: String) -> Result<(), String> {
    idle(&app)?;
    let mut cfg = load_config(&app);
    cfg.crest.dump = path.trim().to_string();
    store_config(&app, &cfg)?;
    forget_status();
    Ok(())
}

fn emit_prepare(app: &AppHandle, p: &PrepareProgress) {
    *lock(&PREPARE) = Some(p.clone());
    let _ = app.emit("crest-prepare", p.clone());
}

/// Sets the game up from the player's files (Crest's `--prepare`): an hour or more the first time, at once when nothing changed.
#[tauri::command]
pub fn crest_prepare(app: AppHandle) -> Result<(), String> {
    idle(&app)?;
    let (_, install) = installed().ok_or("Crest is not installed yet.")?;
    let dump = load_config(&app).crest.dump;
    if dump.is_empty() {
        return Err("Choose your game files for Crest first.".into());
    }
    let claim = CREST.claim().ok_or("Crest is busy downloading or setting up. Let it finish first.")?;
    emit_prepare(&app, &PrepareProgress { state: "running".into(), pct: Some(0.0), ..Default::default() });
    std::thread::spawn(move || {
        let end = crest_host::prepare(&install, &dump, CREST.cancel_flag(), &mut |p| emit_prepare(&app, p));
        let end = end.unwrap_or_else(|e| PrepareProgress { state: "error".into(), kind: Some("setup".into()), message: e, pct: None });
        forget_status();
        drop(claim);
        emit_prepare(&app, &end);
    });
    Ok(())
}

#[derive(Serialize, Clone)]
struct GameEvent {
    state: &'static str,
    code: Option<i32>,
    /// what the game's report file says, after a crash
    message: Option<String>,
    /// the build does not fit this processor: Set up again
    setup: bool,
}

/// Starts Crest.exe (from --status) with the install folder as its working folder. The game is this process's child, so `crest-game`
/// says when it ended and what it left.
#[tauri::command]
pub fn crest_play(app: AppHandle) -> Result<(), String> {
    idle(&app)?;
    let (c, install) = installed().ok_or("Crest is not installed yet.")?;
    let dump = load_config(&app).crest.dump;
    let host = host_status(&install, &c.tag, &dump, false).ok_or("Choose your game files for Crest first.")??;
    if host.state != "ready" {
        return Err("Crest is not set up yet. Set it up first.".into());
    }
    let exe = PathBuf::from(&host.paths.exe);
    if !cfg!(windows) && exe.extension().is_some_and(|e| e.eq_ignore_ascii_case("exe")) {
        return Err("This Crest build is a Windows program, and this launcher starts it only on Windows. Set Crest's runner to Native.".into());
    }
    let dir = if host.paths.install.is_empty() { install.clone() } else { PathBuf::from(&host.paths.install) };
    let started = std::time::SystemTime::now();
    let mut child = {
        // Play's hold on the update's swap, from its check until the game has started (as Recompia's Play, update.rs gate)
        let updates = app.updates();
        let _swap = updates.hold_swap();
        if updates.applying() || GAME.swap(true, SeqCst) {
            return Err("Crest is already running, or the launcher is updating.".into());
        }
        #[cfg(windows)]
        let mut cmd = {
            use std::os::windows::process::CommandExt;
            let mut c = Command::new(&exe);
            c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW: as Recompia's and Zonith's Play
            c
        };
        #[cfg(not(windows))]
        let mut cmd = crate::host::command(&exe);
        match cmd.current_dir(&dir).env("NXRT_LAUNCHER_DIR", &dir).stdin(Stdio::null()).stdout(Stdio::null()).stderr(Stdio::null()).spawn() {
            Ok(c) => c,
            Err(e) => {
                GAME.store(false, SeqCst);
                return Err(format!("Could not start Crest: {e}"));
            }
        }
    };
    let _ = app.emit("crest-game", GameEvent { state: "running", code: None, message: None, setup: false });
    let minimize = load_config(&app).minimize_on_play;
    crate::window::minimize_for_play(&app, minimize);
    std::thread::spawn(move || {
        let code = child.wait().ok().and_then(|s| s.code());
        GAME.store(false, SeqCst);
        crate::window::restore_after_play(&app, minimize);
        let (message, setup) = crest::crash_report(&dir, started, code);
        if setup {
            forget_status();
        }
        let _ = app.emit("crest-game", GameEvent { state: "exited", code, message, setup });
    });
    Ok(())
}

/// Opens Crest's install folder.
#[tauri::command]
pub fn crest_open_dir() -> Result<(), String> {
    let (_, dir) = installed().ok_or("Crest is not installed yet.")?;
    crate::play::open_with_shell(&dir)
}

/// One settings file as the page reads it: whether it is there and the values of the keys the description offers.
#[derive(Serialize)]
pub struct SettingsFile {
    pub path: String,
    pub exists: bool,
    pub values: BTreeMap<String, String>,
}

#[derive(Serialize)]
pub struct CrestSettings {
    pub description: Value,
    pub files: BTreeMap<String, SettingsFile>,
    /// the game or Set up runs: changes wait
    pub busy: bool,
}

/// The settings file `file` ("game" | "controls"): where --status says, else in the install folder.
fn settings_path(install: &Path, tag: &str, file: &str) -> Result<PathBuf, String> {
    let name = crest::file_name(file).ok_or_else(|| format!("{file} is not one of Crest's settings files."))?;
    let from_status = lock(&STATUS).as_ref().filter(|a| a.tag == tag).and_then(|a| a.answer.as_ref().ok().map(|h| if file == "game" { h.paths.config.clone() } else { h.paths.controls.clone() }));
    Ok(from_status.filter(|p| !p.is_empty()).map(PathBuf::from).unwrap_or_else(|| install.join(name)))
}

fn description(install: &Path, tag: &str) -> Result<Value, String> {
    if let Some((t, d)) = lock(&DESCRIPTION).as_ref() {
        if t == tag {
            return Ok(d.clone());
        }
    }
    let d = crest_host::describe(install)?;
    *lock(&DESCRIPTION) = Some((tag.to_string(), d.clone()));
    Ok(d)
}

fn read_settings(install: &Path, tag: &str) -> Result<CrestSettings, String> {
    let description = description(install, tag)?;
    let mut files = BTreeMap::new();
    for file in ["game", "controls"] {
        let path = settings_path(install, tag, file)?;
        let text = std::fs::read_to_string(&path).ok();
        let values = crest::values_of(text.as_deref().unwrap_or(""), &crest::described_keys(&description, file));
        files.insert(file.to_string(), SettingsFile { path: crate::dump::fwd(&path), exists: text.is_some(), values });
    }
    Ok(CrestSettings { description, files, busy: GAME.load(SeqCst) || CREST.running() })
}

/// The settings Crest offers and their values now.
#[tauri::command]
pub async fn crest_settings() -> Result<CrestSettings, String> {
    tauri::async_runtime::spawn_blocking(|| {
        let (c, install) = installed().ok_or("Crest is not installed yet.")?;
        read_settings(&install, &c.tag)
    })
    .await
    .map_err(|e| e.to_string())?
}

/// Writes `edits` into `file` ("game": Crest.ini, "controls": controls.ini), line by line. Only keys the description offers for that
/// file; never while the game or Set up runs; controls.ini only once the game made it.
#[tauri::command]
pub async fn crest_write_settings(file: String, edits: Vec<crest::Edit>) -> Result<CrestSettings, String> {
    tauri::async_runtime::spawn_blocking(move || {
        if GAME.load(SeqCst) || CREST.running() {
            return Err("Crest's settings change once the game or its Set up has finished.".to_string());
        }
        let (c, install) = installed().ok_or("Crest is not installed yet.")?;
        let desc = description(&install, &c.tag)?;
        let path = settings_path(&install, &c.tag, &file)?;
        let text = std::fs::read_to_string(&path);
        if text.is_err() && file == "controls" {
            return Err("controls.ini is made by Crest at its first start. Play once, then change these.".into());
        }
        let out = crest::apply_edits(&text.unwrap_or_default(), &edits, &crest::described_keys(&desc, &file))?;
        crate::settings::write_atomic(&path, &out).map_err(|e| format!("Could not save {}: {e}", crate::dump::fwd(&path)))?;
        read_settings(&install, &c.tag)
    })
    .await
    .map_err(|e| e.to_string())?
}
