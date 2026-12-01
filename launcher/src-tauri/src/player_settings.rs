// SPDX-License-Identifier: GPL-3.0-or-later
//! The active player's own settings files, and which file each key lives in.
//!
//! pkp.ini names them for the active player (profiles::apply_active writes the two keys; without them everything stays in the shared
//! files). Where they are is profile_store.rs's:
//!   `[play] player_controls = profiles/<id>/controls.ini`   the player's part of controls.ini (runtime play_config_io.cpp)
//!   `[play] player_ini = profiles/<id>/player.ini`          the player's [pkp] keys, layered over pkp.ini (runtime config_load_layer)
//! Paths are relative to the game folder. Which keys are the player's comes from the runtime's generated schemas (`scope` per key,
//! `section_scopes` for the sections without key rows: runtime/scripts/gen_settings_doc.ps1), so the launcher routes a key exactly as
//! the game does:
//!   controls.ini   a key's scope, else its section's; `player` keys go to the player's file, `file` ([meta]) is in both, the rest shared
//!   pkp.ini        `[pkp]` keys with scope `player` go to player.ini; every other key and section stays in pkp.ini.
//! Copy, never move: an older release reads the shared files only, so they keep every value they had. Once a player's file is named,
//! the player's keys are read from it alone (the game's rule: game::Info::player_key, and the controls file over the shared one) and
//! written only there; the shared files' copies of them stay as they were and are used only to make a file that is not there yet (a
//! controls file from the shared file's player sections, as the game makes it at its start; player.ini by `migrate_first_player`).

use crate::profile_store::{self as store, CONTROLS, PLAYER_INI};

use crate::ini::Ini;
use crate::settings::{write_atomic, CONTROLS_INI, PKP_INI};
use serde_json::Value;
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::OnceLock;

const CONTROLS_SCHEMA: &str = include_str!("../../../runtime/docs/controls_schema.json");
const PKP_SCHEMA: &str = include_str!("../../../runtime/docs/pkp_ini_schema.json");
/// The game's own section of pkp.ini, the one the generated pkp schema describes.
const GAME_SECTION: &str = "pkp";

/// Whose a key is (the runtime's SettingScope / settings::Scope).
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Scope {
    Pc,
    Player,
    /// every file has its own ([meta] of controls.ini)
    File,
}

impl Scope {
    fn of(word: &str) -> Option<Scope> {
        match word {
            "pc" => Some(Scope::Pc),
            "player" => Some(Scope::Player),
            "file" => Some(Scope::File),
            _ => None,
        }
    }
}

fn schema(text: &'static str, cell: &'static OnceLock<Value>) -> &'static Value {
    cell.get_or_init(|| serde_json::from_str(text).expect("the runtime's generated schema is JSON"))
}
fn controls_schema() -> &'static Value {
    static CELL: OnceLock<Value> = OnceLock::new();
    schema(CONTROLS_SCHEMA, &CELL)
}
fn pkp_schema() -> &'static Value {
    static CELL: OnceLock<Value> = OnceLock::new();
    schema(PKP_SCHEMA, &CELL)
}

/// A key's own scope in a schema, if it has a row.
fn key_scope(schema: &Value, section: &str, key: &str) -> Option<Scope> {
    let sections = schema.get("sections")?.as_array()?;
    let sec = sections.iter().find(|s| s.get("name").and_then(Value::as_str) == Some(section))?;
    let row = sec.get("keys")?.as_array()?.iter().find(|k| k.get("key").and_then(Value::as_str) == Some(key))?;
    Scope::of(row.get("scope")?.as_str()?)
}

/// The scope of a controls.ini key (None: the section as a whole). Names are compared lower case.
pub fn controls_scope(section: &str, key: Option<&str>) -> Scope {
    let (section, key) = (section.to_ascii_lowercase(), key.map(str::to_ascii_lowercase));
    let s = controls_schema();
    if let Some(found) = key.as_deref().and_then(|k| key_scope(s, &section, k)) {
        return found;
    }
    let scopes = s.get("section_scopes").and_then(Value::as_object);
    let word = scopes.and_then(|m| {
        m.get(&section).or_else(|| section.strip_prefix("bindings.").and_then(|_| m.get("bindings.*")))
    });
    word.and_then(Value::as_str).and_then(Scope::of).unwrap_or(Scope::Pc)
}

