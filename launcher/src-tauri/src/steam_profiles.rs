// SPDX-License-Identifier: GPL-3.0-or-later
//! Add to Steam, one shortcut per profile: with two or more profiles (profiles.rs), Add to Steam also adds "<launcher shortcut name>
//! (<profile name>)" for each, e.g. "Recompia Launcher (Jake)". It starts the launcher with `--profile <id>`, which opens the window
//! on that profile (cli::window_profile), so the update check still runs and the player presses Play.
//!
//! An entry is a profile's when it starts this launcher file (or its other file name) with LaunchOptions exactly `--profile <id>`
//! (steam_entry::profile_entry). The id does not change when the profile is renamed, so the entry is renamed in place and keeps its
//! app id (Steam's play time, collections, controller layout, and the artwork named by the id). An entry whose profile is gone is
//! taken out with its artwork. The match ignores the name, so the shortcuts follow a channel change and are renamed with it.
use std::path::Path;

use crate::profiles;
use crate::steam_entry::{entry_for, next_key, point_at, profile_entry, profile_launch, short_id, Ours, Spec};
use crate::steam_vdf::{get_int, set_str, shortcuts, shortcuts_mut, Val};

/// One profile shortcut Add to Steam makes.
#[derive(Clone, Debug, PartialEq)]
pub struct Wanted {
    /// the profile's id: the launch option and what the entry is known by
    pub id: String,
    /// the shortcut's name in Steam
    pub name: String,
}

/// The profile shortcuts to make beside `launcher_name`'s: one per profile when the player has made two or more, else none. A profile
/// whose id lacks the id shape (a hand-edited profiles.json) gets none: its entry would never be known as ours again, and every Add
/// would make another.
pub fn wanted(dir: &Path, launcher_name: &str) -> Vec<Wanted> {
    if !profiles::exists(dir) {
        return Vec::new();
    }
    let store = profiles::load(dir);
    if store.profiles.len() < 2 {
        return Vec::new();
    }
    store.profiles.iter().filter(|p| profiles::is_id(&p.id)).map(|p| Wanted { id: p.id.clone(), name: format!("{launcher_name} ({})", p.name) }).collect()
}

/// The app id a new profile entry gets: from its launch option, which holds the profile's id, not from its name. A renamed profile's
/// entry keeps the id it had, so a new profile given the old name must not get the same one.
pub fn new_id(launcher: &Spec, id: &str) -> u32 {
    short_id(&launcher.exe, &profile_launch(id))
}

/// What `sync` did: the app ids of our profile entries afterwards (their artwork is written) and of those it took out.
#[derive(Debug, Default, PartialEq)]
pub struct Synced {
    pub kept: Vec<u32>,
    pub dropped: Vec<u32>,
}

/// Makes our profile entries the `wanted` ones: each named and pointed at the launcher file, an entry added for a profile without one,
/// and the entries of profiles that are gone taken out. `icon_of`: an app id's icon file. Other entries are untouched.
pub fn sync(root: &mut Vec<(String, Val)>, launcher: &Spec, wanted: &[Wanted], icon_of: impl Fn(u32) -> String) -> Synced {
    let list = shortcuts_mut(root);
    let mut synced = Synced::default();
    let mut present = Vec::new();
    list.retain_mut(|(_, v)| {
        let Val::Map(e) = v else { return true };
        let Some((_, id)) = profile_entry(e, launcher) else { return true };
        let id = id.to_string();
        let appid = get_int(e, "appid").unwrap_or_else(|| new_id(launcher, &id));
        let Some(w) = wanted.iter().find(|w| w.id == id) else {
            synced.dropped.push(appid);
            return false;
        };
        point_at(e, launcher);
        set_str(e, "AppName", &w.name);
        set_str(e, "icon", &icon_of(appid));
        synced.kept.push(appid);
        present.push(id);
        true
    });
    for w in wanted.iter().filter(|w| !present.contains(&w.id)) {
        let appid = new_id(launcher, &w.id);
        let spec = Spec { name: w.name.clone(), launch: profile_launch(&w.id), ..launcher.clone() };
        let entry = entry_for(&spec, appid, &icon_of(appid));
        list.push((next_key(list), Val::Map(entry)));
        synced.kept.push(appid);
    }
    synced
}

