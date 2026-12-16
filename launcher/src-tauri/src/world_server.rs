// SPDX-License-Identifier: GPL-3.0-or-later
//! Co-op v3 (World Server): spawning and stopping a local world server, piping stdin commands, tailing server.log,
//! copying a single-player save into a new world folder, and launching a client against a world server.
//!
//! Server configuration is owned by `<world>/server.toml` (written atomically on start with `port`, `password`,
//! `max_players`, preserving any operator keys like `world_name`, `autosave_minutes`, `backup_every`, `backups_kept`,
//! `log_level`). Because `NXRT_PKP_WORLD_PORT` / `PASSWORD` / `MAX_PLAYERS` are NOT set in the server's environment
//! (and explicitly cleared), a server started by hand from the same world folder behaves identically to one started
//! from the launcher.
//!
//! Server process (`pkp.exe --log <world>/world-server/server.log`, stdin piped):
//!   NXRT_PKP_WORLD_MODE=server
//!   NXRT_FS_SAVE_DIR=<world folder>        single-player save layout owned by the server
//!   NXRT_BOOT_GFX=null                     no window, no GPU
//!   NXRT_AUDIO_SINK=null                   no audio device
//!   NXRT_ALLOW_MULTIPLE=1                  server and local client can run side by side
//!   NXRT_PLAY_CAPTURE_MOUSE=0
//!   NXRT_DIAG_WATCHDOG_SECONDS=86400
//!   NXRT_TEST_FREEZE_EXIT=false
//!   NXRT_BOOT_MAX_SECONDS=14400
//!
//! Client process (`pkp.exe --log <client-dir>/client.log`):
//!   NXRT_PKP_WORLD_MODE=client
//!   NXRT_PKP_WORLD_CONNECT=<host:port>
//!   NXRT_PKP_WORLD_PASSWORD=<text>         optional
//!   NXRT_FS_SAVE_DIR=<client save folder>  under the launcher's data folder; holds S00 system data only (~17 KB)
//!   NXRT_MEMORY_LAZY_COMMIT=on             required while running server + client on one PC
//!   NXRT_ALLOW_MULTIPLE=1
//!   NXRT_DIAG_WATCHDOG_SECONDS=86400

use serde::{Deserialize, Serialize};
use std::fs;
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, ChildStdin, Stdio};
use std::sync::Mutex;
use std::thread;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};

use crate::{fsutil, host, paths, play, saveimport};

pub const READY_MARKER: &str = "bodies: stage up";
// Must exceed the server's kStopSaveSeconds (60 s, pkp_world_server.h) so we never kill it mid-save on stop.
const STOP_TIMEOUT: Duration = Duration::from_secs(65);
const DEFAULT_TAIL_LINES: usize = 80;
const LOG_TAIL_MAX_BYTES: u64 = 64 * 1024;

#[derive(Serialize, Clone, Debug)]
pub struct WorldFolder {
    pub name: String,
    pub path: String,
    pub has_save: bool,
}

#[derive(Serialize, Clone, Debug)]
#[serde(rename_all = "camelCase")]
pub struct WorldBackup {
    pub name: String,
    pub path: String,
    pub bytes: u64,
}

#[derive(Deserialize, Clone, Debug)]
#[serde(rename_all = "camelCase")]
pub struct StartOptions {
    pub world_dir: String,
    pub port: u16,
    #[serde(default)]
    pub password: String,
    pub max_players: u8,
    /// "relay" (default) or "direct" (opt-in under Advanced).
    #[serde(default)]
    pub mode: String,
    #[serde(default)]
    pub relay: String,
    #[serde(default)]
    pub server_id: String,
}

#[derive(Serialize, Clone, Default, Debug)]
#[serde(rename_all = "camelCase")]
pub struct ServerStatus {
    pub running: bool,
    pub ready: bool,
    pub port: u16,
    pub world_dir: String,
    pub log_path: String,
    pub exit_code: Option<i32>,
    pub log_tail: Vec<String>,
}

struct RunningServer {
    child: Child,
    stdin: Option<ChildStdin>,
    port: u16,
    world_dir: PathBuf,
    log_path: PathBuf,
    ready: bool,
    log_scan_pos: u64,
}

impl Drop for RunningServer {
    fn drop(&mut self) {
        if let Some(mut stdin) = self.stdin.take() {
            let _ = writeln!(stdin, "stop");
            let _ = stdin.flush();
        }
    }
}

#[derive(Default)]
struct Inner {
    running: Option<RunningServer>,
    last_port: u16,
    last_world_dir: PathBuf,
    last_log_path: PathBuf,
    last_exit_code: Option<i32>,
}

#[derive(Default)]
pub struct WorldServerState(Mutex<Inner>);

/// Where the launcher stores created world server folders.
pub fn worlds_root(game_dir: &Path) -> PathBuf {
    paths::local_data_dir()
        .unwrap_or_else(|| game_dir.to_path_buf())
        .join("world-servers")
}

/// Where the launcher keeps the client save folder used when joining a world server.
pub fn client_save_dir(game_dir: &Path) -> PathBuf {
    paths::local_data_dir()
        .unwrap_or_else(|| game_dir.to_path_buf())
        .join("world-client-save")
}

/// Sanitizes a user-chosen world name into a safe single folder segment.
pub fn sanitize_world_name(raw: &str) -> String {
    let mut out = String::new();
    for ch in raw.trim().chars() {
        if ch.is_ascii_alphanumeric() || ch == '-' || ch == '_' || ch == ' ' {
            out.push(ch);
        }
    }
    let trimmed = out.trim().trim_matches('.').to_string();
    if trimmed.is_empty() {
        format!("world-{}", unix_secs())
    } else {
        trimmed
    }
}

fn unix_secs() -> u64 {
    SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map(|d| d.as_secs())
        .unwrap_or(0)
}

/// True when `dir` looks like a game save folder (has `account/` or `G00/`).
pub fn looks_like_save(dir: &Path) -> bool {
    dir.join("account").is_dir() || dir.join("G00").is_dir()
}