/// The scope of a pkp.ini key: only the game's own section has player keys.
pub fn pkp_scope(section: &str, key: &str) -> Scope {
    let (section, key) = (section.to_ascii_lowercase(), key.to_ascii_lowercase());
    if section != GAME_SECTION {
        return Scope::Pc;
    }
    match key_scope(pkp_schema(), &section, &key) {
        Some(Scope::Player) => Scope::Player,
        _ => Scope::Pc,
    }
}

/// The player's part of a controls.ini text: the player's sections and keys, and [meta].
pub fn controls_player_part(ini: &Ini) -> Ini {
    ini.filtered(|s, k| !s.is_empty() && matches!(controls_scope(s, k), Scope::Player | Scope::File))
}

/// The shared part of a controls.ini text: everything but the player's sections and keys.
pub fn controls_shared_part(ini: &Ini) -> Ini {
    ini.filtered(|s, k| s.is_empty() || controls_scope(s, k) != Scope::Player)
}

fn pkp_player_part(ini: &Ini) -> Ini {
    ini.filtered(|s, k| k.is_some_and(|k| pkp_scope(s, k) == Scope::Player))
}

/// pkp.ini without the player's keys: what the game reads from it while a player's file is named.
fn pkp_shared_part(ini: &Ini) -> Ini {
    ini.filtered(|s, k| k.map_or(true, |k| pkp_scope(s, k) != Scope::Player))
}

// ---- the files --------------------------------------------------------------------------------------------------------------------

/// The active player's files named in pkp.ini (None: not named, so the shared file holds those keys).
#[derive(Debug, Default, PartialEq)]
pub struct Files {
    pub controls: Option<PathBuf>,
    pub ini: Option<PathBuf>,
}

fn read(path: &Path) -> Option<Ini> {
    fs::read(path).ok().map(|b| Ini::parse(&String::from_utf8_lossy(&b)))
}

fn under(dir: &Path, value: Option<String>) -> Option<PathBuf> {
    let v = value?;
    let v = v.trim();
    if v.is_empty() {
        return None;
    }
    let p = Path::new(v);
    Some(if p.is_absolute() { p.to_path_buf() } else { dir.join(p) })
}

/// The files pkp.ini names. A player_controls naming the shared controls.ini itself is no second file (as in the game).
pub fn files(dir: &Path) -> Files {
    let Some(pkp) = read(&dir.join(PKP_INI)) else { return Files::default() };
    let controls = under(dir, pkp.get("play", "player_controls")).filter(|p| !same_file(p, &dir.join(CONTROLS_INI)));
    Files { controls, ini: under(dir, pkp.get("play", "player_ini")) }
}

fn same_file(a: &Path, b: &Path) -> bool {
    match (fs::canonicalize(a), fs::canonicalize(b)) {
        (Ok(a), Ok(b)) => a == b,
        _ => a == b,
    }
}

/// pkp.ini as the game reads it (env aside). With a player's file named: pkp.ini without the player's keys, and the player's file over
/// it (a player key it lacks reads its default, as in the game, whatever pkp.ini still holds of it). Without one: pkp.ini as it is.
pub fn effective_pkp(dir: &Path) -> Option<Ini> {
    let shared = read(&dir.join(PKP_INI));
    let Some(layer_path) = files(dir).ini else { return shared };
    let shared = shared.map(|s| pkp_shared_part(&s));
    match (shared, read(&layer_path)) {
        (Some(s), Some(l)) => Some(s.joined(&l)),
        (s, l) => s.or(l),
    }
}

/// controls.ini as the game reads it: the shared file's part with the player's part over it (from the player's file, or from the
/// shared file while the player's is not there yet). None: there is no shared controls.ini yet.
pub fn effective_controls(dir: &Path) -> Option<Ini> {
    let shared = read(&dir.join(CONTROLS_INI))?;
    let Some(player) = files(dir).controls.and_then(|p| read(&p)) else { return Some(shared) };
    Some(controls_shared_part(&shared).joined(&controls_player_part(&player)))
}

/// The player's controls file, made from the shared file's player part when it is not there yet. Err: no shared controls.ini either.
fn player_controls_or_made(dir: &Path, path: &Path) -> Result<Ini, String> {
    if let Some(i) = read(path) {
        return Ok(i);
    }
    let shared = read(&dir.join(CONTROLS_INI))
        .ok_or_else(|| format!("{} does not exist yet. Start the game once so it creates it.", CONTROLS_INI))?;
    Ok(controls_player_part(&shared))
}

