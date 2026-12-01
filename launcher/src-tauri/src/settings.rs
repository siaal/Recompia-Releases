// SPDX-License-Identifier: GPL-3.0-or-later
//! Reads and edits the runtime's ini files next to pkp.exe. The key schema lives in the frontend;
//! this side only moves `section.key` values in and out, with the careful editor in ini.rs. A key the active player owns is read
//! from and written to that player's own file when pkp.ini names one (player_settings.rs routes it by the runtime's schemas).

use crate::fsutil::{self, AtomicFail};
use crate::ini::Ini;
use crate::player_settings;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};

pub const PKP_INI: &str = "pkp.ini";
pub const CONTROLS_INI: &str = "controls.ini";

#[derive(Serialize)]
pub struct SettingsDump {
    pub game_dir: String,
    pub pkp_exists: bool,
    pub controls_exists: bool,
    pub pkp: HashMap<String, String>,
    pub controls: HashMap<String, String>,
}

#[derive(Deserialize)]
pub struct Edit {
    /// "pkp" or "controls"
    pub file: String,
    pub section: String,
    pub key: String,
    pub value: String,
}

fn load(path: &Path) -> Option<Ini> {
    let bytes = fs::read(path).ok()?;
    // the files are UTF-8 (controls.ini has a non-ASCII header); a stray bad byte must not lose the file
    Some(Ini::parse(&String::from_utf8_lossy(&bytes)))
}

fn map_of(ini: &Option<Ini>) -> HashMap<String, String> {
    ini.as_ref().map(|i| i.all().into_iter().collect()).unwrap_or_default()
}

pub fn file_for(dir: &Path, which: &str) -> Result<PathBuf, String> {
    match which {
        "pkp" => Ok(dir.join(PKP_INI)),
        "controls" => Ok(dir.join(CONTROLS_INI)),
        other => Err(format!("unknown settings file '{}'", other)),
    }
}

/// pkp.ini as `section.key` -> value. A key that appears twice keeps its last value, which is what the runtime does (diag/config.cpp
/// parse_ini overwrites), so every launcher reading of pkp.ini that must agree with the game goes through here.
/// The active player's player.ini is read over it, as the game does.
pub fn read_pkp(dir: &Path) -> HashMap<String, String> {
    map_of(&player_settings::effective_pkp(dir))
}

pub fn read(dir: &Path) -> SettingsDump {
    SettingsDump {
        game_dir: crate::dump::fwd(dir),
        pkp_exists: dir.join(PKP_INI).is_file(),
        controls_exists: dir.join(CONTROLS_INI).is_file(),
        pkp: read_pkp(dir),
        controls: map_of(&player_settings::effective_controls(dir)),
    }
}

/// Writes `text` over `path` through a temporary file (fsutil::write_atomic), with this module's wording for a failure.
pub fn write_atomic(path: &Path, text: &str) -> Result<(), String> {
    fsutil::write_atomic(path, text.as_bytes()).map_err(|fail| match fail {
        AtomicFail::Write { tmp, error } => format!("cannot write {}: {}", tmp.display(), error),
        AtomicFail::Replace { error } => format!("cannot replace {}: {}", path.display(), error),
    })
}

/// Applies edits grouped per file. controls.ini is never created: the game writes it with its factory
/// bindings on first run, and a file with only a few keys would lose them. The active player's keys go to their own file
/// (player_settings::route), which is made when missing (a controls file from the shared file's player sections).
pub fn apply(dir: &Path, edits: &[Edit]) -> Result<(), String> {
    let files = player_settings::files(dir);
    for which in ["pkp", "controls"] {
        let (theirs, mine): (Vec<&Edit>, Vec<&Edit>) = edits
            .iter()
            .filter(|e| e.file == which)
            .partition(|e| player_settings::route(&files, which, &e.section, &e.key).is_some());
        if let Some(first) = theirs.first() {
            let path = player_settings::route(&files, which, &first.section, &first.key).unwrap_or_default();
            let kv: Vec<(&str, &str, &str)> = theirs.iter().map(|e| (e.section.as_str(), e.key.as_str(), e.value.as_str())).collect();
            player_settings::apply_to(dir, which, &path, &kv)?;
        }
        if mine.is_empty() {
            continue;
        }
        let path = file_for(dir, which)?;
        let mut ini = match load(&path) {
            Some(i) => i,
            None if which == "pkp" => Ini::empty(),
            None => return Err(format!("{} does not exist yet. Start the game once so it creates it.", CONTROLS_INI)),
        };
        for e in mine {
            ini.set(&e.section, &e.key, &e.value);
        }
        write_atomic(&path, &ini.to_text())?;
    }
    Ok(())
}