/// True when `dir` contains an initialized world save (`G00/` directly or under `account/<key>/G00/`).
/// Unlike `looks_like_save`, an `S00`-only folder (system data without a world save) returns `false`.
pub fn has_world_save(dir: &Path) -> bool {
    if dir.join("G00").is_dir() {
        return true;
    }
    let acc = dir.join("account");
    let Ok(rd) = fs::read_dir(&acc) else {
        return false;
    };
    for entry in rd.flatten() {
        if entry.path().join("G00").is_dir() {
            return true;
        }
    }
    false
}

/// Lists world folders under `worlds_root(game_dir)`.
pub fn list_worlds(game_dir: &Path) -> Vec<WorldFolder> {
    let root = worlds_root(game_dir);
    let Ok(rd) = fs::read_dir(&root) else {
        return Vec::new();
    };
    let mut list = Vec::new();
    for entry in rd.flatten() {
        let path = entry.path();
        if !path.is_dir() {
            continue;
        }
        let name = entry.file_name().to_string_lossy().to_string();
        list.push(WorldFolder {
            name,
            has_save: has_world_save(&path),
            path: path.display().to_string(),
        });
    }
    list.sort_by(|a, b| a.name.to_lowercase().cmp(&b.name.to_lowercase()));
    list
}

/// Copies a save folder recursively, skipping `*.work.*` temp files and any existing `world-server/` directory.
/// The source folder is only read and never modified.
pub fn copy_save_into_world(src: &Path, dst: &Path) -> Result<(), String> {
    if !src.is_dir() {
        return Err(format!("Source save folder does not exist: {}", src.display()));
    }
    fs::create_dir_all(dst).map_err(|e| format!("Cannot create world folder {}: {e}", dst.display()))?;
    copy_dir_filtered(src, dst, true).map_err(|e| format!("Failed copying save into world folder: {e}"))
}

fn copy_dir_filtered(src: &Path, dst: &Path, top_level: bool) -> std::io::Result<()> {
    fs::create_dir_all(dst)?;
    for entry in fs::read_dir(src)? {
        let entry = entry?;
        let name = entry.file_name().to_string_lossy().to_string();
        if top_level
            && matches!(
                name.as_str(),
                "world-server"
                    | "coop.marker"
                    | "coop.json"
                    | "stamp.json"
                    | "group.bin"
                    | "peers.json"
                    | "incoming"
                    | "split"
            )
        {
            continue;
        }
        if name.contains(".work.") || name.ends_with(".tmp") || name == "play_time.ini" {
            continue;
        }
        let from = entry.path();
        let to = dst.join(entry.file_name());
        if entry.metadata()?.is_dir() {
            copy_dir_filtered(&from, &to, false)?;
        } else {
            fs::copy(&from, &to)?;
        }
    }
    Ok(())
}

/// Copies only the system data a client needs (`account/<key>.meta`, `account/<key>/S00/**`, `device.meta`, `cache/**`),
/// skipping `G00/` world files so we don't duplicate tens of MB of the player's single-player world.
pub fn copy_client_system_data(src: &Path, dst: &Path) -> Result<(), String> {
    if !src.is_dir() {
        return Err(format!("Source save folder does not exist: {}", src.display()));
    }
    fs::create_dir_all(dst).map_err(|e| format!("Cannot create client save folder {}: {e}", dst.display()))?;

    for name in ["device.meta", "coop-uid.txt"] {
        let f = src.join(name);
        if f.is_file() {
            let _ = fs::copy(&f, dst.join(name));
        }
    }
    let cache = src.join("cache");
    if cache.is_dir() {
        let _ = copy_dir_filtered(&cache, &dst.join("cache"), false);
    }

    let acc_src = src.join("account");
    if acc_src.is_dir() {
        let acc_dst = dst.join("account");
        fs::create_dir_all(&acc_dst).map_err(|e| format!("Cannot create {}: {e}", acc_dst.display()))?;
        let rd = fs::read_dir(&acc_src).map_err(|e| format!("Cannot read {}: {e}", acc_src.display()))?;
        for entry in rd.flatten() {
            let name = entry.file_name().to_string_lossy().to_string();
            if name.contains(".work.") || name.ends_with(".tmp") {
                continue;
            }
            let from = entry.path();
            if from.is_file() && name.ends_with(".meta") {
                fs::copy(&from, acc_dst.join(&name))
                    .map_err(|e| format!("Failed copying {}: {e}", from.display()))?;
            } else if from.is_dir() {
                let s00 = from.join("S00");
                if s00.is_dir() {
                    copy_dir_filtered(&s00, &acc_dst.join(&name).join("S00"), false)
                        .map_err(|e| format!("Failed copying S00 system data: {e}"))?;
                }
            }
        }
    } else if src.join("S00").is_dir() {
        copy_dir_filtered(&src.join("S00"), &dst.join("S00"), false)
            .map_err(|e| format!("Failed copying S00 system data: {e}"))?;
    }
    Ok(())
}

/// The client save's copy of the player's own single-player common save (`look-source/CMNDAT.BIN`), from which the client reads the
/// player's look at join (#1264: the client save holds only S00, so its own G00 has no look). Outside `account/`, so the game never
/// loads it as a save. Refreshed on every join (a look changed in single player comes along); removed when there is no source.
pub const LOOK_SOURCE_DIR: &str = "look-source";

pub fn copy_client_look_source(sp_save: &Path, key: &str, client_save: &Path) -> Result<bool, String> {
    let src = sp_save.join("account").join(key).join("G00").join("CMNDAT.BIN");
    let dir = client_save.join(LOOK_SOURCE_DIR);
    if !src.is_file() {
        let _ = fs::remove_dir_all(&dir);
        return Ok(false);
    }
    fs::create_dir_all(&dir).map_err(|e| format!("Cannot create {}: {e}", dir.display()))?;
    fs::copy(&src, dir.join("CMNDAT.BIN")).map_err(|e| format!("Failed copying {}: {e}", src.display()))?;
    Ok(true)
}