/// Where an edit of `file` ("pkp" / "controls") `[section] key` goes: the player's file, or None for the shared file.
pub fn route(files: &Files, file: &str, section: &str, key: &str) -> Option<PathBuf> {
    match file {
        "pkp" if pkp_scope(section, key) == Scope::Player => files.ini.clone(),
        "controls" if controls_scope(section, Some(key)) == Scope::Player => files.controls.clone(),
        _ => None,
    }
}

/// Applies `[section] key = value` edits to a player's file of `file`, creating it when missing (player.ini empty, controls from the
/// shared file's player part).
pub fn apply_to(dir: &Path, file: &str, path: &Path, edits: &[(&str, &str, &str)]) -> Result<(), String> {
    let mut ini = match file {
        "controls" => player_controls_or_made(dir, path)?,
        _ => read(path).unwrap_or_else(Ini::empty),
    };
    for (s, k, v) in edits {
        ini.set(s, k, v);
    }
    write_new(path, &ini)
}

fn write_new(path: &Path, ini: &Ini) -> Result<(), String> {
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|e| format!("Cannot create {}: {e}", parent.display()))?;
    }
    write_atomic(path, &ini.to_text())
}

// ---- for the profiles code ----------------------------------------------------------------------------------------------------------

/// Whether player `id` has its player.ini: a player who has one is past `seed_new_player` or `migrate_first_player`.
pub fn has_player_ini(game_dir: &Path, id: &str) -> bool {
    game_dir.join(store::rel(id, PLAYER_INI)).exists()
}

/// A new player `to_id` starts with the controls of player `from_id` (bindings, mouse, pad, prompts, timing, tweaks; from the shared
/// controls.ini while `from_id` has no file of its own) and an empty player.ini, so every [pkp] key, every extra included, reads its
/// default (the game reads none of them from pkp.ini once player.ini is named). A file `to_id` already has is kept. No controls.ini
/// yet: the game makes the controls file at its first start.
pub fn seed_new_player(game_dir: &Path, from_id: &str, to_id: &str) -> Result<(), String> {
    let ini = game_dir.join(store::rel(to_id, PLAYER_INI));
    if !ini.exists() {
        write_new(&ini, &Ini::empty())?;
    }
    let dest = game_dir.join(store::rel(to_id, CONTROLS));
    if dest.exists() {
        return Ok(());
    }
    let source = read(&game_dir.join(store::rel(from_id, CONTROLS))).or_else(|| read(&game_dir.join(CONTROLS_INI)));
    match source {
        Some(src) => write_new(&dest, &controls_player_part(&src)),
        None => Ok(()),
    }
}

