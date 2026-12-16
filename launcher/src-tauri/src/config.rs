// SPDX-License-Identifier: GPL-3.0-or-later
//! The launcher's own options (launcher.json in the user's app config folder).
//!
//! launcher.json is shared by every install on the machine. Once an install has profiles, the fields in `PLAYER_FIELDS` are the
//! active player's: `load_config_from_disk` lays the player's values (profile_store.rs, profiles/<id>/profile.json `launcher`) over
//! launcher.json, and `store_config_on_disk` writes them back there, leaving launcher.json's own values of those fields as they
//! were. Every reader keeps calling load_config and every page keeps saving the whole object; without profiles nothing changes.

use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};
use std::fs;
use std::io::{self, Write};
use std::path::{Path, PathBuf};
use tauri::AppHandle;

use crate::{profile_store, settings};

/// The launcher's own options, stored in the user's app config folder.
#[derive(Serialize, Deserialize, Clone, Default)]
#[serde(default)]
pub struct Config {
    /// Root of the decrypted dump (the folder with base/ and updates/).
    pub dump_dir: String,
    /// Folder with pkp.exe. Empty: the folder the launcher is in.
    pub game_dir: String,
    pub minimize_on_play: bool,
    /// Show "Playing Recompia" on the player's Discord profile while the game runs (presence.rs). Off unless the player switches it on.
    pub discord_presence: bool,
    /// The first Play after online presence came asked once whether to switch it on (home.js); never asked again. The switch itself is
    /// pkp.ini [pkp] online_presence (online.rs), shared with the game's own Settings screen.
    pub online_asked: bool,
    /// Cloud Islands with an online account (experimental; Settings > Game > Online). On: the game is pointed at the Cloud Islands
    /// server, Home has the account chip and the sign-in screen, and the account gateway runs with the game (cloud_account.rs,
    /// cloud_signin.rs). Off unless the player switches it on; off, the launcher is as it was without them. Switching it off keeps
    /// the sign-in (the device folder).
    pub cloud_islands: bool,
    /// The player pressed Skip on the sign-in screen the launcher starts on while this device is signed out (pages/welcome.js,
    /// cloud-signin.js): it is not opened by itself again until the next sign-in or sign-out clears this.
    pub signin_skipped: bool,
    /// The name online.rs sends; empty (the default): anonymous. The profile's nickname is never sent.
    pub online_name: String,
    /// Random, made the first time online presence starts; with the profile uid it makes the online ID (online.rs token_of). Only
    /// "Reset my online ID" changes it, by emptying it.
    pub online_salt: String,
    /// Set up with fewer cores at idle priority (preflight.rs jobs_for)
    pub gentle_build: bool,
    /// "Optimized build" on the Set up page (gamebuild::Options): profile-guided, made once on this PC. Off unless the player switches it on.
    pub optimized_build: bool,
    /// "Tune for this CPU" on the Set up page (gamebuild::Options): the build runs only on this processor. Off unless the player switches it on.
    pub tune_cpu: bool,
    /// A new setup keeps its translated shaders as ~99,000 loose files (the old storage) instead of the shader archive. Only read when
    /// a setup starts with no translated shader yet (shaders.rs Job::compact). Loose storage is on its way out.
    pub loose_shaders: bool,
    /// Where the window was last time, on a desktop screen (logical pixels); none: the default size, centred
    pub window: Option<WindowPlace>,
    /// Which releases the launcher offers: "stable" (the default) or "experimental" (the prereleases, each a feature test). releases.rs
    /// Channel. The retired "testing" reads as "stable" (`migrate`).
    pub channel: String,
    /// The version the player picked next to Play (a release tag, "v0.15.1"). On Stable, empty is Latest: the Update button offers the
    /// newest release; a picked version is kept and no update is offered. On Experimental it is the prerelease the player picked; empty
    /// until they pick one, and Experimental never offers an update either way. Written by the page, before the install it starts; it
    /// counts only while it names the running version (update_cmds.rs follows_latest), so an install that never finished leaves Latest.
    pub picked_version: String,
    /// Once per launcher start, update the installed mods from the mod hub (mods_update.rs). Off unless the player switches it on.
    pub mods_auto_update: bool,
    /// The player unlocked the Community Achievements mod (mods_lock.rs): it may be switched off or removed, and the launcher no longer
    /// installs or switches it on by itself. Locked unless the player unlocks it.
    pub achievements_unlocked: bool,
    /// The player unlocked the mod's sharing setting (mods_lock.rs): it may be switched off. Locked unless the player unlocks it.
    pub achievements_sharing_unlocked: bool,
    /// This PC's own mod ratings (ratings.rs), by the hub's ratings key: 1 up, -1 down; a vote taken back is removed. Kept only after
    /// the hub took it, for the buttons; the machine's, like the id it was sent with (machine_id.rs).
    pub mod_votes: std::collections::BTreeMap<String, i8>,
    /// The install folder whose first start under the launcher's new file name already ran (rename_migrate.rs); empty: none yet. A folder,
    /// not a yes/no, because every install on the machine shares this file.
    pub renamed_in: String,
    // Retired keys an older launcher.json may still hold are skipped (serde ignores unknown fields): `logo` and `icon` (the logo and
    // icon choice, removed with the Classic look).
    /// The player's own theme (themes.rs): `<pack folder>/<theme id>`. Empty: one of the launcher's own looks (the page keeps which in
    /// localStorage). Rust reads it for the icon and the Steam pictures a theme changes; the page for the colours and pictures.
    pub theme: String,
    /// Which game the launcher shows (src/games.js): "recompia" or "coop". Empty (an older launcher.json): "recompia". Only the pages
    /// read it; both games are the same install, build and shaders.
    pub game: String,
    /// Crest's own options (crest_cmds.rs), under a key of their own. Set only by Crest's commands: a page's copy never changes them.
    pub crest: CrestOptions,
    /// Saved World Server (co-op v3) join list: name, address, port and optional password. Kept in launcher.json, never in pkp.ini.
    pub world_servers: Vec<WorldServerEntry>,
    /// Last-used World Server host settings on this PC (world folder, port, password, max players, connection mode).
    pub world_host: WorldHostConfig,
    /// Shows co-op (Recompia: Co-op and the Link Play page) in a stable release, which hides them (src/games.js applyCoopShown). Only
    /// written by hand, for testers; other builds always show co-op.
    pub show_coop: bool,
}

