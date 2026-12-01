// SPDX-License-Identifier: GPL-3.0-or-later
//! Where the profiles live on disk (#282, PROFILES-PLAN 3.1). profiles.rs holds the list logic (add, rename, remove, select); this file
//! owns the layout, and everything else asks it for paths:
//!
//!   <game>/profiles.json                 { version: 2, active, order: [ids], profiles: [...] }: the list
//!   <game>/profiles/<id>/profile.json    { id, name, uid, nickname, net_uid, launcher: {...} }: one player
//!   <game>/profiles/<id>/controls.ini    the player's controls, <game>/profiles/<id>/player.ini the player keys of pkp.ini (their
//!                                        content belongs to the runtime and player_settings.rs; pkp.ini [play] names them,
//!                                        profiles::apply_active; `rel` gives their names)
//!
//! profiles.json also keeps version 1's fields (`active` and `profiles`, each player's id, name, uid, nickname and Link Play uid),
//! rewritten from the records at every save, so an older launcher still reads the list (it ignores `version` and `order`). The records
//! are the truth for this one: it never reads `profiles` of a version 2 file. A list an older launcher wrote back has no `version` and is
//! migrated again, its records' launcher values kept.
//!
//! `launcher` holds the player's own launcher.json values (config.rs PLAYER_FIELDS); absent (`None`): not taken over yet, which
//! config.rs does at its next load (launcher.json's values, which every profile shared until then). Without profiles.json nothing here is read or written, and a folder is never removed with its
//! profile. Built into the examples with config.rs, so it uses only fsutil, ini, paths and settings.
//!
//! Version 1 (0.8.0 to this one) kept every player's record in profiles.json. The first load migrates it: the records are written
//! first, then profiles.json is replaced in one rename, so a cut-off migration leaves version 1 in place and runs again.

use serde::{Deserialize, Serialize};
use serde_json::{Map, Value};
use std::fs;
use std::path::{Path, PathBuf};

use crate::ini::Ini;
use crate::settings::{write_atomic, PKP_INI};

pub const FILE: &str = "profiles.json";
pub const DIR: &str = "profiles";
pub const RECORD: &str = "profile.json";
/// The player's controls and player keys (PROFILES-PLAN 3.2, 3.3), named in pkp.ini [play] by profiles::apply_active.
pub const CONTROLS: &str = "controls.ini";
pub const PLAYER_INI: &str = "player.ini";
pub const DEFAULT_ID: &str = "default";
const VERSION: u32 = 2;
/// The runtime's built-in user (saveimport.rs DEFAULT_UID): a new profile must never get it.
const BUILT_IN_UID: &str = "000000000000000141434e4852656370";
/// The runtime's install Link Play uid (runtime/src/services/ldn_native.cpp coop_uid_load), in the save folder.
const COOP_UID_FILE: &str = "coop-uid.txt";
/// A profile name has at most 24 characters (profiles::clean_name).
pub const MAX_NAME: usize = 24;
/// The runtime's own default nickname (games/pkp/core/pkp_core.cpp): what the game is told when pkp.ini names nobody.
pub const DEFAULT_NICKNAME: &str = "Player";

/// One player as the pages and the list logic see it. The launcher values stay on disk (`Record`).
#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
pub struct Profile {
    pub id: String,
    pub name: String,
    /// [account] uid: 32 hex digits, or empty for the runtime's built-in user
    pub uid: String,
    /// [account] nickname, empty for the runtime's default
    pub nickname: String,
    /// [net] uid (Link Play identity): 32 hex digits. Empty only before the first write, which gives it one (`own_net_uid`).
    pub net_uid: String,
}

#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
pub struct Store {
    pub active: String,
    pub profiles: Vec<Profile>,
}

impl Store {
    pub fn get(&self, id: &str) -> Option<&Profile> {
        self.profiles.iter().find(|p| p.id == id)
    }
    pub fn active_profile(&self) -> &Profile {
        self.get(&self.active).unwrap_or(&self.profiles[0])
    }
}