/// Called once when the launcher window starts (not by `--host`): puts Link Play's per-session [net] keys back to their
/// defaults, so nothing left from an earlier session or an older version (a `join:<ip>`, a relay that is no longer running, an old room
/// code, `protocol = linkplay`) decides how the next one runs (#239). The Link Play page remembers the player's own addresses and codes in
/// its storage and offers them again. Off stays off; `lan_sweep` and `uid` are preferences and are kept. Internet through a relay on
/// another machine (the public relay, a friend's) is a standing choice like Off and is kept too: it names nothing from one session, and
/// players who only play over the internet would otherwise find Same network every start. A relay on this PC (127.x) is not running
/// when the launcher starts, so that one is still reset. A missing pkp.ini is left missing, and the file is only written when a value
/// changes. True: something was reset.
pub fn reset_link_play(dir: &Path) -> Result<bool, String> {
    let path = dir.join(PKP_INI);
    let Some(mut ini) = load(&path) else { return Ok(false) };
    let cur = |ini: &Ini, key: &str| ini.get("net", key).map(|v| v.trim().to_ascii_lowercase());
    let off = matches!(cur(&ini, "mode").as_deref(), Some("off") | Some("0") | Some(""));
    // the page's reading of the file (linkplay-model.js readIni): mode auto or auto:<port>, internet truthy, a relay that is not this PC
    let mode = cur(&ini, "mode").unwrap_or_else(|| "auto".into());
    let auto = mode == "auto" || mode.strip_prefix("auto:").is_some_and(|p| !p.is_empty() && p.bytes().all(|b| b.is_ascii_digit()));
    let internet = matches!(cur(&ini, "internet").as_deref(), Some("1" | "true" | "yes" | "on"));
    let relay = cur(&ini, "relay").unwrap_or_default();
    let remote_relay = internet && auto && !relay.is_empty() && !relay.starts_with("127.");
    let mut changed = false;
    let mut put = |ini: &mut Ini, key: &str, value: &str, keep: &dyn Fn(&str) -> bool| {
        if let Some(v) = cur(ini, key) {
            if !keep(&v) {
                ini.set("net", key, value);
                changed = true;
            }
        }
    };
    put(&mut ini, "protocol", "native", &|v| v == "native");
    if !off {
        put(&mut ini, "mode", "auto", &|v| v == "auto");
    }
    if !remote_relay {
        put(&mut ini, "internet", "false", &|v| matches!(v, "" | "false" | "0" | "no" | "off"));
        put(&mut ini, "relay", "", &|v| v.is_empty());
    }
    put(&mut ini, "room_code", "", &|v| v.is_empty());
    if changed {
        write_atomic(&path, &ini.to_text())?;
    }
    Ok(changed)
}

/// Used by Play and setup: the ini keys the launcher owns. pkp.exe reads every path from pkp.ini (a pkp.ini next to it makes
/// the game folder its working directory), so it needs no command-line paths.
/// A path for pkp.ini: relative to the game folder (forward slashes) when it lies inside it, so the folder can be moved or copied to
/// another PC or to a Steam Deck with its dump and saves; absolute otherwise. The game resolves relative paths against its folder.
pub fn portable(dir: &Path, p: &str) -> String {
    let full = Path::new(p.trim());
    match (fs::canonicalize(dir), fs::canonicalize(full)) {
        (Ok(d), Ok(f)) => match f.strip_prefix(&d) {
            Ok(rel) if !rel.as_os_str().is_empty() => crate::dump::fwd(rel),
            _ => p.to_string(),
        },
        _ => p.to_string(),
    }
}