/// One saved server in the launcher's World Server join list (launcher.json `world_servers`).
#[derive(Serialize, Deserialize, Clone, Default, Debug, PartialEq)]
#[serde(default)]
pub struct WorldServerEntry {
    pub id: String,
    pub name: String,
    pub address: String,
    pub port: u16,
    pub password: String,
    pub relay: String,
    pub server_id: String,
}

/// Host settings for running a World Server on this PC (launcher.json `world_host`).
#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
#[serde(default)]
pub struct WorldHostConfig {
    pub world_dir: String,
    pub port: u16,
    pub password: String,
    pub max_players: u8,
    /// "relay" (default) or "direct" (opt-in under Advanced).
    pub mode: String,
    pub relay: String,
    pub server_id: String,
}

impl Default for WorldHostConfig {
    fn default() -> Self {
        Self {
            world_dir: String::new(),
            port: 47620,
            password: String::new(),
            max_players: 4,
            mode: "relay".to_string(),
            relay: String::new(),
            server_id: String::new(),
        }
    }
}

/// launcher.json `crest`.
#[derive(Serialize, Deserialize, Clone, Default, Debug, PartialEq)]
#[serde(default)]
pub struct CrestOptions {
    /// The player's game files for Crest: a .nup, or a folder dump (read while the game plays, so it stays where it is). Empty: not
    /// chosen yet.
    pub dump: String,
}