/// True when `sync` would change our profile entries: one is missing, renamed, under the other file name, or for a profile that is
/// gone. The page then offers Update.
pub fn out_of_step(root: &[(String, Val)], launcher: &Spec, wanted: &[Wanted], icon_of: impl Fn(u32) -> String) -> bool {
    let mut after = root.to_vec();
    sync(&mut after, launcher, wanted, icon_of);
    shortcuts(&after) != shortcuts(root)
}

/// Takes all our profile entries out. The app ids of those taken out.
pub fn remove_all(root: &mut Vec<(String, Val)>, launcher: &Spec) -> Vec<u32> {
    sync(root, launcher, &[], |_| String::new()).dropped
}

/// The app ids of our profile entries (the artwork a channel change replaces).
pub fn art_ids(root: &[(String, Val)], launcher: &Spec) -> Vec<u32> {
    shortcuts(root)
        .iter()
        .filter_map(|(_, v)| match v {
            Val::Map(e) => profile_entry(e, launcher).map(|(_, id)| get_int(e, "appid").unwrap_or_else(|| new_id(launcher, id))),
            _ => None,
        })
        .collect()
}

/// Points our profile entries under the launcher's other file name at this file (rename_migrate.rs). True when one changed.
pub fn repoint(root: &mut Vec<(String, Val)>, launcher: &Spec) -> bool {
    let mut changed = false;
    for (_, v) in shortcuts_mut(root).iter_mut() {
        if let Val::Map(e) = v {
            if matches!(profile_entry(e, launcher), Some((Ours::OtherName, _))) {
                point_at(e, launcher);
                changed = true;
            }
        }
    }
    changed
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::steam_entry::testkit::{launcher, tmp};
    use crate::steam_entry::{add_entry, has_entry, remove_entry};
    use crate::steam_vdf::get_str;

    fn two(a: &str, b: &str) -> Vec<Wanted> {
        let l = launcher(false);
        [("default", a), ("p1a2b3c4d", b)].iter().map(|(id, n)| Wanted { id: id.to_string(), name: format!("{} ({n})", l.name) }).collect()
    }

    fn icon(id: u32) -> String {
        format!("/grid/{id}_icon.png")
    }

    /// Our profile entries, by id: (AppName, appid).
    fn ours_by_id(root: &[(String, Val)]) -> Vec<(String, String, u32)> {
        let l = launcher(false);
        shortcuts(root)
            .iter()
            .filter_map(|(_, v)| match v {
                Val::Map(e) => profile_entry(e, &l).map(|(_, id)| (id.to_string(), get_str(e, "AppName").unwrap().to_string(), get_int(e, "appid").unwrap())),
                _ => None,
            })
            .collect()
    }

    /// A shortcut someone else made: a name, an exe and launch options.
    fn other(root: &mut Vec<(String, Val)>, name: &str, exe: &str, launch: &str) {
        let spec = Spec { name: name.into(), exe: exe.into(), launch: launch.into(), other_exe: None, ..launcher(false) };
        let list = shortcuts_mut(root);
        let entry = entry_for(&spec, 0x8765_4321, "");
        list.push((next_key(list), Val::Map(entry)));
    }

    #[test]
    fn two_profiles_get_one_shortcut_each_beside_the_launcher() {
        let l = launcher(false);
        let mut root = Vec::new();
        add_entry(&mut root, &l, "");
        let synced = sync(&mut root, &l, &two("Player", "Jake"), icon);
        let got = ours_by_id(&root);
        assert_eq!(got.iter().map(|(id, n, _)| (id.as_str(), n.as_str())).collect::<Vec<_>>(), [("default", "Recompia Launcher (Player)"), ("p1a2b3c4d", "Recompia Launcher (Jake)")]);
        assert_eq!(synced.kept, [new_id(&l, "default"), new_id(&l, "p1a2b3c4d")]);
        assert!(has_entry(&root, &l), "the launcher's own entry stays, and is not taken for a profile's");
        let Val::Map(list) = &root[0].1 else { panic!() };
        let jake = match &list[2].1 { Val::Map(e) => e, _ => panic!() };
        assert_eq!(get_str(jake, "LaunchOptions"), Some("--profile p1a2b3c4d"));
        assert_eq!(get_str(jake, "Exe"), Some(l.exe.as_str()));
        assert_eq!(get_str(jake, "icon"), Some(icon(new_id(&l, "p1a2b3c4d")).as_str()));
        assert!(!out_of_step(&root, &l, &two("Player", "Jake"), icon), "in step right after the add");
        let once = root.clone();
        sync(&mut root, &l, &two("Player", "Jake"), icon);
        assert_eq!(root, once, "a second add changes nothing");
    }

    #[test]
    fn a_renamed_profile_renames_its_shortcut_in_place_and_keeps_its_id() {
        let l = launcher(false);
        let mut root = Vec::new();
        sync(&mut root, &l, &two("Player", "Jake"), icon);
        let jake_id = ours_by_id(&root)[1].2;
        assert!(out_of_step(&root, &l, &two("Player", "Bob"), icon));
        sync(&mut root, &l, &two("Player", "Bob"), icon);
        assert_eq!(ours_by_id(&root)[1], ("p1a2b3c4d".into(), "Recompia Launcher (Bob)".into(), jake_id));
        assert_eq!(shortcuts(&root).len(), 2, "renamed, not added again");
        // a new profile given the old name gets its own app id (and artwork), not the renamed one's
        let mut three = two("Player", "Bob");
        three.push(Wanted { id: "p99887766".into(), name: "Recompia Launcher (Jake)".into() });
        sync(&mut root, &l, &three, icon);
        assert_ne!(ours_by_id(&root)[2].2, jake_id);
        // the channel's name follows on the next add
        let testing: Vec<Wanted> = three.iter().map(|w| Wanted { name: w.name.replace("Launcher (", "Launcher (Testing) ("), ..w.clone() }).collect();
        sync(&mut root, &l, &testing, icon);
        assert_eq!(ours_by_id(&root)[1], ("p1a2b3c4d".into(), "Recompia Launcher (Testing) (Bob)".into(), jake_id));
    }

    #[test]
    fn a_removed_profile_loses_its_shortcut_and_one_profile_needs_none() {
        let l = launcher(false);
        let mut root = Vec::new();
        sync(&mut root, &l, &two("Player", "Jake"), icon);
        let jake_id = ours_by_id(&root)[1].2;
        let one = &two("Player", "Jake")[..1];
        assert!(out_of_step(&root, &l, one, icon));
        assert_eq!(sync(&mut root, &l, one, icon).dropped, [jake_id]);
        assert_eq!(ours_by_id(&root).len(), 1);
        // back to one profile: Add to Steam makes no profile shortcut, and takes out the ones it made
        assert_eq!(sync(&mut root, &l, &[], icon).dropped.len(), 1);
        assert!(shortcuts(&root).is_empty());
    }

    #[test]
    fn other_shortcuts_are_never_touched() {
        let l = launcher(false);
        let mut root = Vec::new();
        other(&mut root, "My Game", "\"C:\\Games\\game.exe\"", "--profile p1a2b3c4d");     // another exe
        other(&mut root, "Jake's", &l.exe, "--profile Jake");                              // a player's own window shortcut, by name
        other(&mut root, "Jake plays", &l.exe, "--play --profile p1a2b3c4d");              // a player's own --play shortcut
        other(&mut root, "Odd", &l.exe, "--profile p1a2b3c4d --updated");                  // not exactly the option
        let before = root.clone();
        sync(&mut root, &l, &two("Player", "Jake"), icon);
        assert_eq!(&shortcuts(&root)[..4], shortcuts(&before), "the four stay as they were");
        assert_eq!(shortcuts(&root).len(), 6);
        assert_eq!(remove_all(&mut root, &l).len(), 2);
        assert_eq!(root, before, "taking ours out leaves exactly the others");
        assert!(art_ids(&before, &l).is_empty());
    }

    #[test]
    fn remove_takes_all_ours_and_a_profile_called_testing_is_not_a_launcher() {
        let (l, lt) = (launcher(false), launcher(true));
        let mut root = Vec::new();
        add_entry(&mut root, &l, "");
        // a profile called "Testing" is "Recompia Launcher (Testing)": the Testing channel's launcher name
        sync(&mut root, &l, &two("Player", "Testing"), icon);
        assert!(!has_entry(&root, &lt), "its shortcut is not the Testing launcher's");
        add_entry(&mut root, &lt, "");
        assert_eq!(ours_by_id(&root).len(), 2, "adding the Testing launcher leaves it a profile shortcut");
        assert!(remove_entry(&mut root, &lt));
        assert_eq!(ours_by_id(&root).len(), 2, "and removing the Testing launcher leaves it too");
        let ids = art_ids(&root, &l);
        assert_eq!(remove_all(&mut root, &l), ids);
        assert!(ours_by_id(&root).is_empty() && has_entry(&root, &l));
    }

    #[test]
    fn entries_under_the_other_file_name_are_pointed_here() {
        let l = launcher(false);
        let mut old = l.clone();
        old.exe = old.other_exe.take().unwrap();
        let mut root = Vec::new();
        sync(&mut root, &Spec { other_exe: Some(l.exe.clone()), ..old.clone() }, &two("Player", "Jake"), icon);
        let ids: Vec<u32> = ours_by_id(&root).iter().map(|(_, _, id)| *id).collect();
        assert!(repoint(&mut root, &l));
        assert!(!repoint(&mut root, &l), "once");
        for (_, v) in shortcuts(&root) {
            let Val::Map(e) = v else { panic!() };
            assert_eq!(get_str(e, "Exe"), Some(l.exe.as_str()));
        }
        assert_eq!(ours_by_id(&root).iter().map(|(_, _, id)| *id).collect::<Vec<_>>(), ids, "each keeps its app id");
    }

    #[test]
    fn wanted_needs_two_profiles() {
        let dir = tmp("profiles-wanted");
        assert!(wanted(&dir, "Recompia Launcher").is_empty(), "no profiles.json");
        profiles::add(&dir, "Jake").unwrap();
        let w = wanted(&dir, "Recompia Launcher (Testing)");
        assert_eq!(w.len(), 2);
        assert_eq!(w[0], Wanted { id: "default".into(), name: "Recompia Launcher (Testing) (Player)".into() });
        assert_eq!(w[1].name, "Recompia Launcher (Testing) (Jake)");
        assert!(profiles::is_id(&w[1].id));
        // an id of another shape gets no shortcut
        let json = std::fs::read_to_string(dir.join(crate::profile_store::FILE)).unwrap().replace(&w[1].id, "jake");
        std::fs::write(dir.join(crate::profile_store::FILE), json).unwrap();
        std::fs::rename(crate::profile_store::folder(&dir, &w[1].id), crate::profile_store::folder(&dir, "jake")).unwrap();
        assert_eq!(wanted(&dir, "Recompia Launcher").len(), 1);
        profiles::remove(&dir, "jake").unwrap();
        assert!(wanted(&dir, "Recompia Launcher").is_empty(), "one profile left");
        let _ = std::fs::remove_dir_all(&dir);
    }
}
