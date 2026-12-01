// SPDX-License-Identifier: GPL-3.0-or-later
//! Add to Steam, one shortcuts.vdf entry: the app id rule, the entry we add, and how an entry is found to be ours (steam.rs has the
//! calls the launcher makes, steam_account.rs the files of one account).
use crate::branding::Branding;
use crate::profiles;
use crate::steam_vdf::{get_int, get_str, set_str, shortcuts, shortcuts_mut, Val};

// ---- the app id ----
pub fn crc32(data: &[u8]) -> u32 {
    let mut crc = 0xffff_ffffu32;
    for &byte in data {
        crc ^= byte as u32;
        for _ in 0..8 {
            crc = if crc & 1 != 0 { 0xedb8_8320 ^ (crc >> 1) } else { crc >> 1 };
        }
    }
    !crc
}

/// Steam's short app id of a Non-Steam shortcut: the CRC-32 of the exe text (as written in shortcuts.vdf, with its quotes) followed by
/// the name, top bit set. It names the artwork files, and is stored in the entry as the same 32 bits.
pub fn short_id(exe: &str, name: &str) -> u32 {
    crc32(format!("{exe}{name}").as_bytes()) | 0x8000_0000
}

// ---- what is added ----
#[derive(Clone, Debug)]
pub struct Spec {
    pub name: String,
    pub exe: String,        // quoted, as Steam writes it
    pub start_dir: String,  // quoted
    pub launch: String,
    /// the artwork, and the Testing channel's names and icon
    pub look: Branding,
    /// The launcher's other file name beside it (release_names::other_name), quoted: a shortcut made under that name is ours too, and
    /// Add to Steam points it at `exe`. None for a launcher the player renamed.
    pub other_exe: Option<String>,
}

/// A new entry for `spec` with app id `appid` (short_id of the exe and name for the launcher, steam_profiles::new_id for a profile's).
pub fn entry_for(spec: &Spec, appid: u32, icon_path: &str) -> Vec<(String, Val)> {
    let s = |k: &str, v: &str| (k.to_string(), Val::Str(v.to_string()));
    let n = |k: &str, v: u32| (k.to_string(), Val::Int(v));
    vec![
        n("appid", appid),
        s("AppName", &spec.name),
        s("Exe", &spec.exe),
        s("StartDir", &spec.start_dir),
        s("icon", icon_path),
        s("ShortcutPath", ""),
        s("LaunchOptions", &spec.launch),
        n("IsHidden", 0),
        n("AllowDesktopConfig", 1),
        n("AllowOverlay", 1),
        n("OpenVR", 0),
        n("Devkit", 0),
        s("DevkitGameID", ""),
        n("DevkitOverrideAppID", 0),
        n("LastPlayTime", 0),
        s("FlatpakAppID", ""),
        ("tags".to_string(), Val::Map(Vec::new())),
    ]
}

/// How an entry is ours: it starts this launcher file, or the same launcher under its other file name.
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Ours {
    Here,
    OtherName,
}

/// Whether the entry starts this launcher file, or the same launcher under its other file name.
fn exe_of(entry: &[(String, Val)], spec: &Spec) -> Option<Ours> {
    match get_str(entry, "Exe") {
        Some(exe) if exe == spec.exe => Some(Ours::Here),
        Some(exe) if spec.other_exe.as_deref() == Some(exe) => Some(Ours::OtherName),
        _ => None,
    }
}

/// The launch option of a profile's shortcut (steam_profiles.rs): the window opens on that profile (cli::window_profile).
pub fn profile_launch(id: &str) -> String {
    format!("--profile {id}")
}

/// The profile a shortcut of `spec`'s launcher file opens the window on: LaunchOptions exactly `--profile <id>` with the shape of a
/// profile id (profiles::is_id). A player's own `--profile Jake` or `--play --profile ...` shortcut has another shape and is never ours.
pub fn profile_entry<'a>(entry: &'a [(String, Val)], spec: &Spec) -> Option<(Ours, &'a str)> {
    let id = get_str(entry, "LaunchOptions")?.strip_prefix("--profile ").filter(|id| profiles::is_id(id))?;
    Some((exe_of(entry, spec)?, id))
}