#[derive(Serialize, Deserialize, Clone, Copy, Debug, PartialEq)]
pub struct WindowPlace {
    pub x: f64,
    pub y: f64,
    pub width: f64,
    pub height: f64,
}

impl Config {
    /// What Set up and the update build with, and what a finished build is checked against. "Optimized build" counts only where
    /// this package carries its tools (gamebuild::can_optimize): a switch saved in another install, or kept from a package that had
    /// them, must not make every Set up fail.
    pub fn build_options(&self) -> crate::gamebuild::Options {
        self.build_options_for(&crate::paths::game_dir_of(self))
    }

    pub fn build_options_for(&self, game_dir: &Path) -> crate::gamebuild::Options {
        let optimize = self.optimized_build
            && crate::gamebuild::can_optimize(&crate::paths::exe_dir().join("tools"))
            && crate::gamebuild::play_test_note(game_dir).is_empty();
        crate::gamebuild::Options { optimize, tune_cpu: self.tune_cpu }
    }
}

/// The fields that are the active player's once the install has profiles. Everything else (dump, build, window, channel, mods,
/// the online salt) belongs to the machine.
pub const PLAYER_FIELDS: [&str; 7] =
    ["online_name", "discord_presence", "online_asked", "cloud_islands", "signin_skipped", "theme", "achievements_sharing_unlocked"];
/// What a new player takes from the player who was active when it was added; every other player field starts at its default.
const NEW_PLAYER_KEEPS: [&str; 1] = ["theme"];

fn fields_of(cfg: &Config, names: &[&str]) -> Map<String, Value> {
    let Ok(Value::Object(all)) = serde_json::to_value(cfg) else { return Map::new() };
    all.into_iter().filter(|(k, _)| names.contains(&k.as_str())).collect()
}

/// The player fields of `cfg`, as a profile record keeps them.
pub fn player_part(cfg: &Config) -> Map<String, Value> {
    fields_of(cfg, &PLAYER_FIELDS)
}

/// What a player added while `current` is active starts with.
pub fn new_player_part(current: &Config) -> Map<String, Value> {
    fields_of(current, &NEW_PLAYER_KEEPS)
}

/// `cfg` with its player fields from `player`: one missing there, or of another type (a hand edit), is its default.
fn with_player(cfg: Config, player: &Map<String, Value>) -> Config {
    let (Ok(Value::Object(mut all)), Ok(Value::Object(defaults))) = (serde_json::to_value(&cfg), serde_json::to_value(Config::default())) else {
        return cfg;
    };
    for name in PLAYER_FIELDS {
        let default = defaults.get(name).cloned().unwrap_or(Value::Null);
        let value = player.get(name).filter(|v| std::mem::discriminant(*v) == std::mem::discriminant(&default)).cloned();
        all.insert(name.to_string(), value.unwrap_or(default));
    }
    serde_json::from_value(Value::Object(all)).unwrap_or(cfg)
}

/// launcher.json (`raw`) as `game_dir` sees it: with the active player's values over it, or as it is without profiles. A player whose
/// values were not taken over yet (the first profile of a list just made, or every profile of a migrated one, who all shared
/// launcher.json until now) takes launcher.json's own. A player added on the Profiles page starts as `new_player_part` says.
pub fn for_game(raw: Config, game_dir: &Path) -> Config {
    let Some((_, player)) = profile_store::active_launcher(game_dir) else { return raw };
    let player = match player {
        Some(p) => p,
        None => {
            let shared = player_part(&raw);
            if let Err(e) = profile_store::take_over_launcher(game_dir, &shared) {
                eprintln!("profiles: the launcher settings could not be given to the profiles: {e}");
            }
            shared
        }
    };
    with_player(raw, &player)
}

