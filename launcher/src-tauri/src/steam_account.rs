// SPDX-License-Identifier: GPL-3.0-or-later
//! Add to Steam, one account folder: its shortcuts.vdf and the artwork in its grid folder (steam_entry.rs edits the entries).
//!
//! Files (the app id rule and the file layout are the ones Steam ROM Manager uses):
//!  * `<Steam>/userdata/<account>/config/shortcuts.vdf`: Steam's binary key-value file, one numbered entry per shortcut. Steam keeps it in
//!    memory and writes it when it closes, so it is only edited while Steam is not running.
//!  * `<Steam>/userdata/<account>/config/grid/<id>.png` (wide), `<id>p.png` (portrait), `<id>_hero.png`, `<id>_logo.png`, `<id>_icon.png`,
//!    where `<id>` is the entry's app id. An entry we add gets the short app id: the CRC-32 of the quoted exe path followed by the
//!    name, with the top bit set. An entry made under the launcher's other file name (before the release rename) keeps the id it has
//!    when it is pointed at this file, so Steam keeps its play time, collections, controller layout and artwork with it.
//! The old file is copied to `shortcuts.vdf.recompia-backup` before the first change and that copy is kept (never overwritten, so it stays the
//! file the user had). Only our own entries (the launcher's and the profiles', steam_profiles.rs) and our own artwork are added,
//! replaced or removed; other shortcuts are kept as they are (unknown fields too).
use std::fs;
use std::path::{Path, PathBuf};

use crate::fsutil::{self, AtomicFail};
use crate::branding::Branding;
use crate::steam_entry::{add_entry, art_ids, has_entry, remove_entry, repoint_entries, Spec};
use crate::steam_profiles::{self, Wanted};
use crate::steam_vdf::{parse, write, Val};