/// Where a bundled or user-provided post-intro starter world template lives (H5 / R10-NEW-WORLD.md).
/// Checks `<local_data_dir>/world-starter` first, then `<game_dir>/world-starter`.
pub fn starter_world_dir(game_dir: &Path) -> Option<PathBuf> {
    let mut candidates = Vec::new();
    if let Some(local) = paths::local_data_dir() {
        candidates.push(local.join("world-starter"));
    }
    candidates.push(game_dir.join("world-starter"));
    candidates
        .into_iter()
        .find(|p| p.is_dir() && looks_like_save(p))
}

/// True when a valid starter world template is available for "New world".
pub fn has_starter_world(game_dir: &Path) -> bool {
    starter_world_dir(game_dir).is_some()
}

/// Allocates a unique sanitized world folder path under `worlds_root(game_dir)`.
fn allocate_world_dir(game_dir: &Path, name: &str) -> (PathBuf, String) {
    let root = worlds_root(game_dir);
    let safe = sanitize_world_name(name);
    let mut dst = root.join(&safe);
    if dst.exists() {
        let mut n = 2u32;
        while root.join(format!("{safe}-{n}")).exists() {
            n += 1;
        }
        dst = root.join(format!("{safe}-{n}"));
    }
    let final_name = dst
        .file_name()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or(safe);
    (dst, final_name)
}

/// Creates a new world folder under `worlds_root(game_dir)`.
/// Copies the starter world template when present; otherwise creates a fresh empty world folder with a default
/// `server.toml` ready for one-time in-game initialization (no existing single-player save required).
pub fn create_new_world(game_dir: &Path, name: &str) -> Result<WorldFolder, String> {
    if let Some(src) = starter_world_dir(game_dir) {
        let src_s = src.display().to_string();
        return create_world_from_save(game_dir, name, Some(&src_s));
    }
    let (dst, final_name) = allocate_world_dir(game_dir, name);
    fs::create_dir_all(&dst).map_err(|e| format!("Cannot create world folder {}: {e}", dst.display()))?;
    write_server_toml(&dst, 47620, "", 4, "", "")?;
    Ok(WorldFolder {
        name: final_name,
        path: dst.display().to_string(),
        has_save: false,
    })
}

/// Launches the interactive game (`pkp.exe`) pointed at a fresh world folder (`NXRT_FS_SAVE_DIR`) so the player
/// can complete the one-time intro (language, look, character name) without touching their single-player save.
pub fn init_new_world(state: &WorldServerState, game_dir: &Path, world_dir: &str) -> Result<(), String> {
    let trimmed = world_dir.trim();
    if trimmed.is_empty() {
        return Err("Select or create a world folder first.".into());
    }
    let dir = PathBuf::from(trimmed);
    if !dir.is_dir() {
        return Err(format!("World folder does not exist: {}", dir.display()));
    }
    if is_running(state) {
        return Err("Stop the running world server before initializing a fresh world.".into());
    }
    let exe = host::game_exe(game_dir);
    if !exe.is_file() {
        return Err(format!(
            "{} was not found in {}. Make sure Set up has finished first.",
            exe.file_name().map(|s| s.to_string_lossy().to_string()).unwrap_or_else(|| "pkp.exe".into()),
            game_dir.display()
        ));
    }
    let _ = host::sync_runtime_files(&paths::exe_dir(), game_dir);

    let srv_dir = dir.join("world-server");
    fs::create_dir_all(&srv_dir).map_err(|e| format!("Cannot create {}: {e}", srv_dir.display()))?;
    let log_path = srv_dir.join("init.log");

    let mut cmd = host::command(&exe);
    cmd.current_dir(game_dir)
        .arg("--log")
        .arg(&log_path)
        .env("NXRT_FS_SAVE_DIR", dir.display().to_string())
        .env("NXRT_ALLOW_MULTIPLE", "1")
        .env_remove("NXRT_PKP_WORLD_MODE")
        .env_remove("NXRT_PKP_WORLD_CONNECT")
        .env_remove("NXRT_PKP_WORLD_RELAY")
        .env_remove("NXRT_PKP_WORLD_SERVER_ID")
        .env_remove("NXRT_PKP_WORLD_PASSWORD")
        .env_remove("NXRT_PKP_WORLD_PORT")
        .env_remove("NXRT_PKP_WORLD_MAX_PLAYERS");
    cmd.spawn()
        .map_err(|e| format!("Could not launch game to initialize fresh world: {e}"))?;
    Ok(())
}

/// Creates a new world folder under `worlds_root(game_dir)` by copying `source_dir` (or the player's current
/// single-player save when `source_dir` is None/empty). The original save is never touched.
pub fn create_world_from_save(game_dir: &Path, name: &str, source_dir: Option<&str>) -> Result<WorldFolder, String> {
    let src = match source_dir.map(str::trim).filter(|s| !s.is_empty()) {
        Some(p) => PathBuf::from(p),
        None => saveimport::locate(game_dir).0,
    };
    if !src.is_dir() || !looks_like_save(&src) {
        return Err(format!(
            "No single-player save found at {}. Play once or choose a save folder first.",
            src.display()
        ));
    }
    let (dst, final_name) = allocate_world_dir(game_dir, name);
    copy_save_into_world(&src, &dst)?;
    Ok(WorldFolder {
        name: final_name,
        path: dst.display().to_string(),
        has_save: has_world_save(&dst),
    })
}

fn toml_quote(s: &str) -> String {
    let mut out = String::with_capacity(s.len() + 2);
    out.push('"');
    for ch in s.chars() {
        match ch {
            '\\' => out.push_str("\\\\"),
            '"' => out.push_str("\\\""),
            '\n' => out.push_str("\\n"),
            '\r' => out.push_str("\\r"),
            '\t' => out.push_str("\\t"),
            c => out.push(c),
        }
    }
    out.push('"');
    out
}