/// profiles.json, version 2, with version 1's list beside it for an older launcher (never read here).
#[derive(Serialize, Deserialize)]
struct Index {
    version: u32,
    active: String,
    order: Vec<String>,
    #[serde(default, skip_deserializing)]
    profiles: Vec<Profile>,
}

/// profiles/<id>/profile.json.
#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
struct Record {
    #[serde(flatten)]
    profile: Profile,
    #[serde(default, skip_serializing_if = "Option::is_none")]
    launcher: Option<Map<String, Value>>,
}

/// What profiles.json holds.
enum Found {
    Missing,
    /// does not read or parse, or names no profile that reads (`keep_damaged` copies it aside before it is replaced)
    Damaged,
    V1(Store),
    V2(Index, Vec<Record>),
}

/// True when the player has made profiles (profiles.json exists).
pub fn exists(dir: &Path) -> bool {
    dir.join(FILE).is_file()
}

/// A profile's folder.
pub fn folder(dir: &Path, id: &str) -> PathBuf {
    dir.join(DIR).join(id)
}

/// `file` of profile `id` relative to the game folder, with forward slashes (as pkp.ini names it).
pub fn rel(id: &str, file: &str) -> String {
    format!("{}/{}/{}", DIR, id, file)
}

fn record_path(dir: &Path, id: &str) -> PathBuf {
    folder(dir, id).join(RECORD)
}

/// An id that can be a folder name on every OS: letters, digits, `-` and `_`. profiles::add makes `p` and 8 hex digits; a hand-edited
/// version 1 file may hold anything, and such an id gets a new one at migration.
pub fn safe_id(id: &str) -> bool {
    !id.is_empty() && id.len() <= 64 && id.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-' || b == b'_')
}

fn read_record(dir: &Path, id: &str) -> Option<Record> {
    if !safe_id(id) {
        return None;
    }
    let text = fs::read_to_string(record_path(dir, id)).ok()?;
    let mut r: Record = serde_json::from_str(&text).ok()?;
    r.profile.id = id.to_string(); // the folder is the id
    Some(r)
}

fn find(dir: &Path) -> Found {
    let path = dir.join(FILE);
    if !path.is_file() {
        return Found::Missing;
    }
    let Some(value) = fs::read_to_string(&path).ok().and_then(|t| serde_json::from_str::<Value>(&t).ok()) else { return Found::Damaged };
    if value.get("version").is_some() {
        let Ok(index) = serde_json::from_value::<Index>(value) else { return Found::Damaged };
        // a record that does not read is left out of the list (and its folder alone); with none left, the list is damaged
        let records: Vec<Record> = index
            .order
            .iter()
            .filter_map(|id| {
                let r = read_record(dir, id);
                if r.is_none() {
                    eprintln!("profiles: {} of profile {:?} is missing or does not read; the profile is left out.", RECORD, id);
                }
                r
            })
            .collect();
        return if index.version == VERSION && !records.is_empty() { Found::V2(index, records) } else { Found::Damaged };
    }
    match serde_json::from_value::<Store>(value) {
        Ok(s) if !s.profiles.is_empty() => Found::V1(s),
        _ => Found::Damaged,
    }
}

fn load_ini(dir: &Path) -> Ini {
    fs::read(dir.join(PKP_INI)).map(|b| Ini::parse(&String::from_utf8_lossy(&b))).unwrap_or_else(|_| Ini::empty())
}

/// The profile that stands for what pkp.ini holds now: the existing save.
fn default_profile(dir: &Path) -> Profile {
    let ini = load_ini(dir);
    let get = |s: &str, k: &str| ini.get(s, k).unwrap_or_default().trim().to_string();
    // the runtime's own default nickname (an empty key would give the game an empty name)
    let nickname = Some(get("account", "nickname")).filter(|n| !n.is_empty()).unwrap_or_else(|| DEFAULT_NICKNAME.into());
    Profile { id: DEFAULT_ID.into(), name: nickname.chars().take(MAX_NAME).collect(), uid: get("account", "uid"), nickname, net_uid: get("net", "uid") }
}