/// `romfs_base`: the base game's romfs to layer under `romfs` ([fs] romfs_base; empty: none). It follows the launcher's choice while
/// [fs] romfs is the launcher's own value; a romfs the user pointed elsewhere keeps the romfs_base the user set with it.
/// `aoc_dir`: the dump's add-on content folder ([fs] aoc_dir; empty: the dump has none). Written once; a value the user set is kept
/// while it names an existing folder, else it is reset (see `recheck_aoc_dir`).
/// Returns a notice for the player when the add-on folder was missing, else None.
pub fn ensure_play_paths(dir: &Path, exefs: &str, romfs: &str, romfs_base: &str, aoc_dir: &str) -> Result<Option<String>, String> {
    let path = dir.join(PKP_INI);
    let mut ini = load(&path).unwrap_or_else(Ini::empty);
    let mut changed = !path.exists();
    let resolve = |v: &str| {
        let p = Path::new(v.trim());
        let full = if p.is_absolute() { p.to_path_buf() } else { dir.join(p) };
        fs::canonicalize(&full).unwrap_or(full)
    };
    let romfs_was_ours = ini.get("fs", "romfs").map_or(true, |cur| cur.trim().is_empty() || resolve(&cur) == resolve(romfs));

    // [fs] exefs and [fs] romfs: kept while they name an existing folder or .nup (the user may have pointed them elsewhere)
    for (key, value) in [("exefs", exefs), ("romfs", romfs)] {
        let cur = ini.get("fs", key).unwrap_or_default();
        let cur_path = Path::new(cur.trim());
        // relative paths in the ini are relative to the game folder, the working directory of the game
        let cur_full = if cur_path.is_absolute() { cur_path.to_path_buf() } else { dir.join(cur_path) };
        if cur.trim().is_empty() || !(cur_full.is_dir() || cur_full.is_file()) {
            ini.set("fs", key, &portable(dir, value));
            changed = true;
        }
    }
    let romfs_is_ours = ini.get("fs", "romfs").map_or(false, |cur| resolve(&cur) == resolve(romfs));
    if romfs_was_ours && romfs_is_ours {
        let want = if romfs_base.is_empty() { String::new() } else { portable(dir, romfs_base) };
        if ini.get("fs", "romfs_base").unwrap_or_default().trim() != want {
            ini.set("fs", "romfs_base", &want);
            changed = true;
        }
    }
    if ini.get("nvn", "shader_cache").unwrap_or_default().trim() != crate::shaders::SPIRV_REL {
        ini.set("nvn", "shader_cache", crate::shaders::SPIRV_REL);
        changed = true;
    }
    // shaders the game builds while it runs, for play.rs to translate after it exits (kept if the user set it, even empty)
    if ini.get("nvn", "dump_missing").is_none() {
        ini.set("nvn", "dump_missing", crate::shaders::MISSING_REL);
        changed = true;
    }
    // the add-on content (DLC) of the dump, for pkp's aoc:u and OpenDataStorageByDataId (kept if the user set it, even empty)
    if !aoc_dir.is_empty() && ini.get("fs", "aoc_dir").is_none() {
        ini.set("fs", "aoc_dir", &portable(dir, aoc_dir));
        changed = true;
    }
    let notice = recheck_aoc_dir(dir, &mut ini, aoc_dir);
    changed |= notice.is_some();
    let cur_save = ini.get("fs", "save_dir").unwrap_or_default();
    if cur_save.trim().is_empty() {
        let _ = fs::create_dir_all(dir.join("save"));
        ini.set("fs", "save_dir", "save");   // relative: the saves move with the folder
        changed = true;
    }
    if changed {
        write_atomic(&path, &ini.to_text())?;
    }
    Ok(notice)
}