/// Writes or updates `<world_dir>/server.toml` atomically with `port`, `password`, `max_players`, `relay` and
/// `server_id`, preserving any other keys (world_name, autosave_minutes, backup_every, backups_kept, log_level,
/// pause_when_empty, import_uuid) and comments.
pub fn write_server_toml(
    world_dir: &Path,
    port: u16,
    password: &str,
    max_players: u8,
    relay: &str,
    server_id: &str,
) -> Result<(), String> {
    let path = world_dir.join("server.toml");
    let max_p = max_players.clamp(1, 4);
    let world_name = world_dir
        .file_name()
        .map(|s| s.to_string_lossy().to_string())
        .filter(|s| !s.is_empty())
        .unwrap_or_else(|| "My World".to_string());

    let content = if let Ok(existing) = fs::read_to_string(&path) {
        let mut seen_port = false;
        let mut seen_pass = false;
        let mut seen_max = false;
        let mut seen_relay = false;
        let mut seen_sid = false;
        let mut lines: Vec<String> = existing
            .lines()
            .map(|line| {
                let trimmed = line.trim();
                if let Some((k, _)) = trimmed.split_once('=') {
                    match k.trim().to_ascii_lowercase().as_str() {
                        "port" => {
                            seen_port = true;
                            return format!("port = {port}");
                        }
                        "password" => {
                            seen_pass = true;
                            return format!("password = {}", toml_quote(password));
                        }
                        "max_players" => {
                            seen_max = true;
                            return format!("max_players = {max_p}");
                        }
                        "relay" => {
                            seen_relay = true;
                            return format!("relay = {}", toml_quote(relay));
                        }
                        "server_id" => {
                            seen_sid = true;
                            return format!("server_id = {}", toml_quote(server_id));
                        }
                        _ => {}
                    }
                }
                line.to_string()
            })
            .collect();
        if !seen_port {
            lines.push(format!("port = {port}"));
        }
        if !seen_max {
            lines.push(format!("max_players = {max_p}"));
        }
        if !seen_pass {
            lines.push(format!("password = {}", toml_quote(password)));
        }
        if !seen_relay {
            lines.push(format!("relay = {}", toml_quote(relay)));
        }
        if !seen_sid {
            lines.push(format!("server_id = {}", toml_quote(server_id)));
        }
        format!("{}\n", lines.join("\n"))
    } else {
        format!(
            "# Recompia world server configuration\n\
             # Command-line flags (--port, --password, --max-players) and NXRT_* environment variables win over this file.\n\n\
             world_name = {}\n\
             port = {port}\n\
             max_players = {max_p}\n\
             password = {}\n\
             autosave_minutes = 10\n\
             backup_every = 6\n\
             backups_kept = 10\n\
             log_level = \"info\"\n\
             relay = {}\n\
             server_id = {}\n",
            toml_quote(&world_name),
            toml_quote(password),
            toml_quote(relay),
            toml_quote(server_id),
        )
    };

    fsutil::write_atomic(&path, content.as_bytes()).map_err(|e| match e {
        fsutil::AtomicFail::Write { tmp, error } => format!("Cannot write {}: {error}", tmp.display()),
        fsutil::AtomicFail::Replace { error } => format!("Cannot update {}: {error}", path.display()),
    })
}

pub fn build_server_env(world_dir: &Path) -> Vec<(&'static str, String)> {
    vec![
        ("NXRT_ALLOW_MULTIPLE", "1".into()),
        ("NXRT_BOOT_GFX", "null".into()),
        ("NXRT_AUDIO_SINK", "null".into()),
        ("NXRT_PLAY_CAPTURE_MOUSE", "0".into()),
        ("NXRT_DIAG_WATCHDOG_SECONDS", "86400".into()),
        ("NXRT_TEST_FREEZE_EXIT", "false".into()),
        ("NXRT_BOOT_MAX_SECONDS", "14400".into()),
        ("NXRT_FS_SAVE_DIR", world_dir.display().to_string()),
        ("NXRT_PKP_WORLD_MODE", "server".into()),
    ]
}

pub fn build_client_env(client_save: &Path, address: &str, port: u16, password: &str) -> Vec<(&'static str, String)> {
    let connect = format_connect_address(address, port);
    let mut env = vec![
        ("NXRT_ALLOW_MULTIPLE", "1".into()),
        ("NXRT_DIAG_WATCHDOG_SECONDS", "86400".into()),
        ("NXRT_MEMORY_LAZY_COMMIT", "on".into()),
        ("NXRT_FS_SAVE_DIR", client_save.display().to_string()),
        ("NXRT_PKP_WORLD_MODE", "client".into()),
        ("NXRT_PKP_WORLD_PASSWORD", password.to_string()),
    ];
    if !connect.is_empty() {
        env.push(("NXRT_PKP_WORLD_CONNECT", connect));
    }
    env
}

pub fn format_connect_address(address: &str, port: u16) -> String {
    let host = address.trim();
    if host.is_empty() {
        return String::new();
    }
    if host.contains(':') {
        host.to_string()
    } else {
        format!("{host}:{port}")
    }
}

pub fn log_has_ready_line(lines: &[String]) -> bool {
    lines.iter().any(|l| l.contains(READY_MARKER))
}

/// Incrementally scans newly written bytes of `path` from `*scan_pos` (with a small overlap so a chunk
/// boundary never splits `READY_MARKER`). Prevents missing the ready marker when >120 lines or >64 KB
/// of log output are written between status polls.
fn scan_log_for_ready(path: &Path, scan_pos: &mut u64) -> bool {
    let Ok(mut file) = fs::File::open(path) else {
        return false;
    };
    let len = file.metadata().map(|m| m.len()).unwrap_or(0);
    if len <= *scan_pos {
        return false;
    }
    let start = scan_pos.saturating_sub(READY_MARKER.len() as u64);
    if file.seek(SeekFrom::Start(start)).is_err() {
        return false;
    }
    let mut buf = Vec::new();
    if file.read_to_end(&mut buf).is_err() {
        return false;
    }
    *scan_pos = len;
    String::from_utf8_lossy(&buf).contains(READY_MARKER)
}