/// The stored profiles, or the one default profile when there is none yet (nothing is written then). A version 1 file is migrated
/// here (`migrate`); if that cannot be written, its profiles are used as they are and the migration runs again at the next load.
pub fn load(dir: &Path) -> Store {
    match find(dir) {
        Found::V2(index, records) => Store { active: index.active, profiles: records.into_iter().map(|r| r.profile).collect() },
        Found::V1(mut s) => match migrate(dir, &mut s) {
            Ok(()) => s,
            Err(e) => {
                eprintln!("profiles: the move to one folder per profile failed ({}); profiles.json stays as it was.", e);
                s
            }
        },
        Found::Missing | Found::Damaged => Store { active: DEFAULT_ID.into(), profiles: vec![default_profile(dir)] },
    }
}

/// Version 1 to 2: an id that cannot be a folder name gets a new one, every player gets a folder with its record (launcher values
/// not taken over yet), and the default its own Link Play uid. Then profiles.json is replaced.
fn migrate(dir: &Path, s: &mut Store) -> Result<(), String> {
    for i in 0..s.profiles.len() {
        if !safe_id(&s.profiles[i].id) || s.profiles[..i].iter().any(|p| p.id == s.profiles[i].id) {
            let taken: Vec<&str> = s.profiles.iter().flat_map(|p| [p.uid.as_str(), p.net_uid.as_str()]).collect();
            let id = format!("p{}", &new_uid(&taken)?[..8]);
            eprintln!("profiles: profile {:?} gets the id {} (its old one cannot be a folder name).", s.profiles[i].id, id);
            if s.active == s.profiles[i].id {
                s.active = id.clone();
            }
            s.profiles[i].id = id;
        }
    }
    save(dir, s)?;
    eprintln!("profiles: moved {} profile(s) to {}/<id>/{}.", s.profiles.len(), DIR, RECORD);
    Ok(())
}

/// A profiles.json that `load` would not use. Reading it falls back to the default profile; writing over it would lose the names and
/// ids that tie each profile to its save.
fn is_damaged(dir: &Path) -> bool {
    matches!(find(dir), Found::Damaged)
}

/// Copies a damaged profiles.json aside (`profiles.json.damaged-<date-time>`, never an existing name) before it is replaced.
fn keep_damaged(dir: &Path) -> Result<(), String> {
    if !is_damaged(dir) {
        return Ok(());
    }
    let path = dir.join(FILE);
    let stamp = crate::fsutil::file_stamp();
    let target = (0..1000)
        .map(|i| dir.join(if i == 0 { format!("{}.damaged-{}", FILE, stamp) } else { format!("{}.damaged-{}-{}", FILE, stamp, i + 1) }))
        .find(|p| !p.exists())
        .ok_or("Too many damaged copies of profiles.json.")?;
    fs::copy(&path, &target).map_err(|e| format!("profiles.json is damaged and could not be copied aside ({}), so nothing was changed.", e))?;
    eprintln!("profiles.json was damaged: a copy is kept as {}.", target.display());
    Ok(())
}

fn write_json<T: Serialize>(path: &Path, v: &T) -> Result<(), String> {
    let text = serde_json::to_string_pretty(v).map_err(|e| e.to_string())?;
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|e| format!("cannot create {}: {}", parent.display(), e))?;
    }
    write_atomic(path, &text)
}