/// Re-checks `[fs] aoc_dir` the way exefs and romfs are: a value that names a folder that is gone (the dump was moved or deleted
/// after Set up, or moved into the game folder) is reset to this dump's add-on folder (`aoc_dir`, kept relative) when it has one.
/// When the scan found none, the folder is derived from what still exists (`derived_aoc_dir`). When nothing holds add-ons the value
/// is left as it is (an empty value would read as "none chosen" and block a later dump's add-ons), so the next check with add-ons
/// in the chosen files resets it. An existing folder and an empty value stay as they are. Returns the notice for the player when
/// the folder is missing.
fn recheck_aoc_dir(dir: &Path, ini: &mut Ini, aoc_dir: &str) -> Option<String> {
    let cur = ini.get("fs", "aoc_dir").unwrap_or_default();
    let cur = cur.trim();
    if cur.is_empty() {
        return None;
    }
    let cur_path = Path::new(cur);
    if (if cur_path.is_absolute() { cur_path.to_path_buf() } else { dir.join(cur_path) }).is_dir() {
        return None;
    }
    if !aoc_dir.is_empty() {
        ini.set("fs", "aoc_dir", &portable(dir, aoc_dir));
        return Some("The add-on content folder was not found, so it now points at the add-ons in your chosen game files.".to_string());
    }
    if let Some(found) = derived_aoc_dir(dir, ini) {
        ini.set("fs", "aoc_dir", &portable(dir, &found));
        return Some("The add-on content folder was not found, so it now points at the add-ons found next to your game files.".to_string());
    }
    Some("The add-on content folder was not found, so add-on areas, creatures and shop items stay locked. Choose game files that include the add-ons on the Set up page.".to_string())
}

/// An add-on folder found from the paths pkp.ini still names (read after exefs and romfs were re-checked), first that holds
/// add-ons: `<game folder>/aoc`, `<game folder>/nup_dump/aoc` (the .nup unpacker's), then `aoc` of the dump above the current
/// `[fs] exefs` and `[fs] romfs` (`<dump>/updates/<version>/exefs` has its add-ons at `<dump>/aoc`).
fn derived_aoc_dir(dir: &Path, ini: &Ini) -> Option<String> {
    let has = |p: &Path| !crate::dump::add_on_ids(p).is_empty();
    for p in [dir.join("aoc"), dir.join("nup_dump").join("aoc")] {
        if has(&p) {
            return Some(crate::dump::fwd(&p));
        }
    }
    for key in ["exefs", "romfs"] {
        let cur = ini.get("fs", key).unwrap_or_default();
        if cur.trim().is_empty() {
            continue;
        }
        let p = Path::new(cur.trim());
        let full = if p.is_absolute() { p.to_path_buf() } else { dir.join(p) };
        if !full.is_dir() {
            continue;   // a .nup package, or gone
        }
        let (found, _) = crate::dump::add_ons_near(&full);
        if !found.is_empty() {
            return Some(found);
        }
    }
    None
}

/// The folder add-ons (DLC) are unpacked into: the one `[fs] aoc_dir` names, else `<dir>/aoc`, which is then written to pkp.ini.
/// A dump's own aoc folder is therefore filled, not left behind, and pkp serves one folder only.
pub fn aoc_target(dir: &Path) -> Result<PathBuf, String> {
    let path = dir.join(PKP_INI);
    let mut ini = load(&path).unwrap_or_else(Ini::empty);
    let cur = ini.get("fs", "aoc_dir").unwrap_or_default();
    if !cur.trim().is_empty() {
        let p = Path::new(cur.trim());
        return Ok(if p.is_absolute() { p.to_path_buf() } else { dir.join(p) });
    }
    let aoc = dir.join("aoc");
    fs::create_dir_all(&aoc).map_err(|e| format!("Cannot create {}: {e}", aoc.display()))?;
    ini.set("fs", "aoc_dir", &portable(dir, &crate::dump::fwd(&aoc)));
    write_atomic(&path, &ini.to_text())?;
    Ok(aoc)
}

#[cfg(test)]
mod reset_tests {
    use super::*;

    fn run(text: &str) -> (bool, String) {
        static NEXT: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
        let n = NEXT.fetch_add(1, std::sync::atomic::Ordering::SeqCst);
        let dir = std::env::temp_dir().join(format!("pkp-reset-{}-{}", std::process::id(), n));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        if !text.is_empty() {
            fs::write(dir.join(PKP_INI), text).unwrap();
        }
        let changed = reset_link_play(&dir).unwrap();
        let out = fs::read_to_string(dir.join(PKP_INI)).unwrap_or_default();
        let _ = fs::remove_dir_all(&dir);
        (changed, out)
    }

    fn net(text: &str, key: &str) -> Option<String> {
        Ini::parse(text).get("net", key)
    }