/// What launcher.json gets when `cfg` is saved for `game_dir`: with profiles, the player fields go to the active player's record and
/// launcher.json keeps its own values of them (`stored`, as it is on disk), which the other installs on the machine share.
fn split_for_game(cfg: &Config, stored: &Config, game_dir: &Path) -> Result<Config, String> {
    let Some((id, _)) = profile_store::active_launcher(game_dir) else { return Ok(cfg.clone()) };
    profile_store::set_launcher(game_dir, &id, player_part(cfg))?;
    Ok(with_player(cfg.clone(), &player_part(stored)))
}

pub const APP_IDENTIFIER: &str = "org.pkp-recomp.launcher";
const FILE: &str = "launcher.json";

fn settings_dir<'a>(managed: bool, data: Option<&'a Path>, normal: Option<&'a Path>) -> Option<&'a Path> {
    if managed {
        if let Some(data) = data.filter(|p| !p.as_os_str().is_empty()) {
            return Some(data);
        }
    }
    normal
}

fn seed_config(shared: &Path, target: &Path) -> io::Result<()> {
    match fs::symlink_metadata(target) {
        Ok(_) => return Ok(()),
        Err(e) if e.kind() == io::ErrorKind::NotFound => {}
        Err(e) => return Err(e),
    }
    let bytes = match fs::read(shared) {
        Ok(bytes) => bytes,
        Err(e) if e.kind() == io::ErrorKind::NotFound => return Ok(()),
        Err(e) => return Err(e),
    };
    // Two first starts can race. Only the one that creates the file seeds it.
    let mut dst = match fs::OpenOptions::new().write(true).create_new(true).open(target) {
        Ok(file) => file,
        Err(e) if e.kind() == io::ErrorKind::AlreadyExists => return Ok(()),
        Err(e) => return Err(e),
    };
    let written = dst.write_all(&bytes);
    drop(dst);
    if written.is_err() {
        let _ = fs::remove_file(target);
    }
    written
}

/// Where launcher.json lives, for the window and the command line modes alike: the launcher's config folder, shared by every install
/// on the machine. An install RecompLauncher keeps has its own in RECOMPLAUNCHER_DATA (its docs/DEVELOPERS.md: write to that folder
/// when it is set), so its dump choice and build options are not another install's; it starts as a copy of the shared one.
pub fn config_path_on_disk() -> Result<PathBuf, String> {
    // Tauri's desktop app_config_dir: dirs::config_dir joined with the bundle identifier.
    let normal = dirs::config_dir().map(|dir| dir.join(APP_IDENTIFIER));
    let data = std::env::var_os("RECOMPLAUNCHER_DATA").map(PathBuf::from);
    let dir = settings_dir(crate::managed::by_recomplauncher(), data.as_deref(), normal.as_deref())
        .ok_or("The launcher settings folder could not be found.")?;
    fs::create_dir_all(dir).map_err(|e| format!("cannot create {}: {}", dir.display(), e))?;
    let path = dir.join(FILE);
    if let Some(shared) = normal.as_deref().filter(|shared| *shared != dir) {
        seed_config(&shared.join(FILE), &path).map_err(|e| format!("cannot copy launcher settings to {}: {e}", path.display()))?;
    }
    Ok(path)
}

pub fn config_path(_app: &AppHandle) -> Result<PathBuf, String> {
    config_path_on_disk()
}

/// The game folder the saved settings name (the launcher's own folder when none).
pub fn game_dir(app: &AppHandle) -> PathBuf {
    crate::paths::game_dir_of(&load_config(app))
}

/// A launcher.json that does not read gives the defaults, with the active player's values over them as always: the next save would
/// otherwise give that player the defaults.
pub fn load_config(_app: &AppHandle) -> Config {
    load_config_from_disk().unwrap_or_else(|_| {
        let defaults = Config::default();
        let game_dir = crate::paths::game_dir_of(&defaults);
        for_game(defaults, &game_dir)
    })
}

/// launcher.json, or the defaults when there is none. Err: it exists but cannot be read (the command line modes stop on that;
/// the window starts from the defaults, as it always has).
pub fn load_config_from_disk() -> Result<Config, String> {
    let raw = load_raw()?;
    let game_dir = crate::paths::game_dir_of(&raw);
    Ok(for_game(raw, &game_dir))
}