/// Writes the list: each profile's record (its launcher values kept; a profile without a Link Play uid gets one first), then
/// profiles.json. A record that would not change is not rewritten.
pub fn save(dir: &Path, s: &mut Store) -> Result<(), String> {
    keep_damaged(dir)?;
    for i in 0..s.profiles.len() {
        if s.profiles[i].net_uid.trim().is_empty() {
            let taken: Vec<&str> = s.profiles.iter().flat_map(|p| [p.uid.as_str(), p.net_uid.as_str()]).collect();
            s.profiles[i].net_uid = own_net_uid(dir, &taken)?;
        }
        let p = &s.profiles[i];
        if !safe_id(&p.id) {
            return Err(format!("The profile id {:?} cannot be a folder name.", p.id));
        }
        let old = read_record(dir, &p.id);
        let record = Record { profile: p.clone(), launcher: old.as_ref().and_then(|r| r.launcher.clone()) };
        if old.as_ref() != Some(&record) {
            write_json(&record_path(dir, &p.id), &record)?;
        }
    }
    let order = s.profiles.iter().map(|p| p.id.clone()).collect();
    let index = Index { version: VERSION, active: s.active.clone(), order, profiles: s.profiles.clone() };
    write_json(&dir.join(FILE), &index)
}

/// The Link Play uid a profile without one gets: the install's own (coop-uid.txt in the save folder, which the runtime used for it
/// until now, so the default profile keeps its identity), else a new one.
fn own_net_uid(dir: &Path, taken: &[&str]) -> Result<String, String> {
    let file = crate::paths::save_dir(dir).join(COOP_UID_FILE);
    let own = fs::read_to_string(file).unwrap_or_default().trim_end_matches(['\r', '\n', ' ']).to_string();
    // the runtime's own test (ldn_native.cpp coop_uid_load: 32 hex digits, not all zero)
    let valid = own.len() == 32 && own.bytes().all(|b| b.is_ascii_hexdigit()) && own.bytes().any(|b| b != b'0');
    if valid && !taken.iter().any(|t| t.eq_ignore_ascii_case(&own)) {
        return Ok(own);
    }
    new_uid(taken)
}

/// The launcher values of the active profile (None: not taken over yet) and its id. None when there are no usable profiles: a missing,
/// or damaged list. A version 1 list is migrated first.
pub fn active_launcher(dir: &Path) -> Option<(String, Option<Map<String, Value>>)> {
    let found = match find(dir) {
        Found::V1(_) => {
            load(dir);
            find(dir)
        }
        other => other,
    };
    let Found::V2(index, records) = found else { return None };
    let r = records.iter().find(|r| r.profile.id == index.active).unwrap_or(&records[0]);
    Some((r.profile.id.clone(), r.launcher.clone()))
}

/// Gives every profile whose launcher values were not taken over yet `shared` (launcher.json's, config.rs). Returns whether a record
/// was written.
pub fn take_over_launcher(dir: &Path, shared: &Map<String, Value>) -> Result<bool, String> {
    let Found::V2(_, records) = find(dir) else { return Ok(false) };
    let mut wrote = false;
    for mut r in records.into_iter().filter(|r| r.launcher.is_none()) {
        r.launcher = Some(shared.clone());
        write_json(&record_path(dir, &r.profile.id), &r)?;
        wrote = true;
    }
    Ok(wrote)
}

/// Sets profile `id`'s launcher values; the record is not rewritten when they are the same.
pub fn set_launcher(dir: &Path, id: &str, launcher: Map<String, Value>) -> Result<(), String> {
    let mut r = read_record(dir, id).ok_or("That profile does not exist.")?;
    if r.launcher.as_ref() == Some(&launcher) {
        return Ok(());
    }
    r.launcher = Some(launcher);
    write_json(&record_path(dir, id), &r)
}

/// The text profile `id`'s record would have with `launcher` as its launcher values (repair.rs resets them through its own backup),
/// or None when the record does not read.
pub fn record_text_with_launcher(dir: &Path, id: &str, launcher: Map<String, Value>) -> Option<String> {
    let mut r = read_record(dir, id)?;
    r.launcher = Some(launcher);
    serde_json::to_string_pretty(&r).ok()
}