    #[test]
    fn leftovers_go_back_to_defaults() {
        let (changed, out) = run("[net]\nprotocol = linkplay\nmode = join:192.168.0.20\ninternet = true\nrelay = 127.0.0.1:47610\n\
                                  room_code = ABCD-ABCD-ABCD-ABCD\nlan_sweep = off\nuid = 0123456789abcdef0123456789abcdef\n[pkp]\nlink_story_coop = true\n");
        assert!(changed);
        assert_eq!(net(&out, "protocol").as_deref(), Some("native"));
        assert_eq!(net(&out, "mode").as_deref(), Some("auto"));
        assert_eq!(net(&out, "internet").as_deref(), Some("false"));
        assert_eq!(net(&out, "relay").as_deref(), Some(""));
        assert_eq!(net(&out, "room_code").as_deref(), Some(""));
        assert_eq!(net(&out, "lan_sweep").as_deref(), Some("off"));
        assert_eq!(net(&out, "uid").as_deref(), Some("0123456789abcdef0123456789abcdef"));
        assert_eq!(Ini::parse(&out).get("pkp", "link_story_coop").as_deref(), Some("true"));
    }

    #[test]
    fn internet_through_a_relay_elsewhere_is_kept() {
        let (changed, out) = run("[net]\nprotocol = native\nmode = auto\ninternet = true\nrelay = 204.216.111.91:47610\nroom_code = ABCD\n");
        assert!(changed, "the room code still goes");
        assert_eq!(net(&out, "mode").as_deref(), Some("auto"));
        assert_eq!(net(&out, "internet").as_deref(), Some("true"));
        assert_eq!(net(&out, "relay").as_deref(), Some("204.216.111.91:47610"));
        assert_eq!(net(&out, "room_code").as_deref(), Some(""));
        let text = "[net]\nmode = auto\ninternet = true\nrelay = 203.0.113.5:47610\n";
        assert_eq!(run(text), (false, text.to_string()));
    }

    #[test]
    fn internet_through_this_pcs_relay_or_a_direct_address_is_reset() {
        for text in ["[net]\nmode = auto\ninternet = true\nrelay = 127.0.0.1:47610\n", "[net]\nmode = join:203.0.113.5\ninternet = true\nrelay =\n"] {
            let (changed, out) = run(text);
            assert!(changed);
            assert_eq!(net(&out, "mode").as_deref(), Some("auto"));
            assert_eq!(net(&out, "internet").as_deref(), Some("false"));
            assert_eq!(net(&out, "relay").as_deref(), Some(""));
        }
    }

    #[test]
    fn a_bare_address_in_mode_is_reset() {
        let (_, out) = run("[net]\nmode = 192.168.0.20\n");
        assert_eq!(net(&out, "mode").as_deref(), Some("auto"));
    }

    #[test]
    fn off_stays_off() {
        let (changed, out) = run("[net]\nmode = off\ninternet = true\n");
        assert!(changed);
        assert_eq!(net(&out, "mode").as_deref(), Some("off"));
        assert_eq!(net(&out, "internet").as_deref(), Some("false"));
    }

    #[test]
    fn defaults_and_missing_keys_are_not_written() {
        let text = "[video]\nwidth = 1920\n[net]\nmode = auto\ninternet = false\n";
        let (changed, out) = run(text);
        assert!(!changed);
        assert_eq!(out, text);
    }

    #[test]
    fn a_missing_file_stays_missing() {
        let (changed, out) = run("");
        assert!(!changed);
        assert!(out.is_empty());
    }

    #[test]
    fn writers_of_one_file_do_not_share_a_temporary_name() {
        let target = Path::new("some").join("x.ini");
        let names: std::collections::HashSet<PathBuf> = (0..100).map(|_| fsutil::temp_beside(&target)).collect();
        assert_eq!(names.len(), 100);
        assert!(names.iter().all(|n| n.parent() == target.parent() && n.to_string_lossy().ends_with(".tmp")), "beside the target, so the rename stays on one volume");
    }
}

#[cfg(test)]
mod aoc_tests {
    use super::*;