/// The settings as a command working on `game_dir` sees them (`--play --game`): that install's active player's values.
pub fn load_config_for(game_dir: &Path) -> Result<Config, String> {
    Ok(for_game(load_raw()?, game_dir))
}

/// launcher.json as it is on disk, without a player's values.
fn load_raw() -> Result<Config, String> {
    let path = config_path_on_disk()?;
    match fs::read_to_string(&path) {
        Ok(text) => serde_json::from_str(&text).map(migrate).map_err(|e| format!("Cannot read launcher settings at {}: {e}", path.display())),
        Err(e) if e.kind() == io::ErrorKind::NotFound => Ok(Config::default()),
        Err(e) => Err(format!("Cannot read launcher settings at {}: {e}", path.display())),
    }
}

/// What an older launcher.json means today. The Testing channel is retired: its players are on Stable with Latest (the newest release,
/// updated as before), and pick a prerelease themselves if they want Experimental. The file is rewritten at the next save.
pub fn migrate(mut cfg: Config) -> Config {
    if cfg.channel.trim().eq_ignore_ascii_case("testing") {
        cfg.channel = "stable".into();   // releases.rs Channel::Stable (config.rs is also built into the examples, without releases.rs)
        cfg.picked_version.clear();
    }
    cfg
}

#[tauri::command]
pub fn get_config(app: AppHandle) -> Config {
    load_config(&app)
}

#[tauri::command]
pub fn save_config(app: AppHandle, mut config: Config) -> Result<(), String> {
    let stored = load_config(&app);
    // a page sends the copy it read when it opened: the chosen theme is set only by set_theme (themes_cmds.rs), so an older copy never undoes it
    config.theme = stored.theme;
    // the same for the mod ratings, set only by mods_rate (ratings_cmds.rs)
    config.mod_votes = stored.mod_votes;
    // and Crest's options, set only by crest_set_dump (crest_cmds.rs)
    config.crest = stored.crest;
    // and the testers' co-op switch, written only by hand in launcher.json
    config.show_coop = stored.show_coop;
    // an install RecompLauncher keeps has no Install folder of its own (paths.rs game_dir_of): the one the other installs use stays
    if crate::managed::by_recomplauncher() {
        config.game_dir = stored.game_dir;
    }
    store_config(&app, &config)
}

/// Writes launcher.json (the page's save_config, and a command that changes one option of its own).
pub fn store_config(_app: &AppHandle, config: &Config) -> Result<(), String> {
    store_config_on_disk(config)
}

/// The player fields go to the active player of the install the stored settings name (the one `load_config_from_disk` read them
/// from), when it has profiles. A launcher.json that does not read counts as the defaults here, as at load.
pub fn store_config_on_disk(config: &Config) -> Result<(), String> {
    let stored = load_raw().unwrap_or_default();
    let config = split_for_game(config, &stored, &crate::paths::game_dir_of(&stored))?;
    let text = serde_json::to_string_pretty(&config).map_err(|e| e.to_string())?;
    settings::write_atomic(&config_path_on_disk()?, &text).map_err(|e| format!("cannot save launcher settings: {}", e))
}