/// `spec`'s own entry: its name and launcher file. A profile's shortcut is never one, whatever its name: a profile called "Testing"
/// makes "Recompia Launcher (Testing)", the Testing channel's launcher name.
pub fn ours(entry: &[(String, Val)], spec: &Spec) -> Option<Ours> {
    if get_str(entry, "AppName") != Some(spec.name.as_str()) || profile_entry(entry, spec).is_some() {
        return None;
    }
    exe_of(entry, spec)
}

pub fn has(root: &[(String, Val)], spec: &Spec, how: Ours) -> bool {
    shortcuts(root).iter().any(|(_, e)| matches!(e, Val::Map(e) if ours(e, spec) == Some(how)))
}

/// The ids our artwork is named by: the app id of each of our entries (the one that starts this file first), or, with none, the id a
/// new entry gets.
pub fn art_ids(root: &[(String, Val)], spec: &Spec) -> Vec<u32> {
    let mut ids = Vec::new();
    for how in [Ours::Here, Ours::OtherName] {
        for (_, e) in shortcuts(root) {
            match e {
                Val::Map(e) if ours(e, spec) == Some(how) => {
                    let id = get_int(e, "appid").unwrap_or_else(|| short_id(&spec.exe, &spec.name));
                    if !ids.contains(&id) {
                        ids.push(id);
                    }
                }
                _ => {}
            }
        }
    }
    if ids.is_empty() {
        ids.push(short_id(&spec.exe, &spec.name));
    }
    ids
}

/// Points an entry at `spec`'s launcher file and folder. Everything else in it stays: the app id, and what Steam or the player set.
pub fn point_at(entry: &mut Vec<(String, Val)>, spec: &Spec) {
    set_str(entry, "Exe", &spec.exe);
    set_str(entry, "StartDir", &spec.start_dir);
}

/// Adds our entry, or updates the one we added before in place (the one that starts this file, else one under the other file name).
/// Other entries are untouched.
pub fn add_entry(root: &mut Vec<(String, Val)>, spec: &Spec, icon_path: &str) {
    let list = shortcuts_mut(root);
    let find = |how| list.iter().position(|(_, v)| matches!(v, Val::Map(e) if ours(e, spec) == Some(how)));
    if let Some(at) = find(Ours::Here).or_else(|| find(Ours::OtherName)) {
        if let Val::Map(e) = &mut list[at].1 {
            point_at(e, spec);
            set_str(e, "icon", icon_path);
            set_str(e, "LaunchOptions", &spec.launch);
        }
        return;
    }
    let entry = entry_for(spec, short_id(&spec.exe, &spec.name), icon_path);
    list.push((next_key(list), Val::Map(entry)));
}

/// The number a new entry is listed under: one past the highest.
pub fn next_key(list: &[(String, Val)]) -> String {
    list.iter().filter_map(|(k, _)| k.parse::<u32>().ok()).max().map_or(0, |m| m + 1).to_string()
}

/// Takes our entries out (under either file name); the numbers of the others are kept (Steam does not need them without gaps). True
/// when there was one.
pub fn remove_entry(root: &mut Vec<(String, Val)>, spec: &Spec) -> bool {
    let list = shortcuts_mut(root);
    let before = list.len();
    list.retain(|(_, v)| !matches!(v, Val::Map(e) if ours(e, spec).is_some()));
    list.len() != before
}

/// Our entry that starts this launcher file is there.
pub fn has_entry(root: &[(String, Val)], spec: &Spec) -> bool {
    has(root, spec, Ours::Here)
}

/// Points our entries under the other file name at this file, unless one already starts it. True when one changed.
pub fn repoint_entries(root: &mut Vec<(String, Val)>, spec: &Spec) -> bool {
    if has(root, spec, Ours::Here) {
        return false;
    }
    let mut changed = false;
    for (_, v) in shortcuts_mut(root).iter_mut() {
        match v {
            Val::Map(e) if ours(e, spec) == Some(Ours::OtherName) => {
                point_at(e, spec);
                changed = true;
            }
            _ => {}
        }
    }
    changed
}

#[cfg(test)]
pub mod testkit {
    //! What the Steam tests share: a shortcut of ours and an empty account folder.
    use std::fs;
    use std::path::PathBuf;

    use super::Spec;
    use crate::branding::Branding;