/// Reads at most the last 64 KB of `path` (seeking from EOF) and returns up to `max_lines` lines.
fn read_tail(path: &Path, max_lines: usize) -> Vec<String> {
    let Ok(mut file) = fs::File::open(path) else {
        return Vec::new();
    };
    let len = file.metadata().map(|m| m.len()).unwrap_or(0);
    let start = len.saturating_sub(LOG_TAIL_MAX_BYTES);
    if file.seek(SeekFrom::Start(start)).is_err() {
        return Vec::new();
    }
    let mut buf = Vec::new();
    if file.read_to_end(&mut buf).is_err() {
        return Vec::new();
    }
    let text = String::from_utf8_lossy(&buf);
    let mut lines: Vec<String> = text.lines().map(|l| l.trim_end_matches('\r').to_string()).collect();
    if start > 0 && !lines.is_empty() {
        lines.remove(0); // drop partial line cut by the 64 KB seek
    }
    if lines.len() > max_lines {
        lines.drain(0..(lines.len() - max_lines));
    }
    lines
}

fn refresh_locked(inner: &mut Inner) {
    if let Some(srv) = inner.running.as_mut() {
        if let Ok(Some(exit)) = srv.child.try_wait() {
            inner.last_exit_code = exit.code();
            inner.running = None;
        }
    }
}

fn build_status(inner: &mut Inner, tail_lines: usize) -> ServerStatus {
    let n = if tail_lines == 0 { DEFAULT_TAIL_LINES } else { tail_lines.min(500) };
    if let Some(srv) = inner.running.as_mut() {
        let tail = read_tail(&srv.log_path, n);
        if !srv.ready && (scan_log_for_ready(&srv.log_path, &mut srv.log_scan_pos) || log_has_ready_line(&tail)) {
            srv.ready = true;
        }
        ServerStatus {
            running: true,
            ready: srv.ready,
            port: srv.port,
            world_dir: srv.world_dir.display().to_string(),
            log_path: srv.log_path.display().to_string(),
            exit_code: None,
            log_tail: tail,
        }
    } else {
        let tail = if inner.last_log_path.as_os_str().is_empty() {
            Vec::new()
        } else {
            read_tail(&inner.last_log_path, n)
        };
        ServerStatus {
            running: false,
            ready: false,
            port: inner.last_port,
            world_dir: inner.last_world_dir.display().to_string(),
            log_path: inner.last_log_path.display().to_string(),
            exit_code: inner.last_exit_code,
            log_tail: tail,
        }
    }
}

pub fn is_running(state: &WorldServerState) -> bool {
    let mut inner = state.0.lock().unwrap();
    refresh_locked(&mut inner);
    inner.running.is_some()
}

pub fn status(state: &WorldServerState, tail_lines: Option<usize>) -> ServerStatus {
    let mut inner = state.0.lock().unwrap();
    refresh_locked(&mut inner);
    build_status(&mut inner, tail_lines.unwrap_or(DEFAULT_TAIL_LINES))
}

pub fn valid_server_id(id: &str) -> bool {
    !id.is_empty()
        && id.len() <= 32
        && id
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_')
}

/// Locates a dedicated world program (`recompia-server` or `recompia-world`) in `game_dir` first, then `paths::exe_dir()`.
/// Never falls back to solo `pkp.exe`, which has no world-server or world-client code.
fn find_world_exe(game_dir: &Path, stem: &str) -> Result<PathBuf, String> {
    let name = if host::native_game() {
        stem.to_string()
    } else {
        format!("{stem}.exe")
    };
    let in_game = game_dir.join(&name);
    if in_game.is_file() {
        return Ok(in_game);
    }
    let in_launcher = paths::exe_dir().join(&name);
    if in_launcher.is_file() {
        return Ok(in_launcher);
    }
    Err(format!(
        "{name} was not found in {}. Make sure your World Server build is installed and Set up has finished.",
        game_dir.display()
    ))
}

fn server_exe(game_dir: &Path) -> Result<PathBuf, String> {
    find_world_exe(game_dir, "recompia-server")
}

fn client_exe(game_dir: &Path) -> Result<PathBuf, String> {
    find_world_exe(game_dir, "recompia-world")
}

pub fn open_world_dir(game_dir: &Path, path: Option<&str>) -> Result<(), String> {
    let target = match path.map(str::trim).filter(|s| !s.is_empty()) {
        Some(p) => PathBuf::from(p),
        None => {
            let root = worlds_root(game_dir);
            fs::create_dir_all(&root).map_err(|e| format!("Cannot create {}: {e}", root.display()))?;
            root
        }
    };
    if !target.exists() {
        return Err(format!("Folder does not exist: {}", target.display()));
    }
    play::open_with_shell(&target)
}

fn dir_bytes(dir: &Path) -> u64 {
    let Ok(rd) = fs::read_dir(dir) else {
        return 0;
    };
    let mut total = 0u64;
    for entry in rd.flatten() {
        let p = entry.path();
        if let Ok(m) = entry.metadata() {
            if m.is_dir() {
                total = total.saturating_add(dir_bytes(&p));
            } else {
                total = total.saturating_add(m.len());
            }
        }
    }
    total
}

/// Lists timestamped backups under `<world_dir>/world-server/backups/`, newest first.
pub fn list_backups(world_dir: &str) -> Vec<WorldBackup> {
    let trimmed = world_dir.trim();
    if trimmed.is_empty() {
        return Vec::new();
    }
    let root = PathBuf::from(trimmed).join("world-server").join("backups");
    let Ok(rd) = fs::read_dir(&root) else {
        return Vec::new();
    };
    let mut list = Vec::new();
    for entry in rd.flatten() {
        let path = entry.path();
        if !path.is_dir() {
            continue;
        }
        let name = entry.file_name().to_string_lossy().to_string();
        list.push(WorldBackup {
            bytes: dir_bytes(&path),
            name,
            path: path.display().to_string(),
        });
    }
    list.sort_by(|a, b| b.name.cmp(&a.name));
    list
}