/// 32 hex digits from the OS random source (the relay's).
fn random_hex() -> std::io::Result<String> {
    let mut bytes = [0u8; 16];
    pokopia_relay::random::os_random(&mut bytes)?;
    Ok(bytes.iter().map(|b| format!("{:02x}", b)).collect())
}

/// A new account or Link Play uid, none of `taken`.
pub fn new_uid(taken: &[&str]) -> Result<String, String> {
    loop {
        let u = random_hex().map_err(|e| format!("Cannot make an id for the profile: {}", e))?;
        // a zero half is not a valid account uid for the game, and the built-in user belongs to the default
        if u[..16] != *"0000000000000000" && u[16..] != *"0000000000000000" && u != BUILT_IN_UID && !taken.iter().any(|t| t.eq_ignore_ascii_case(&u)) {
            return Ok(u);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn tmp(tag: &str, ini: &str) -> PathBuf {
        static N: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
        let d = std::env::temp_dir().join(format!("pkp-pstore-{}-{}-{}", tag, std::process::id(), N.fetch_add(1, std::sync::atomic::Ordering::SeqCst)));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        if !ini.is_empty() {
            fs::write(d.join(PKP_INI), ini).unwrap();
        }
        d
    }

    const UID_A: &str = "00112233445566778899aabbccddeeff";
    const UID_B: &str = "0f0e0d0c0b0a09080706050403020100";
    const NET_B: &str = "aaaabbbbccccddddeeeeffff00001111";
    const COOP: &str = "1234567890abcdef1234567890abcdef";

    fn v1(active: &str) -> String {
        format!(
            r#"{{"active":"{active}","profiles":[{{"id":"default","name":"Ash","uid":"","nickname":"Ash","net_uid":""}},{{"id":"p00112233","name":"Misty","uid":"{UID_A}","nickname":"Misty","net_uid":"{NET_B}"}},{{"id":"../evil","name":"Brock","uid":"{UID_B}","nickname":"Brock","net_uid":""}}]}}"#
        )
    }

    fn record(d: &Path, id: &str) -> Value {
        serde_json::from_str(&fs::read_to_string(record_path(d, id)).unwrap()).unwrap()
    }

    #[test]
    fn a_version_1_list_moves_into_one_folder_per_profile() {
        let d = tmp("v1", "");
        fs::create_dir_all(d.join("save")).unwrap();
        fs::write(d.join("save").join(COOP_UID_FILE), format!("{COOP}\r\n")).unwrap();
        fs::write(d.join(FILE), v1("p00112233")).unwrap();
        let s = load(&d);
        assert_eq!(s.active, "p00112233", "the active profile stays active");
        assert_eq!(s.profiles.iter().map(|p| p.name.as_str()).collect::<Vec<_>>(), ["Ash", "Misty", "Brock"], "the order is kept");
        let index: Value = serde_json::from_str(&fs::read_to_string(d.join(FILE)).unwrap()).unwrap();
        assert_eq!(index["version"], 2);
        assert_eq!(index["profiles"][1]["uid"], UID_A, "version 1's list stays in it for an older launcher");
        assert_eq!(index["profiles"].as_array().unwrap().len(), 3);
        // the default keeps its Link Play identity: the runtime used coop-uid.txt for it
        assert_eq!(s.profiles[0].net_uid, COOP);
        assert_eq!(record(&d, DEFAULT_ID)["net_uid"], COOP);
        assert!(record(&d, DEFAULT_ID).get("launcher").is_none(), "launcher values are taken over by config.rs");
        // the other profiles keep theirs, or get a new one
        assert_eq!(s.profiles[1].net_uid, NET_B);
        assert_eq!(record(&d, "p00112233")["uid"], UID_A);
        let brock = &s.profiles[2];
        assert!(safe_id(&brock.id) && brock.id.starts_with('p') && brock.id.len() == 9, "{}", brock.id);
        assert!(brock.net_uid.len() == 32 && brock.net_uid != COOP);
        assert_eq!(record(&d, &brock.id)["name"], "Brock");
        assert!(!d.join("evil").exists() && !d.join(DIR).join("..").join("evil").exists());
        // a second load reads version 2 and changes nothing
        let again = load(&d);
        assert_eq!(again, s);
    }

    #[test]
    fn without_a_coop_uid_the_default_gets_a_new_one() {
        let d = tmp("nocoop", "");
        fs::create_dir_all(d.join("save")).unwrap();
        fs::write(d.join("save").join(COOP_UID_FILE), "00000000000000000000000000000000").unwrap();
        fs::write(d.join(FILE), v1(DEFAULT_ID)).unwrap();
        let s = load(&d);
        assert!(s.profiles[0].net_uid.len() == 32 && s.profiles[0].net_uid != "0".repeat(32));
        assert_eq!(s.active, DEFAULT_ID);
    }

    #[test]
    fn a_net_uid_already_set_wins_over_the_coop_uid() {
        let d = tmp("hasnet", &format!("[net]\nuid = {NET_B}\n"));
        fs::create_dir_all(d.join("save")).unwrap();
        fs::write(d.join("save").join(COOP_UID_FILE), COOP).unwrap();
        let mut s = load(&d);
        assert_eq!(s.profiles[0].net_uid, NET_B);
        save(&d, &mut s).unwrap();
        assert_eq!(load(&d).profiles[0].net_uid, NET_B);
    }

    #[test]
    fn a_damaged_list_is_never_migrated_and_never_written_by_reading() {
        let d = tmp("damaged", "");
        fs::write(d.join(FILE), "{\"active\":\"default\",\"profiles\":[").unwrap();
        assert_eq!(load(&d).profiles.len(), 1);
        assert!(!d.join(DIR).exists());
        assert_eq!(fs::read_to_string(d.join(FILE)).unwrap(), "{\"active\":\"default\",\"profiles\":[");
    }

    #[test]
    fn a_profile_whose_record_is_gone_is_left_out() {
        let d = tmp("gone", "");
        fs::write(d.join(FILE), v1(DEFAULT_ID)).unwrap();
        let s = load(&d);
        fs::remove_file(record_path(&d, "p00112233")).unwrap();
        let now = load(&d);
        assert_eq!(now.profiles.len(), s.profiles.len() - 1);
        assert!(!is_damaged(&d), "the others still read");
        assert!(folder(&d, "p00112233").is_dir(), "its folder stays");
    }

    #[test]
    fn launcher_values_are_kept_through_a_save_and_taken_over_once() {
        let d = tmp("launcher", "");
        fs::write(d.join(FILE), v1(DEFAULT_ID)).unwrap();
        let mut s = load(&d);
        assert_eq!(active_launcher(&d), Some((DEFAULT_ID.to_string(), None)));
        let mut shared = Map::new();
        shared.insert("online_name".into(), Value::String("Ash".into()));
        assert!(take_over_launcher(&d, &shared).unwrap());
        assert!(!take_over_launcher(&d, &shared).unwrap(), "only once");
        let mut mine = Map::new();
        mine.insert("theme".into(), Value::String("pack/blue".into()));
        set_launcher(&d, DEFAULT_ID, mine.clone()).unwrap();
        s.profiles[0].name = "Ashley".into();
        save(&d, &mut s).unwrap();
        assert_eq!(active_launcher(&d), Some((DEFAULT_ID.to_string(), Some(mine))), "a list save keeps them");
        assert_eq!(record(&d, "p00112233")["launcher"]["online_name"], "Ash", "every migrated profile shared them");
    }

    #[test]
    fn the_paths_pkp_ini_names_are_relative_with_forward_slashes() {
        assert_eq!(rel("p1234abcd", CONTROLS), "profiles/p1234abcd/controls.ini");
        assert_eq!(rel(DEFAULT_ID, PLAYER_INI), "profiles/default/player.ini");
    }
}