    #[test]
    fn add_ons_go_to_the_named_folder_or_to_aoc_next_to_the_game() {
        let dir = std::env::temp_dir().join(format!("pkp-aoc-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        // no pkp.ini: <dir>/aoc, and the key is written for the game
        assert_eq!(aoc_target(&dir).unwrap(), dir.join("aoc"));
        assert_eq!(load(&dir.join(PKP_INI)).unwrap().get("fs", "aoc_dir").as_deref(), Some("aoc"));
        // a key the user (or the dump) set is followed, relative to the game folder
        fs::write(dir.join(PKP_INI), "[fs]\naoc_dir = dump/aoc\n").unwrap();
        assert_eq!(aoc_target(&dir).unwrap(), dir.join("dump/aoc"));
        let _ = fs::remove_dir_all(&dir);
    }
}

#[cfg(test)]
mod aoc_recheck_tests {
    use super::*;

    #[test]
    fn a_missing_add_on_folder_is_reset_to_the_dump_or_to_none() {
        let dir = std::env::temp_dir().join(format!("pkp-aoc-recheck-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(dir.join("dump/aoc")).unwrap();
        let mut ini = Ini::parse("[fs]
aoc_dir = D:/gone/aoc
");
        let dump = crate::dump::fwd(&dir.join("dump/aoc"));
        // the dump has add-ons: the stale value follows it, relative to the game folder
        assert!(recheck_aoc_dir(&dir, &mut ini, &dump).is_some());
        assert_eq!(ini.get("fs", "aoc_dir").as_deref(), Some("dump/aoc"));
        // an existing folder is kept
        assert!(recheck_aoc_dir(&dir, &mut ini, "").is_none());
        // no add-ons in the dump: the player is told, the value stays so a later dump with add-ons resets it
        let mut ini = Ini::parse("[fs]
aoc_dir = D:/gone/aoc
");
        assert!(recheck_aoc_dir(&dir, &mut ini, "").is_some());
        assert_eq!(ini.get("fs", "aoc_dir").as_deref(), Some("D:/gone/aoc"));
        assert!(recheck_aoc_dir(&dir, &mut ini, &dump).is_some());
        assert_eq!(ini.get("fs", "aoc_dir").as_deref(), Some("dump/aoc"));
        // an empty value is left alone
        let mut ini = Ini::parse("[fs]
aoc_dir =
");
        assert!(recheck_aoc_dir(&dir, &mut ini, &dump).is_none());
        let _ = fs::remove_dir_all(&dir);
    }

    fn add_on(aoc: &Path) {
        fs::create_dir_all(aoc.join("0400A3A01EE4D001").join("romfs")).unwrap();
    }

    fn derive(name: &str, layout: impl Fn(&Path), exefs: &str) -> Option<String> {
        let dir = std::env::temp_dir().join(format!("pkp-aoc-derive-{}-{}", name, std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        layout(&dir);
        let mut ini = Ini::parse(&format!("[fs]\nexefs = {exefs}\nromfs = gone/romfs\naoc_dir = D:/gone/nup_dump/aoc\n"));
        let notice = recheck_aoc_dir(&dir, &mut ini, "");
        assert!(notice.is_some(), "the player is told either way");
        let out = ini.get("fs", "aoc_dir");
        let _ = fs::remove_dir_all(&dir);
        out
    }

    #[test]
    fn a_stale_add_on_folder_is_derived_from_what_still_exists() {
        // the add-ons next to the game, or the .nup unpacker's folder in it
        assert_eq!(derive("game", |d| add_on(&d.join("aoc")), "x/exefs").as_deref(), Some("aoc"));
        assert_eq!(derive("nup", |d| add_on(&d.join("nup_dump/aoc")), "x/exefs").as_deref(), Some("nup_dump/aoc"));
        // the dump moved into the game folder: exefs names <dump>/updates/<v>/exefs, the add-ons are at <dump>/aoc
        let moved = |d: &Path| {
            fs::create_dir_all(d.join("moved/updates/655360/exefs")).unwrap();
            add_on(&d.join("moved/aoc"));
        };
        assert_eq!(derive("moved", moved, "moved/updates/655360/exefs").as_deref(), Some("moved/aoc"));
        // nothing holds add-ons: the value stays, so a later dump with add-ons resets it
        assert_eq!(derive("none", |d| fs::create_dir_all(d.join("aoc/notanid/romfs")).unwrap(), "x/exefs").as_deref(), Some("D:/gone/nup_dump/aoc"));
    }
}