/// Creates a manual backup of `world_dir` under `<world_dir>/world-server/backups/<YYYYMMDD-HHMMSS>` when the server is stopped.
pub fn backup_world_now(state: &WorldServerState, world_dir: &str) -> Result<WorldBackup, String> {
    let trimmed = world_dir.trim();
    if trimmed.is_empty() {
        return Err("Select a world folder first.".into());
    }
    let src = PathBuf::from(trimmed);
    if !src.is_dir() {
        return Err(format!("World folder does not exist: {}", src.display()));
    }
    if is_running(state) {
        return Err("Server is running; use the Backup console button so it saves safely first.".into());
    }
    let backups_root = src.join("world-server").join("backups");
    fs::create_dir_all(&backups_root).map_err(|e| format!("Cannot create {}: {e}", backups_root.display()))?;
    let stamp = chrono::Local::now().format("%Y%m%d-%H%M%S").to_string();
    let mut dst = backups_root.join(&stamp);
    if dst.exists() {
        let mut n = 2u32;
        while backups_root.join(format!("{stamp}-{n}")).exists() {
            n += 1;
        }
        dst = backups_root.join(format!("{stamp}-{n}"));
    }
    copy_dir_filtered(&src, &dst, true).map_err(|e| format!("Failed creating world backup: {e}"))?;
    let name = dst
        .file_name()
        .map(|s| s.to_string_lossy().to_string())
        .unwrap_or(stamp);
    Ok(WorldBackup {
        bytes: dir_bytes(&dst),
        name,
        path: dst.display().to_string(),
    })
}

pub fn start_server(state: &WorldServerState, game_dir: &Path, opts: &StartOptions) -> Result<ServerStatus, String> {
    let mode = opts.mode.trim().to_lowercase();
    let use_relay = mode != "direct";
    let relay = opts.relay.trim();
    let server_id = opts.server_id.trim();
    if use_relay {
        if relay.is_empty() {
            return Err("Enter a relay address, or switch to Direct connect.".into());
        }
        if !valid_server_id(server_id) {
            return Err("Server ID must be 1 to 32 letters, numbers, '-' or '_'.".into());
        }
    }
    if opts.port == 0 {
        return Err("Port must be between 1 and 65535.".into());
    }
    if !(1..=4).contains(&opts.max_players) {
        return Err("Max players must be between 1 and 4.".into());
    }
    let world_dir = PathBuf::from(opts.world_dir.trim());
    if opts.world_dir.trim().is_empty() || !world_dir.is_dir() {
        return Err("Choose or create a world folder before starting the server.".into());
    }
    if !has_world_save(&world_dir) {
        return Err(
            "This fresh world has no save yet. Click 'Initialize fresh world' to create it in-game once, then close the game and start the server."
                .into(),
        );
    }
    let exe = server_exe(game_dir)?;
    let _ = host::sync_runtime_files(&paths::exe_dir(), game_dir);

    let mut inner = state.0.lock().unwrap();
    refresh_locked(&mut inner);
    if inner.running.is_some() {
        return Err("A world server is already running.".into());
    }

    // server.toml owns port, password, max_players, relay and server_id so hand-run and launcher-run servers stay in sync.
    let (toml_relay, toml_sid) = if use_relay { (relay, server_id) } else { ("", "") };
    write_server_toml(&world_dir, opts.port, &opts.password, opts.max_players, toml_relay, toml_sid)?;

    let srv_dir = world_dir.join("world-server");
    fs::create_dir_all(&srv_dir).map_err(|e| format!("Cannot create {}: {e}", srv_dir.display()))?;
    let log_path = srv_dir.join("server.log");
    let _ = fs::remove_file(&log_path);

    let mut cmd = host::command(&exe);
    cmd.current_dir(game_dir)
        .arg("--game")
        .arg(game_dir)
        .arg("--world")
        .arg(&world_dir)
        .arg("--log")
        .arg(&log_path)
        .stdin(Stdio::piped())
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .env_remove("NXRT_PKP_WORLD_PORT")
        .env_remove("NXRT_PKP_WORLD_PASSWORD")
        .env_remove("NXRT_PKP_WORLD_MAX_PLAYERS");
    for (k, v) in build_server_env(&world_dir) {
        cmd.env(k, v);
    }
    if use_relay {
        cmd.env("NXRT_PKP_WORLD_RELAY", relay);
        cmd.env("NXRT_PKP_WORLD_SERVER_ID", server_id);
    } else {
        cmd.env_remove("NXRT_PKP_WORLD_RELAY");
        cmd.env_remove("NXRT_PKP_WORLD_SERVER_ID");
    }

    let mut child = cmd.spawn().map_err(|e| format!("Could not start world server: {e}"))?;
    let stdin = child.stdin.take();

    inner.last_port = opts.port;
    inner.last_world_dir = world_dir.clone();
    inner.last_log_path = log_path.clone();
    inner.last_exit_code = None;
    inner.running = Some(RunningServer {
        child,
        stdin,
        port: opts.port,
        world_dir,
        log_path,
        ready: false,
        log_scan_pos: 0,
    });
    Ok(build_status(&mut inner, DEFAULT_TAIL_LINES))
}

pub fn send_command(state: &WorldServerState, command: &str) -> Result<(), String> {
    let line = command.trim();
    if line.is_empty() {
        return Ok(());
    }
    let mut inner = state.0.lock().unwrap();
    refresh_locked(&mut inner);
    let srv = inner.running.as_mut().ok_or("No world server is running.")?;
    let stdin = srv.stdin.as_mut().ok_or("The server console input is closed.")?;
    writeln!(stdin, "{line}").map_err(|e| format!("Could not write to server console: {e}"))?;
    stdin.flush().map_err(|e| format!("Could not flush server console: {e}"))?;
    Ok(())
}