    pub const LOOK: Branding = Branding { testing: false, art: None };

    pub fn spec(testing: bool) -> Spec {
        Spec {
            name: if testing { "Recompia (Testing)" } else { "Recompia" }.into(),
            exe: "\"/home/deck/Games/Recompia/Recompia.AppImage\"".into(),
            start_dir: "\"/home/deck/Games/Recompia\"".into(),
            launch: String::new(),
            look: Branding { testing, art: None },
            other_exe: Some("\"/home/deck/Games/Recompia/PokopiaLauncher.AppImage\"".into()),
        }
    }

    /// The launcher shortcut's spec ("Recompia Launcher"), the one profile shortcuts are made from.
    pub fn launcher(testing: bool) -> Spec {
        Spec { name: if testing { "Recompia Launcher (Testing)" } else { "Recompia Launcher" }.into(), ..spec(testing) }
    }

    pub fn tmp(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("recompia-steam-test-{}-{tag}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }
}

#[cfg(test)]
mod tests {
    use super::testkit::{spec, LOOK};
    use super::*;
    use crate::steam_vdf::{parse, write, write_map};

    #[test]
    fn crc32_known_values() {
        assert_eq!(crc32(b"123456789"), 0xcbf4_3926);
        assert_eq!(crc32(b""), 0);
        // the rule: CRC-32 of exe + name, top bit set
        assert_eq!(short_id("a", "b") & 0x8000_0000, 0x8000_0000);
        assert_eq!(short_id("a", "b"), crc32(b"ab") | 0x8000_0000);
    }

    #[test]
    fn vdf_round_trip_keeps_everything() {
        let mut root = Vec::new();
        add_entry(&mut root, &spec(false), "/x/icon.png");
        let other = Spec { name: "Other Game".into(), exe: "\"/bin/other\"".into(), start_dir: "\"/bin\"".into(), launch: "-x".into(), look: LOOK, other_exe: None };
        add_entry(&mut root, &other, "");
        let bytes = write(&root);
        assert_eq!(bytes[0], 0);
        assert_eq!(*bytes.last().unwrap(), 8);
        let back = parse(&bytes).unwrap();
        assert_eq!(back, root);
        assert_eq!(write(&back), bytes);
    }

    #[test]
    fn add_replaces_ours_and_keeps_others() {
        let mut root = Vec::new();
        let other = Spec { name: "Other".into(), exe: "\"/bin/o\"".into(), start_dir: "\"/bin\"".into(), launch: "".into(), look: LOOK, other_exe: None };
        add_entry(&mut root, &other, "");
        add_entry(&mut root, &spec(false), "a");
        add_entry(&mut root, &spec(false), "b");   // the second add updates the entry, it does not make a second one
        let list = match &root[0].1 { Val::Map(m) => m.clone(), _ => panic!() };
        assert_eq!(list.len(), 2);
        assert!(has_entry(&root, &spec(false)));
        assert!(!has_entry(&root, &spec(true)));   // the Testing shortcut is a different one
        assert!(remove_entry(&mut root, &spec(false)));
        assert!(!remove_entry(&mut root, &spec(false)));
        assert!(has_entry(&root, &other));
    }

    #[test]
    fn unknown_fields_and_case_survive() {
        // an entry written by Steam with lower-case names and an extra field
        let mut b = Vec::new();
        b.extend_from_slice(&[0]); b.extend_from_slice(b"shortcuts\0");
        b.extend_from_slice(&[0]); b.extend_from_slice(b"0\0");
        b.push(1); b.extend_from_slice(b"appname\0Mine\0");
        b.push(1); b.extend_from_slice(b"exe\0\"/m\"\0");
        b.push(2); b.extend_from_slice(b"Extra\0"); b.extend_from_slice(&7u32.to_le_bytes());
        b.extend_from_slice(&[8, 8, 8]);
        let mut root = parse(&b).unwrap();
        add_entry(&mut root, &spec(false), "");
        let out = write(&root);
        let back = parse(&out).unwrap();
        let s = String::from_utf8_lossy(&out).into_owned();
        assert!(s.contains("appname") && s.contains("Extra") && s.contains("Recompia"));
        assert_eq!(back, root);
    }

    /// One shortcut as Steam itself writes it when a player adds a game by hand: a random app id (not the CRC rule), StartDir without
    /// quotes and with a trailing separator, `sortas`, a play time, a tag.
    fn steam_written_entry(out: &mut Vec<u8>, key: &str, appid: u32, name: &str) {
        let s = |out: &mut Vec<u8>, k: &str, v: &str| {
            out.push(1);
            out.extend_from_slice(k.as_bytes());
            out.push(0);
            out.extend_from_slice(v.as_bytes());
            out.push(0);
        };
        let n = |out: &mut Vec<u8>, k: &str, v: u32| {
            out.push(2);
            out.extend_from_slice(k.as_bytes());
            out.push(0);
            out.extend_from_slice(&v.to_le_bytes());
        };
        out.push(0);
        out.extend_from_slice(key.as_bytes());
        out.push(0);
        n(out, "appid", appid);
        s(out, "AppName", name);
        s(out, "Exe", &format!("\"C:\\Games\\{name}\\game.exe\""));
        s(out, "StartDir", &format!("C:\\Games\\{name}\\"));
        for k in ["icon", "ShortcutPath", "LaunchOptions"] {
            s(out, k, "");
        }
        for (k, v) in [("IsHidden", 0), ("AllowDesktopConfig", 1), ("AllowOverlay", 1), ("OpenVR", 0), ("Devkit", 0)] {
            n(out, k, v);
        }
        s(out, "DevkitGameID", "");
        n(out, "DevkitOverrideAppID", 0);
        n(out, "LastPlayTime", 0x6900_0000);
        s(out, "FlatpakAppID", "");
        s(out, "sortas", "");
        out.push(0);
        out.extend_from_slice(b"tags\0");
        s(out, "0", "Favorites");
        out.extend_from_slice(&[8, 8]); // tags, entry
    }

    #[test]
    fn a_file_steam_wrote_keeps_its_bytes() {
        let mut steam = Vec::new();
        steam.extend_from_slice(b"\0shortcuts\0");
        steam_written_entry(&mut steam, "0", 0x8123_4567, "First Game");
        steam_written_entry(&mut steam, "1", 0x9abc_def0, "Second Game");
        steam.extend_from_slice(&[8, 8]); // shortcuts, root
        let mut root = parse(&steam).unwrap();
        assert_eq!(write(&root), steam, "read and written back unchanged");
        // ours goes after Steam's entries as "2": the old bytes stay as they were, up to the two closing marks
        add_entry(&mut root, &spec(false), "");
        let added = write(&root);
        assert_eq!(&added[..steam.len() - 2], &steam[..steam.len() - 2]);
        let mut ours = b"\x002\0".to_vec();
        write_map(&mut ours, &entry_for(&spec(false), short_id(&spec(false).exe, &spec(false).name), ""));
        assert_eq!(&added[steam.len() - 2..added.len() - 2], &ours[..]);
        assert_eq!(&added[added.len() - 2..], &[8, 8]);
        // the stored app id is the one the art is named after
        let back = parse(&added).unwrap();
        let Val::Map(list) = &back[0].1 else { panic!() };
        let Val::Map(entry) = &list[2].1 else { panic!() };
        assert_eq!(entry[0], ("appid".into(), Val::Int(short_id(&spec(false).exe, &spec(false).name))));
        // and removing it gives Steam's file back byte for byte
        assert!(remove_entry(&mut root, &spec(false)));
        assert_eq!(write(&root), steam);
    }

    #[test]
    fn a_renamed_launcher_has_no_other_name_and_other_games_are_never_ours() {
        let mut root = Vec::new();
        let mut mine = spec(false);
        let stranger = Spec { exe: mine.other_exe.clone().unwrap(), name: "Another game".into(), ..spec(false) };
        add_entry(&mut root, &stranger, "");
        assert!(!repoint_entries(&mut root, &mine), "another game starting the same file is not ours");
        mine.other_exe = None;
        let mut old = spec(false);
        old.exe = old.other_exe.take().unwrap();
        add_entry(&mut root, &old, "");
        assert!(!repoint_entries(&mut root, &mine), "a launcher the player renamed knows no other name");
        assert_eq!(shortcuts(&root).len(), 2);
    }
}