pub fn art_files(grid: &Path, id: u32) -> [(PathBuf, &'static str); 5] {
    [
        (grid.join(format!("{id}.png")), "wide"),
        (grid.join(format!("{id}p.png")), "portrait"),
        (grid.join(format!("{id}_hero.png")), "hero"),
        (grid.join(format!("{id}_logo.png")), "logo"),
        (grid.join(format!("{id}_icon.png")), "icon"),
    ]
}

/// The icon file an entry with app id `id` names (its `icon` field).
pub fn icon_path(grid: &Path, id: u32) -> String {
    grid.join(format!("{id}_icon.png")).to_string_lossy().into_owned()
}

/// Writes our artwork under app id `id`.
fn write_art(grid: &Path, id: u32, look: &Branding) -> Result<(), String> {
    for (path, kind) in art_files(grid, id) {
        look.note_steam_art(kind)?;
        write_atomic(&path, look.steam_art(kind))?;
    }
    Ok(())
}

/// Deletes the artwork under `ids` that is still exactly ours (a player's own pictures stay).
fn remove_art(grid: &Path, ids: impl IntoIterator<Item = u32>, look: &Branding) {
    for (path, kind) in ids.into_iter().flat_map(|id| art_files(grid, id)) {
        if let Ok(cur) = fs::read(&path) {
            if look.is_our_steam_art(kind, &cur) {
                let _ = fs::remove_file(&path);
            }
        }
    }
}

pub fn write_atomic(path: &Path, data: &[u8]) -> Result<(), String> {
    fsutil::write_atomic(path, data).map_err(|fail| match fail {
        AtomicFail::Write { error, .. } => format!("could not write {}: {error}", path.display()),
        AtomicFail::Replace { error } => format!("could not replace {}: {error}", path.display()),
    })
}

pub fn load_root(file: &Path) -> Result<Vec<(String, Val)>, String> {
    match fs::read(file) {
        Ok(b) => parse(&b).map_err(|e| format!("Steam's shortcut list could not be read ({e}). Nothing was changed.")),
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => Ok(Vec::new()),
        Err(e) => Err(format!("could not read {}: {e}", file.display())),
    }
}

/// Keeps a copy of Steam's shortcut list as the user had it: made once, the first time we change an existing file, and never overwritten
/// (a later add or remove would otherwise replace it with a file that already has our entries).
fn save_backup(cfg: &Path, file: &Path) -> Result<(), String> {
    let backup = cfg.join("shortcuts.vdf.recompia-backup");
    if file.exists() && !backup.exists() {
        fs::copy(file, &backup).map_err(|e| format!("could not save a backup of Steam's shortcut list: {e}"))?;
    }
    Ok(())
}

/// Adds the shortcut and the artwork for one account folder, and makes `spec`'s profile shortcuts the `profiles` ones
/// (steam_profiles::sync: added, renamed, or taken out with their artwork). The file is only rewritten after it parsed and the old
/// one is saved.
pub fn add_to_account(account: &Path, spec: &Spec, profiles: &[Wanted]) -> Result<(), String> {
    let cfg = account.join("config");
    let grid = cfg.join("grid");
    fs::create_dir_all(&grid).map_err(|e| format!("could not create {}: {e}", grid.display()))?;
    let file = cfg.join("shortcuts.vdf");
    let mut root = load_root(&file)?;
    let id = art_ids(&root, spec)[0];
    write_art(&grid, id, &spec.look)?;
    add_entry(&mut root, spec, &icon_path(&grid, id));
    let synced = steam_profiles::sync(&mut root, spec, profiles, |id| icon_path(&grid, id));
    for &id in &synced.kept {
        write_art(&grid, id, &spec.look)?;
    }
    save_backup(&cfg, &file)?;
    write_atomic(&file, &write(&root))?;
    remove_art(&grid, synced.dropped, &spec.look);
    Ok(())
}

/// The account has `spec`'s shortcut, and its profile shortcuts are not what `add_to_account` makes of `profiles` (Status
/// profiles_out_of_step: without the launcher shortcut the page offers Add to Steam anyway).
pub fn profiles_out_of_step(account: &Path, spec: &Spec, profiles: &[Wanted]) -> bool {
    let cfg = account.join("config");
    let grid = cfg.join("grid");
    load_root(&cfg.join("shortcuts.vdf"))
        .is_ok_and(|root| has_entry(&root, spec) && steam_profiles::out_of_step(&root, spec, profiles, |id| icon_path(&grid, id)))
}

/// Takes our shortcut out, with `profiles` also all of its profile shortcuts, and deletes our artwork files (only those that are still
/// exactly ours). True when a shortcut was there.
pub fn remove_from_account(account: &Path, spec: &Spec, profiles: bool) -> Result<bool, String> {
    let cfg = account.join("config");
    let file = cfg.join("shortcuts.vdf");
    let mut root = load_root(&file)?;
    let mut ids = art_ids(&root, spec);
    let mut had = remove_entry(&mut root, spec);
    if profiles {
        let dropped = steam_profiles::remove_all(&mut root, spec);
        had |= !dropped.is_empty();
        ids.extend(dropped);
    }
    if had {
        save_backup(&cfg, &file)?;
        write_atomic(&file, &write(&root))?;
    }
    remove_art(&cfg.join("grid"), ids, &spec.look);
    Ok(had)
}

/// `repoint_here` for one account folder. True when its list changed; it is only rewritten then, after the old one is saved.
pub fn repoint_account(account: &Path, specs: &[Spec]) -> Result<bool, String> {
    let cfg = account.join("config");
    let file = cfg.join("shortcuts.vdf");
    let mut root = load_root(&file)?;
    let mut changed = false;
    for spec in specs {
        changed |= repoint_entries(&mut root, spec);
        changed |= steam_profiles::repoint(&mut root, spec);
    }
    if changed {
        save_backup(&cfg, &file)?;
        write_atomic(&file, &write(&root))?;
    }
    Ok(changed)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::steam_entry::testkit::{launcher, spec, tmp};
    use crate::steam_entry::{has, short_id, Ours};
    use crate::steam_vdf::{get_int, get_str, shortcuts, shortcuts_mut};

    #[test]
    fn the_backup_stays_the_file_the_user_had() {
        let acc = tmp("backup");
        let cfg = acc.join("config");
        fs::create_dir_all(&cfg).unwrap();
        let mut b = Vec::new();
        b.extend_from_slice(&[0]); b.extend_from_slice(b"shortcuts\0");
        b.extend_from_slice(&[0]); b.extend_from_slice(b"0\0");
        b.push(1); b.extend_from_slice(b"AppName\0Mine\0");
        b.extend_from_slice(&[8, 8, 8]);
        fs::write(cfg.join("shortcuts.vdf"), &b).unwrap();
        let mut launcher = spec(false);
        launcher.name = "Recompia Launcher".into();
        launcher.launch = String::new();
        add_to_account(&acc, &spec(false), &[]).unwrap();
        add_to_account(&acc, &launcher, &[]).unwrap();
        assert!(remove_from_account(&acc, &spec(false), true).unwrap());
        assert_eq!(fs::read(cfg.join("shortcuts.vdf.recompia-backup")).unwrap(), b);
        let _ = fs::remove_dir_all(&acc);
    }

    #[test]
    fn account_add_and_remove_end_to_end() {
        let acc = tmp("e2e");
        let s = spec(false);
        add_to_account(&acc, &s, &[]).unwrap();
        let cfg = acc.join("config");
        let id = short_id(&s.exe, &s.name);
        for n in [format!("{id}.png"), format!("{id}p.png"), format!("{id}_hero.png"), format!("{id}_logo.png"), format!("{id}_icon.png")] {
            assert!(cfg.join("grid").join(&n).is_file(), "{n} missing");
        }
        let root = parse(&fs::read(cfg.join("shortcuts.vdf")).unwrap()).unwrap();
        assert!(has_entry(&root, &s));
        // the second add changes nothing but keeps a backup of the first file
        let first = fs::read(cfg.join("shortcuts.vdf")).unwrap();
        add_to_account(&acc, &s, &[]).unwrap();
        assert_eq!(fs::read(cfg.join("shortcuts.vdf")).unwrap(), first);
        assert_eq!(fs::read(cfg.join("shortcuts.vdf.recompia-backup")).unwrap(), first);
        // a file the user changed is not deleted on remove
        fs::write(cfg.join("grid").join(format!("{id}_hero.png")), b"mine").unwrap();
        assert!(remove_from_account(&acc, &s, true).unwrap());
        assert!(!cfg.join("grid").join(format!("{id}.png")).exists());
        assert!(cfg.join("grid").join(format!("{id}_hero.png")).exists());
        assert!(!has_entry(&parse(&fs::read(cfg.join("shortcuts.vdf")).unwrap()).unwrap(), &s));
        assert!(!remove_from_account(&acc, &s, true).unwrap());
        let _ = fs::remove_dir_all(&acc);
    }

    #[test]
    fn unreadable_file_is_left_alone() {
        let acc = tmp("bad");
        let cfg = acc.join("config");
        fs::create_dir_all(&cfg).unwrap();
        fs::write(cfg.join("shortcuts.vdf"), [9u8, 1, 2, 3]).unwrap();
        let err = add_to_account(&acc, &spec(false), &[]).unwrap_err();
        assert!(err.contains("Nothing was changed"), "{err}");
        assert_eq!(fs::read(cfg.join("shortcuts.vdf")).unwrap(), vec![9u8, 1, 2, 3]);
        let _ = fs::remove_dir_all(&acc);
    }

    /// What a launcher before the release rename wrote: our entry starting the old file name, with the id of that name, plus what
    /// Steam and the player added to it since.
    fn old_name_account(tag: &str) -> (PathBuf, u32) {
        let acc = tmp(tag);
        let mut old = spec(false);
        old.exe = old.other_exe.take().unwrap();
        add_to_account(&acc, &old, &[]).unwrap();
        let file = acc.join("config/shortcuts.vdf");
        let mut root = parse(&fs::read(&file).unwrap()).unwrap();
        for (_, e) in shortcuts_mut(&mut root).iter_mut() {
            if let Val::Map(e) = e {
                e.retain(|(k, _)| k != "LastPlayTime");
                e.push(("LastPlayTime".into(), Val::Int(1_700_000_000)));
            }
        }
        fs::write(&file, write(&root)).unwrap();
        (acc, short_id(&old.exe, &old.name))
    }

    fn the_entry(acc: &Path) -> Vec<(String, Val)> {
        let root = parse(&fs::read(acc.join("config/shortcuts.vdf")).unwrap()).unwrap();
        let list = shortcuts(&root);
        assert_eq!(list.len(), 1, "one entry, not a second one");
        match &list[0].1 {
            Val::Map(e) => e.clone(),
            _ => panic!(),
        }
    }

    #[test]
    fn add_points_an_old_name_entry_here_and_keeps_its_id_play_time_and_art() {
        let (acc, old_id) = old_name_account("readd");
        let s = spec(false);
        assert_ne!(old_id, short_id(&s.exe, &s.name));
        let root = parse(&fs::read(acc.join("config/shortcuts.vdf")).unwrap()).unwrap();
        assert!(!has_entry(&root, &s) && has(&root, &s, Ours::OtherName), "the old entry counts as the other name, not as added");
        add_to_account(&acc, &s, &[]).unwrap();
        let e = the_entry(&acc);
        assert_eq!(get_str(&e, "Exe"), Some(s.exe.as_str()));
        assert_eq!(get_str(&e, "StartDir"), Some(s.start_dir.as_str()));
        assert_eq!(get_int(&e, "appid"), Some(old_id));
        assert_eq!(get_int(&e, "LastPlayTime"), Some(1_700_000_000));
        let grid = acc.join("config").join("grid");
        assert!(grid.join(format!("{old_id}_hero.png")).is_file(), "the art stays under the entry's id");
        assert!(!grid.join(format!("{}_hero.png", short_id(&s.exe, &s.name))).exists(), "no art under a new id");
        assert_eq!(get_str(&e, "icon"), Some(grid.join(format!("{old_id}_icon.png")).to_string_lossy().as_ref()));
        // removing takes the entry and its art, by the entry's id
        assert!(remove_from_account(&acc, &s, true).unwrap());
        assert!(!grid.join(format!("{old_id}.png")).exists());
        let _ = fs::remove_dir_all(&acc);
    }

    #[test]
    fn repoint_changes_only_the_file_and_folder_and_runs_once() {
        let (acc, old_id) = old_name_account("repoint");
        let before = the_entry(&acc);
        let specs = [spec(false), spec(true)];
        assert!(repoint_account(&acc, &specs).unwrap());
        let after = the_entry(&acc);
        let s = spec(false);
        assert_eq!(get_str(&after, "Exe"), Some(s.exe.as_str()));
        assert_eq!(get_str(&after, "StartDir"), Some(s.start_dir.as_str()));
        assert_eq!(get_int(&after, "appid"), Some(old_id));
        let others = |e: &[(String, Val)]| e.iter().filter(|(k, _)| k != "Exe" && k != "StartDir").cloned().collect::<Vec<_>>();
        assert_eq!(others(&after), others(&before), "nothing else in the entry changed");
        assert!(!repoint_account(&acc, &specs).unwrap(), "the second run finds nothing to do and writes nothing");
        assert!(acc.join("config/shortcuts.vdf.recompia-backup").is_file());
        let _ = fs::remove_dir_all(&acc);
    }

    /// Our entries in the account's list, by name: (AppName, appid, LaunchOptions).
    fn names(acc: &Path) -> Vec<(String, u32, String)> {
        let root = parse(&fs::read(acc.join("config/shortcuts.vdf")).unwrap()).unwrap();
        shortcuts(&root)
            .iter()
            .map(|(_, v)| match v {
                Val::Map(e) => (get_str(e, "AppName").unwrap().into(), get_int(e, "appid").unwrap(), get_str(e, "LaunchOptions").unwrap().into()),
                _ => panic!(),
            })
            .collect()
    }

    #[test]
    fn profile_shortcuts_follow_the_profiles_with_their_artwork() {
        let acc = tmp("profiles");
        let l = launcher(false);
        let grid = acc.join("config").join("grid");
        let want = |names: &[(&str, &str)]| names.iter().map(|(id, n)| Wanted { id: id.to_string(), name: format!("{} ({n})", l.name) }).collect::<Vec<_>>();
        let two = want(&[("default", "Player"), ("p1a2b3c4d", "Jake")]);
        assert!(!profiles_out_of_step(&acc, &l, &two), "no launcher shortcut yet: the page offers Add to Steam");
        add_to_account(&acc, &l, &two).unwrap();
        let got = names(&acc);
        assert_eq!(got.iter().map(|(n, _, o)| (n.as_str(), o.as_str())).collect::<Vec<_>>(),
            [("Recompia Launcher", ""), ("Recompia Launcher (Player)", "--profile default"), ("Recompia Launcher (Jake)", "--profile p1a2b3c4d")]);
        let jake = got[2].1;
        for (_, id, _) in &got {
            assert!(grid.join(format!("{id}_hero.png")).is_file(), "the same artwork for each");
        }
        assert!(!profiles_out_of_step(&acc, &l, &two), "in step right after the add");
        let first = fs::read(acc.join("config/shortcuts.vdf")).unwrap();
        add_to_account(&acc, &l, &two).unwrap();
        assert_eq!(fs::read(acc.join("config/shortcuts.vdf")).unwrap(), first, "a second add writes the same bytes");
        // renamed: the same entry and app id, so the same artwork
        let renamed = want(&[("default", "Player"), ("p1a2b3c4d", "Bob")]);
        assert!(profiles_out_of_step(&acc, &l, &renamed));
        add_to_account(&acc, &l, &renamed).unwrap();
        assert_eq!(names(&acc)[2], ("Recompia Launcher (Bob)".into(), jake, "--profile p1a2b3c4d".into()));
        assert!(!profiles_out_of_step(&acc, &l, &renamed));
        // removed: its entry and its artwork go, a picture the player chose stays
        fs::write(grid.join(format!("{jake}_hero.png")), b"mine").unwrap();
        let one = &renamed[..1];
        assert!(profiles_out_of_step(&acc, &l, one));
        add_to_account(&acc, &l, one).unwrap();
        assert_eq!(names(&acc).len(), 2);
        assert!(!grid.join(format!("{jake}.png")).exists());
        assert!(grid.join(format!("{jake}_hero.png")).exists());
        // the old game shortcut's removal leaves them; the launcher's takes all ours
        assert!(!remove_from_account(&acc, &spec(false), false).unwrap());
        assert_eq!(names(&acc).len(), 2);
        add_to_account(&acc, &l, &two).unwrap();
        assert!(remove_from_account(&acc, &l, true).unwrap());
        assert!(names(&acc).is_empty());
        let _ = fs::remove_dir_all(&acc);
    }
}