/// A player who played before the files were split (the first profile, and every profile of a version 1 list: they all shared the
/// shared files) gets copies of the player keys the shared files hold: pkp.ini's player [pkp] keys become its player.ini (empty when
/// there are none), controls.ini's player sections its controls file. Copies only: pkp.ini and controls.ini are not changed, so an older
/// release still reads every value there. A file the player already has is kept as it is, so running it again changes nothing. Done
/// before pkp.ini names the files (profiles::apply_active), so the game never reads the player's keys from a file that misses them.
pub fn migrate_first_player(game_dir: &Path, id: &str) -> Result<(), String> {
    let ini = game_dir.join(store::rel(id, PLAYER_INI));
    if !ini.exists() {
        let copied = read(&game_dir.join(PKP_INI)).map(|pkp| pkp_player_part(&pkp)).unwrap_or_else(Ini::empty);
        write_new(&ini, &copied)?;
    }
    let controls = game_dir.join(store::rel(id, CONTROLS));
    if !controls.exists() {
        if let Some(shared) = read(&game_dir.join(CONTROLS_INI)) {
            write_new(&controls, &controls_player_part(&shared))?;
        }
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("pkp-player-settings-{}-{}", name, std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    const CONTROLS: &str = "# Recompia, play mode: controls and display.\n\n[meta]\ndefaults_rev = 7\n\n[mouse]\nyaw = 0.001\n\n\
                            [pad]\ndeadzone = 0.2\ncontroller = 2\n\n[display]\nvsync = 1\n\n[tweaks]\nlanguage = French\n\n\
                            [switch]\nbtn_a = A\n\n[bindings.play]\nMouse1 = btn_zr\n; = btn_x\n[ = btn_y\n";

    #[test]
    fn scopes_come_from_the_generated_schemas() {
        assert_eq!(controls_scope("mouse", Some("yaw")), Scope::Player);
        assert_eq!(controls_scope("pad", Some("deadzone")), Scope::Player);
        assert_eq!(controls_scope("pad", Some("controller")), Scope::Pc);
        assert_eq!(controls_scope("display", Some("vsync")), Scope::Pc);
        assert_eq!(controls_scope("meta", Some("defaults_rev")), Scope::File);
        assert_eq!(controls_scope("padmap", Some("south")), Scope::Player);
        assert_eq!(controls_scope("switch", None), Scope::Player);
        assert_eq!(controls_scope("Bindings.Play", Some("mouse1")), Scope::Player);
        assert_eq!(controls_scope("aim", None), Scope::Pc, "a retired or unknown section stays shared");
        assert_eq!(pkp_scope("pkp", "camera_aim"), Scope::Player);
        assert_eq!(pkp_scope("pkp", "box_tabs"), Scope::Player, "an opt-in mod is the player's too");
        assert_eq!(pkp_scope("pkp", "online_presence"), Scope::Player);
        assert_eq!(pkp_scope("pkp", "render_override"), Scope::Pc);
        assert_eq!(pkp_scope("net", "mode"), Scope::Pc);
        assert_eq!(pkp_scope("play", "player_ini"), Scope::Pc);
    }

    #[test]
    fn controls_split_into_the_two_parts() {
        let ini = Ini::parse(CONTROLS);
        let player = controls_player_part(&ini).to_text();
        let shared = controls_shared_part(&ini).to_text();
        for line in ["defaults_rev = 7", "yaw = 0.001", "deadzone = 0.2", "language = French", "btn_a = A", "Mouse1 = btn_zr", "; = btn_x", "[ = btn_y"] {
            assert!(player.contains(line), "player part has {line}");
        }
        for line in ["controller = 2", "vsync = 1", "yaw", "Mouse1", "[bindings.play]", "language"] {
            assert_eq!(shared.contains(line), line == "controller = 2" || line == "vsync = 1", "shared part and {line}");
        }
        assert!(shared.contains("defaults_rev = 7") && shared.starts_with("# Recompia"), "[meta] and the header comment stay shared");
        assert!(!player.contains("controller") && !player.contains("[display]"));
    }

    fn game(name: &str) -> PathBuf {
        let d = temp(name);
        fs::write(d.join(PKP_INI), "[fs]\nexefs = exefs\n[pkp]\ncamera_aim = 0\nrender_override = 0\nonline_presence = 1\n\
                                    [play]\nplayer_controls = profiles/p1/controls.ini\nplayer_ini = profiles/p1/player.ini\n").unwrap();
        fs::write(d.join(CONTROLS_INI), CONTROLS).unwrap();
        d
    }

    // (CONTROLS is the test's controls.ini text here)
    fn ini_of(d: &Path, id: &str) -> PathBuf {
        d.join(store::rel(id, store::PLAYER_INI))
    }
    fn controls_of(d: &Path, id: &str) -> PathBuf {
        d.join(store::rel(id, store::CONTROLS))
    }

    #[test]
    fn the_first_player_gets_copies_and_the_shared_files_stay_as_they_were() {
        let d = game("migrate");
        let (pkp_before, controls_before) = (fs::read(d.join(PKP_INI)).unwrap(), fs::read(d.join(CONTROLS_INI)).unwrap());
        migrate_first_player(&d, "p1").unwrap();
        let layer = read(&ini_of(&d, "p1")).unwrap();
        assert_eq!(layer.get("pkp", "camera_aim").as_deref(), Some("0"), "the player's own choice goes with them");
        assert_eq!(layer.get("pkp", "online_presence").as_deref(), Some("1"));
        assert_eq!(layer.get("pkp", "render_override"), None);
        assert_eq!(fs::read(d.join(PKP_INI)).unwrap(), pkp_before, "copy, never move: an older release reads pkp.ini");
        let mine = read(&controls_of(&d, "p1")).unwrap();
        assert_eq!(mine.get("mouse", "yaw").as_deref(), Some("0.001"));
        assert_eq!(mine.get("meta", "defaults_rev").as_deref(), Some("7"));
        assert_eq!(fs::read(d.join(CONTROLS_INI)).unwrap(), controls_before, "controls.ini keeps its player sections");
        // a second run changes nothing, also after the player changed a value
        fs::write(ini_of(&d, "p1"), "[pkp]\ncamera_aim = 1\n").unwrap();
        let before = (fs::read(ini_of(&d, "p1")).unwrap(), fs::read(controls_of(&d, "p1")).unwrap());
        migrate_first_player(&d, "p1").unwrap();
        assert_eq!(before, (fs::read(ini_of(&d, "p1")).unwrap(), fs::read(controls_of(&d, "p1")).unwrap()));
        assert_eq!(fs::read(d.join(PKP_INI)).unwrap(), pkp_before);
        // no player key in pkp.ini: an empty player.ini all the same, so the game can be pointed at it
        let e = temp("migrate-none");
        fs::write(e.join(PKP_INI), "[fs]\nexefs = exefs\n").unwrap();
        migrate_first_player(&e, "p1").unwrap();
        assert_eq!(fs::read_to_string(ini_of(&e, "p1")).unwrap().trim(), "");
        assert!(!controls_of(&e, "p1").exists(), "no controls.ini yet: the game makes the player's file at its start");
        let _ = fs::remove_dir_all(&d);
        let _ = fs::remove_dir_all(&e);
    }

    #[test]
    fn a_new_player_copies_only_the_controls() {
        let d = game("seed");
        migrate_first_player(&d, "p1").unwrap();
        seed_new_player(&d, "p1", "p2").unwrap();
        let theirs = read(&controls_of(&d, "p2")).unwrap();
        assert_eq!(theirs.get("mouse", "yaw").as_deref(), Some("0.001"));
        assert_eq!(theirs.get("bindings.play", "Mouse1").as_deref(), Some("btn_zr"));
        assert_eq!(theirs.get("display", "vsync"), None);
        assert_eq!(fs::read_to_string(ini_of(&d, "p2")).unwrap().trim(), "", "no [pkp] key: every extra reads its ON default");
        assert!(has_player_ini(&d, "p2"));
        // a player who has controls keeps them
        fs::write(controls_of(&d, "p2"), "[mouse]\nyaw = 0.5\n").unwrap();
        seed_new_player(&d, "p1", "p2").unwrap();
        assert_eq!(read(&controls_of(&d, "p2")).unwrap().get("mouse", "yaw").as_deref(), Some("0.5"));
        // before any migration a new player copies the shared file's player part
        let e = game("seed-shared");
        seed_new_player(&e, "p1", "p3").unwrap();
        assert_eq!(read(&controls_of(&e, "p3")).unwrap().get("tweaks", "language").as_deref(), Some("French"));
        let _ = fs::remove_dir_all(&d);
        let _ = fs::remove_dir_all(&e);
    }

    #[test]
    fn readings_layer_the_player_over_the_shared_files() {
        let d = game("read");
        migrate_first_player(&d, "p1").unwrap();
        fs::write(ini_of(&d, "p1"), "[pkp]\ncamera_aim = 1\n").unwrap();
        let pkp = effective_pkp(&d).unwrap();
        assert_eq!(pkp.get("pkp", "camera_aim").as_deref(), Some("1"));
        assert_eq!(pkp.get("pkp", "online_presence"), None, "a player key the player's file lacks reads its default, not pkp.ini's copy");
        assert_eq!(pkp.get("pkp", "render_override").as_deref(), Some("0"));
        assert_eq!(pkp.get("fs", "exefs").as_deref(), Some("exefs"));
        // the player's file not there (yet): still none of pkp.ini's player keys
        fs::remove_file(ini_of(&d, "p1")).unwrap();
        assert_eq!(effective_pkp(&d).unwrap().get("pkp", "camera_aim"), None);
        fs::write(controls_of(&d, "p1"), "[mouse]\nyaw = 0.5\n").unwrap();
        let controls = effective_controls(&d).unwrap();
        assert_eq!(controls.get("mouse", "yaw").as_deref(), Some("0.5"), "the player's sections come from the player's file alone");
        assert_eq!(controls.get("pad", "controller").as_deref(), Some("2"));
        assert_eq!(controls.get("display", "vsync").as_deref(), Some("1"));
        // no pointers: the shared files as they are
        let e = temp("read-plain");
        fs::write(e.join(PKP_INI), "[pkp]\ncamera_aim = 0\n").unwrap();
        fs::write(e.join(CONTROLS_INI), CONTROLS).unwrap();
        assert_eq!(files(&e), Files::default());
        assert_eq!(effective_controls(&e).unwrap().to_text(), CONTROLS);
        let _ = fs::remove_dir_all(&d);
        let _ = fs::remove_dir_all(&e);
    }
}