pub fn stop_server(state: &WorldServerState) -> Result<ServerStatus, String> {
    let mut srv = {
        let mut inner = state.0.lock().unwrap();
        refresh_locked(&mut inner);
        match inner.running.take() {
            Some(s) => s,
            None => return Ok(build_status(&mut inner, DEFAULT_TAIL_LINES)),
        }
    };

    if let Some(mut stdin) = srv.stdin.take() {
        let _ = writeln!(stdin, "stop");
        let _ = stdin.flush();
    }

    let deadline = Instant::now() + STOP_TIMEOUT;
    let mut exit_code = None;
    loop {
        match srv.child.try_wait() {
            Ok(Some(status)) => {
                exit_code = status.code();
                break;
            }
            Ok(None) => {
                if Instant::now() >= deadline {
                    let _ = srv.child.kill();
                    if let Ok(status) = srv.child.wait() {
                        exit_code = status.code();
                    }
                    break;
                }
                thread::sleep(Duration::from_millis(150));
            }
            Err(_) => break,
        }
    }

    let mut inner = state.0.lock().unwrap();
    inner.last_exit_code = exit_code;
    Ok(build_status(&mut inner, DEFAULT_TAIL_LINES))
}

pub fn join_server(
    game_dir: &Path,
    address: &str,
    port: u16,
    password: &str,
    relay: Option<&str>,
    server_id: Option<&str>,
) -> Result<(), String> {
    let relay_addr = relay.map(str::trim).unwrap_or("");
    let sid = server_id.map(str::trim).unwrap_or("");
    let via_relay = !relay_addr.is_empty() && !sid.is_empty();
    let host_addr = address.trim();
    if via_relay {
        if !valid_server_id(sid) {
            return Err("Server ID must be 1 to 32 letters, numbers, '-' or '_'.".into());
        }
    } else {
        if host_addr.is_empty() {
            return Err("Enter a server address first.".into());
        }
        if port == 0 {
            return Err("Port must be between 1 and 65535.".into());
        }
    }
    let exe = client_exe(game_dir)?;
    let _ = host::sync_runtime_files(&paths::exe_dir(), game_dir);

    let save = client_save_dir(game_dir);
    let (sp_save, sp_key) = saveimport::locate(game_dir);
    if !looks_like_save(&save) {
        if looks_like_save(&sp_save) {
            copy_client_system_data(&sp_save, &save)?;
        } else {
            fs::create_dir_all(&save).map_err(|e| format!("Cannot create client save folder {}: {e}", save.display()))?;
        }
    }
    copy_client_look_source(&sp_save, &sp_key, &save)?;
    let _ = fs::remove_file(save.join("play_time.ini"));
    let log_path = save.join("client.log");

    let mut cmd = host::command(&exe);
    cmd.current_dir(game_dir)
        .arg("--game")
        .arg(game_dir)
        .arg("--log")
        .arg(&log_path);
    let connect_host = if via_relay { "" } else { host_addr };
    for (k, v) in build_client_env(&save, connect_host, port, password) {
        cmd.env(k, v);
    }
    if via_relay {
        cmd.env_remove("NXRT_PKP_WORLD_CONNECT");
        cmd.env("NXRT_PKP_WORLD_RELAY", relay_addr);
        cmd.env("NXRT_PKP_WORLD_SERVER_ID", sid);
    } else {
        cmd.env_remove("NXRT_PKP_WORLD_RELAY");
        cmd.env_remove("NXRT_PKP_WORLD_SERVER_ID");
    }
    cmd.spawn().map_err(|e| format!("Could not start game client: {e}"))?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn server_env_contract() {
        let env = build_server_env(Path::new("C:/worlds/demo"));
        let get = |k: &str| env.iter().find(|(key, _)| *key == k).map(|(_, v)| v.as_str());
        assert_eq!(get("NXRT_PKP_WORLD_MODE"), Some("server"));
        assert_eq!(get("NXRT_BOOT_GFX"), Some("null"));
        assert_eq!(get("NXRT_AUDIO_SINK"), Some("null"));
        assert_eq!(get("NXRT_ALLOW_MULTIPLE"), Some("1"));
        // Port/password/max_players live in server.toml, not env.
        assert_eq!(get("NXRT_PKP_WORLD_PORT"), None);
        assert_eq!(get("NXRT_PKP_WORLD_PASSWORD"), None);
        assert_eq!(get("NXRT_PKP_WORLD_MAX_PLAYERS"), None);
    }

    #[test]
    fn client_env_contract() {
        let env = build_client_env(Path::new("C:/client"), "127.0.0.1", 47630, "pw");
        let get = |k: &str| env.iter().find(|(key, _)| *key == k).map(|(_, v)| v.as_str());
        assert_eq!(get("NXRT_PKP_WORLD_MODE"), Some("client"));
        assert_eq!(get("NXRT_PKP_WORLD_CONNECT"), Some("127.0.0.1:47630"));
        assert_eq!(get("NXRT_PKP_WORLD_PASSWORD"), Some("pw"));
        assert_eq!(get("NXRT_MEMORY_LAZY_COMMIT"), Some("on"));

        // Relay joins pass empty address: never emit ":47620".
        assert_eq!(format_connect_address("", 47620), "");
        let relay_env = build_client_env(Path::new("C:/client"), "", 47620, "");
        assert!(relay_env.iter().all(|(key, _)| *key != "NXRT_PKP_WORLD_CONNECT"));
    }

    #[test]
    fn look_source_copied_and_cleared() {
        let base = std::env::temp_dir().join(format!("pkp_ws_look_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let sp = base.join("sp");
        let g00 = sp.join("account").join("k1").join("G00");
        fs::create_dir_all(&g00).unwrap();
        fs::write(g00.join("CMNDAT.BIN"), b"cmn").unwrap();
        let client = base.join("client");
        assert!(copy_client_look_source(&sp, "k1", &client).unwrap());
        assert_eq!(fs::read(client.join(LOOK_SOURCE_DIR).join("CMNDAT.BIN")).unwrap(), b"cmn");
        assert!(!copy_client_look_source(&sp, "other", &client).unwrap());
        assert!(!client.join(LOOK_SOURCE_DIR).exists());
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn ready_line_detection() {
        assert!(!log_has_ready_line(&["server: starting".into()]));
        assert!(log_has_ready_line(&[
            "server: starting".into(),
            "[12.3 I t1 main] world: bodies: stage up".into()
        ]));
    }

    #[test]
    fn write_server_toml_preserves_other_keys() {
        let base = std::env::temp_dir().join(format!("pkp_ws_toml_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();
        write_server_toml(&base, 47630, "abc", 3, "relay.example:47621", "my-island").unwrap();
        let first = fs::read_to_string(base.join("server.toml")).unwrap();
        assert!(first.contains("port = 47630"));
        assert!(first.contains("max_players = 3"));
        assert!(first.contains("password = \"abc\""));
        assert!(first.contains("backup_every = 6"));
        assert!(first.contains("relay = \"relay.example:47621\""));
        assert!(first.contains("server_id = \"my-island\""));

        let custom = first.replace("autosave_minutes = 10", "autosave_minutes = 5");
        fs::write(base.join("server.toml"), custom).unwrap();
        write_server_toml(&base, 47640, "", 2, "", "").unwrap();
        let second = fs::read_to_string(base.join("server.toml")).unwrap();
        assert!(second.contains("port = 47640"));
        assert!(second.contains("max_players = 2"));
        assert!(second.contains("password = \"\""));
        assert!(second.contains("autosave_minutes = 5"));
        assert!(second.contains("relay = \"\""));
        assert!(second.contains("server_id = \"\""));
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn copy_save_skips_work_and_world_server() {
        let base = std::env::temp_dir().join(format!("pkp_ws_test_{}", std::process::id()));
        let src = base.join("src");
        let dst = base.join("dst");
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(src.join("account/abc")).unwrap();
        fs::create_dir_all(src.join("world-server")).unwrap();
        fs::create_dir_all(src.join("incoming")).unwrap();
        fs::write(src.join("account/abc/save.dat"), b"hello").unwrap();
        fs::write(src.join("account/temp.work.1"), b"skip").unwrap();
        fs::write(src.join("world-server/old.txt"), b"skip").unwrap();
        fs::write(src.join("coop.marker"), b"{}").unwrap();
        fs::write(src.join("coop.json"), b"{}").unwrap();
        fs::write(src.join("incoming/part.bin"), b"skip").unwrap();

        copy_save_into_world(&src, &dst).unwrap();
        assert!(dst.join("account/abc/save.dat").is_file());
        assert!(!dst.join("account/temp.work.1").exists());
        assert!(!dst.join("world-server/old.txt").exists());
        assert!(!dst.join("coop.marker").exists());
        assert!(!dst.join("coop.json").exists());
        assert!(!dst.join("incoming").exists());
        // Original untouched
        assert!(src.join("account/temp.work.1").is_file());
        assert!(src.join("coop.marker").is_file());
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn copy_client_system_data_skips_g00() {
        let base = std::env::temp_dir().join(format!("pkp_ws_cli_{}", std::process::id()));
        let src = base.join("src");
        let dst = base.join("dst");
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(src.join("account/acc1/S00")).unwrap();
        fs::create_dir_all(src.join("account/acc1/G00")).unwrap();
        fs::write(src.join("account/acc1.meta"), b"meta").unwrap();
        fs::write(src.join("account/acc1/S00/SYDAT.BIN"), b"sys").unwrap();
        fs::write(src.join("account/acc1/G00/CMNDAT.BIN"), b"world").unwrap();

        copy_client_system_data(&src, &dst).unwrap();
        assert!(dst.join("account/acc1.meta").is_file());
        assert!(dst.join("account/acc1/S00/SYDAT.BIN").is_file());
        assert!(!dst.join("account/acc1/G00").exists());
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn starter_world_detection_and_missing_error() {
        let base = std::env::temp_dir().join(format!("pkp_ws_starter_test_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();
        // When no starter folder exists under game_dir (and assuming none in local_data_dir),
        // placing a valid save under <game_dir>/world-starter must be detected.
        let starter = base.join("world-starter");
        fs::create_dir_all(starter.join("G00")).unwrap();
        assert!(starter_world_dir(&base).is_some());
        assert!(has_starter_world(&base));
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn has_world_save_distinguishes_s00_and_g00() {
        let base = std::env::temp_dir().join(format!("pkp_ws_hws_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();
        assert!(!has_world_save(&base));

        // S00-only folder (system data, no world save yet) is not a ready world save.
        fs::create_dir_all(base.join("account/acc1/S00")).unwrap();
        assert!(looks_like_save(&base));
        assert!(!has_world_save(&base));

        // Once G00 exists under account/<key>/G00, it is an initialized world save.
        fs::create_dir_all(base.join("account/acc1/G00")).unwrap();
        assert!(has_world_save(&base));
        let _ = fs::remove_dir_all(&base);
    }

    #[test]
    fn scan_log_detects_ready_past_tail_window() {
        let base = std::env::temp_dir().join(format!("pkp_ws_scan_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();
        let log = base.join("server.log");
        let mut content = String::from("[1.0 I] world: bodies: stage up (1)\n");
        // Append >70 KB of trailing log lines so read_tail(64 KB) would miss the marker.
        for i in 0..1500 {
            content.push_str(&format!("[2.0 I] world: entity tick line {i:04} padding padding padding padding\n"));
        }
        fs::write(&log, &content).unwrap();

        let tail = read_tail(&log, 80);
        assert!(!log_has_ready_line(&tail));
        let mut pos = 0u64;
        assert!(scan_log_for_ready(&log, &mut pos));
        assert_eq!(pos, content.len() as u64);
        let _ = fs::remove_dir_all(&base);
    }
}