/// The install's online salt, made and saved the first time it is needed. None: it could not be saved, so no online ID is used (an ID
/// that changed every run would split one player into many).
pub fn online_salt(app: &AppHandle) -> Option<String> {
    let mut cfg = load_config(app);
    if cfg.online_salt.is_empty() {
        let mut bytes = [0u8; 16];
        pokopia_relay::random::os_random(&mut bytes).ok()?;
        cfg.online_salt = bytes.iter().map(|b| format!("{:02x}", b)).collect();
        save_config(app.clone(), cfg.clone()).ok()?;
    }
    Some(cfg.online_salt)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_a_managed_install_with_a_data_folder_gets_its_own_settings() {
        let normal = Path::new("normal");
        let data = Path::new("managed");
        assert_eq!(settings_dir(false, Some(data), Some(normal)), Some(normal));
        assert_eq!(settings_dir(true, Some(data), Some(normal)), Some(data));
        assert_eq!(settings_dir(true, None, Some(normal)), Some(normal));
        assert_eq!(settings_dir(true, Some(Path::new("")), Some(normal)), Some(normal));
        assert_eq!(settings_dir(true, Some(data), None), Some(data));
    }

    #[test]
    fn managed_settings_are_seeded_without_overwriting_a_later_choice() {
        let dir = std::env::temp_dir().join(format!("recompia-config-seed-{}", std::process::id()));
        fs::create_dir_all(&dir).unwrap();
        let shared = dir.join("shared.json");
        let target = dir.join("managed.json");
        fs::write(&shared, r#"{"dump_dir":"original"}"#).unwrap();
        seed_config(&shared, &target).unwrap();
        assert_eq!(fs::read(&target).unwrap(), fs::read(&shared).unwrap());
        fs::write(&target, r#"{"dump_dir":"managed"}"#).unwrap();
        seed_config(&shared, &target).unwrap();
        assert_eq!(fs::read_to_string(&target).unwrap(), r#"{"dump_dir":"managed"}"#);
        fs::remove_dir_all(dir).unwrap();
    }

    #[test]
    fn the_headless_config_identifier_matches_tauri() {
        let config: serde_json::Value = serde_json::from_str(include_str!("../tauri.conf.json")).unwrap();
        assert_eq!(config["identifier"], APP_IDENTIFIER);
    }

    #[test]
    fn an_old_launcher_json_with_retired_keys_still_loads() {
        let cfg: Config = serde_json::from_str(r#"{"channel":"testing","logo":"classic","icon":"classic"}"#).unwrap();
        assert_eq!(cfg.theme, "", "a launcher.json from before themes has none chosen");
        assert_eq!(cfg.channel, "testing");
        assert_eq!(cfg.picked_version, "", "no version picked: Latest");
        assert!(!cfg.signin_skipped, "a launcher.json from before the sign-in offer has not skipped it");
        assert!(!cfg.cloud_islands, "Cloud Islands are off unless the player switches them on");
    }

    #[test]
    fn the_testing_channel_becomes_stable_latest() {
        let read = |t: &str| migrate(serde_json::from_str::<Config>(t).unwrap());
        for t in [r#"{"channel":"testing"}"#, r#"{"channel":" Testing "}"#, r#"{"channel":"testing","picked_version":"v0.16.0-beta.2"}"#] {
            let cfg = read(t);
            assert_eq!((cfg.channel.as_str(), cfg.picked_version.as_str()), ("stable", ""), "{t}");
        }
        let cfg = read(r#"{"channel":"experimental","picked_version":"v0.16.0-beta.2"}"#);
        assert_eq!((cfg.channel.as_str(), cfg.picked_version.as_str()), ("experimental", "v0.16.0-beta.2"));
        let cfg = read(r#"{"channel":"stable","picked_version":"v0.15.0"}"#);
        assert_eq!((cfg.channel.as_str(), cfg.picked_version.as_str()), ("stable", "v0.15.0"), "a pinned Stable version is kept");
        assert_eq!(read("{}").channel, "", "no channel: Stable, as before");
    }

    fn game_tmp(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("recompia-config-player-{}-{}", tag, std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    fn today() -> Config {
        Config {
            dump_dir: "D:/dump".into(),
            online_name: "Ash".into(),
            discord_presence: true,
            online_asked: true,
            cloud_islands: true,
            signin_skipped: true,
            theme: "pack/blue".into(),
            achievements_sharing_unlocked: true,
            ..Config::default()
        }
    }

    fn json(cfg: &Config) -> String {
        serde_json::to_string(cfg).unwrap()
    }

    #[test]
    fn every_player_field_is_a_launcher_setting() {
        let all = fields_of(&Config::default(), &PLAYER_FIELDS);
        assert_eq!(all.len(), PLAYER_FIELDS.len(), "{:?}", all.keys().collect::<Vec<_>>());
        assert!(NEW_PLAYER_KEEPS.iter().all(|k| PLAYER_FIELDS.contains(k)));
    }

    #[test]
    fn without_profiles_the_settings_are_launcher_json_and_nothing_is_written() {
        let d = game_tmp("none");
        let raw = today();
        assert_eq!(json(&for_game(raw.clone(), &d)), json(&raw));
        let mut changed = raw.clone();
        changed.theme = "other/red".into();
        changed.online_name = "Misty".into();
        assert_eq!(json(&split_for_game(&changed, &raw, &d).unwrap()), json(&changed), "launcher.json gets everything, as before");
        assert_eq!(fs::read_dir(&d).unwrap().count(), 0, "no profiles.json, no profiles folder");
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn each_player_has_their_own_values_and_launcher_json_keeps_its_own() {
        let d = game_tmp("players");
        let raw = today();
        let jake = crate::profiles::add(&d, "Jake").unwrap().profiles.last().unwrap().id.clone();
        // the first player takes today's values; Jake starts as profile_cmds profile_add starts a new player
        let first = for_game(raw.clone(), &d);
        assert_eq!(json(&first), json(&raw));
        profile_store::set_launcher(&d, &jake, new_player_part(&first)).unwrap();
        // a change is the player's: launcher.json keeps its own value, the next load shows the player's
        let mut mine = first.clone();
        mine.online_name = "Ashley".into();
        mine.discord_presence = false;
        mine.dump_dir = "E:/dump".into();
        let written = split_for_game(&mine, &raw, &d).unwrap();
        assert_eq!((written.online_name.as_str(), written.discord_presence, written.dump_dir.as_str()), ("Ash", true, "E:/dump"), "shared fields are saved, player fields stay");
        let again = for_game(written.clone(), &d);
        assert_eq!((again.online_name.as_str(), again.discord_presence, again.dump_dir.as_str()), ("Ashley", false, "E:/dump"));
        // a new player starts from the defaults, with the theme
        crate::profiles::select(&d, &jake).unwrap();
        let j = for_game(written.clone(), &d);
        let expect = Config { dump_dir: "E:/dump".into(), theme: "pack/blue".into(), ..Config::default() };
        assert_eq!(json(&j), json(&expect));
        // switching back brings the first player's values back
        crate::profiles::select(&d, profile_store::DEFAULT_ID).unwrap();
        assert_eq!(for_game(written, &d).online_name, "Ashley");
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn every_profile_of_an_older_list_keeps_todays_values() {
        let d = game_tmp("migrated");
        fs::write(
            d.join(profile_store::FILE),
            r#"{"active":"p00112233","profiles":[{"id":"default","name":"Ash","uid":"","nickname":"Ash","net_uid":""},{"id":"p00112233","name":"Misty","uid":"00112233445566778899aabbccddeeff","nickname":"Misty","net_uid":"aaaabbbbccccddddeeeeffff00001111"}]}"#,
        )
        .unwrap();
        let raw = today();
        assert_eq!(json(&for_game(raw.clone(), &d)), json(&raw), "the active one, Misty, keeps Cloud Islands, Discord, the locks");
        crate::profiles::select(&d, profile_store::DEFAULT_ID).unwrap();
        assert_eq!(json(&for_game(Config::default(), &d)), json(&Config { dump_dir: String::new(), ..raw }), "so does the first");
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn a_hand_edited_player_value_of_the_wrong_type_is_its_default() {
        let mut player = player_part(&today());
        player.insert("discord_presence".into(), Value::String("yes".into()));
        player.remove("online_name");
        let cfg = with_player(today(), &player);
        assert!(!cfg.discord_presence);
        assert_eq!(cfg.online_name, "");
        assert_eq!(cfg.theme, "pack/blue");
    }
}
