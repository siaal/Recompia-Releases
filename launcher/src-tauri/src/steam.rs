//! Add to Steam: puts the launcher into Steam as a Non-Steam Game ("Recompia Launcher", or "Recompia Launcher (Testing)" on the Testing
//! channel), with no launch options, and copies the artwork into Steam's `grid` folder, so Game Mode and Big Picture show it without a
//! search. The shortcut opens the launcher window, which checks for updates before Play. Older launchers also added a game shortcut
//! ("Recompia") that started the game without the window; it is no longer added, but it is still found and can be removed.
//! With two or more profiles, Add to Steam also adds one shortcut per profile that opens the window on it (steam_profiles.rs).
//!
//! steam_entry.rs has the entry we add and how one is found to be ours, steam_account.rs the files of one account.
use std::fs;
use std::path::{Path, PathBuf};

use crate::branding::Branding;

use serde::Serialize;

use crate::release_names::{self, Host};
use crate::steam_account::{add_to_account, art_files, load_root, profiles_out_of_step, remove_from_account, repoint_account, write_atomic};
use crate::steam_dirs::{accounts, roots, steam_running};
use crate::steam_entry::{art_ids, has, has_entry, Ours, Spec};
use crate::steam_profiles;

// ---- what the launcher calls ----
#[derive(Serialize, Default, Clone, Debug)]
pub struct Status {
    pub found: bool,
    pub running: bool,
    pub accounts: usize,
    /// Accounts that still have the old game shortcut (added by an earlier launcher; it started the game without the window).
    pub game_added: usize,
    /// Accounts that have the shortcut that opens the launcher window.
    pub launcher_added: usize,
    /// Accounts whose game or launcher shortcut starts the launcher's other file name and none starts this one (made before the
    /// release rename; the small starter under the old name keeps it working). Add to Steam points it here and keeps its app id.
    pub game_other_name: usize,
    pub launcher_other_name: usize,
    /// Accounts with the launcher shortcut whose profile shortcuts are not the ones Add to Steam makes (one per profile when there are
    /// two or more, steam_profiles.rs): one is missing, renamed, or for a profile that is gone. The page offers Update.
    pub profiles_out_of_step: usize,
    pub game_name: String,
    pub launcher_name: String,
}

/// Which shortcut: the launcher window, or the old game shortcut an earlier launcher added (found and removed, never added).
#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Target {
    /// The old "Recompia" shortcut. Only used to find it and remove it.
    Game,
    Launcher,
}

impl Target {
    pub fn parse(s: &str) -> Result<Target, String> {
        match s {
            "game" => Ok(Target::Game),
            "launcher" => Ok(Target::Launcher),
            other => Err(format!("unknown Steam target \"{other}\"")),
        }
    }
}

/// The shortcut for this launcher's own file (the AppImage when run from one). The launcher shortcut is "Recompia Launcher" and has no
/// launch option. The old game shortcut ("Recompia", the name the game goes by) is the same file under another name; it is matched by
/// name and exe, so its old launch option does not matter.
pub fn spec_here(look: &Branding, target: Target) -> Result<Spec, String> {
    let exe = std::env::var_os("APPIMAGE")
        .map(PathBuf::from)
        .filter(|p| p.is_file())
        .or_else(|| std::env::current_exe().ok())
        .ok_or("could not find this launcher's own path")?;
    let dir = exe.parent().map(Path::to_path_buf).unwrap_or_default();
    let other_exe = release_names::other_name(&exe, Host::HERE).map(|p| format!("\"{}\"", p.display()));
    Ok(Spec {
        name: shortcut_name(look.testing, target),
        exe: format!("\"{}\"", exe.display()),
        start_dir: format!("\"{}\"", dir.display()),
        launch: String::new(),
        look: look.clone(),
        other_exe,
    })
}

pub fn shortcut_name(testing: bool, target: Target) -> String {
    match (target, testing) {
        (Target::Game, false) => "Recompia".into(),
        (Target::Game, true) => "Recompia (Testing)".into(),
        (Target::Launcher, false) => "Recompia Launcher".into(),
        (Target::Launcher, true) => "Recompia Launcher (Testing)".into(),
    }
}

fn all_accounts() -> Vec<PathBuf> {
    roots().iter().flat_map(|r| accounts(r)).collect()
}

/// Accounts with our entry that starts this file, and accounts with only one under the other file name.
fn count_added(accs: &[PathBuf], spec: &Result<Spec, String>) -> (usize, usize) {
    let Ok(s) = spec else { return (0, 0) };
    let (mut here, mut other) = (0, 0);
    for root in accs.iter().filter_map(|a| load_root(&a.join("config").join("shortcuts.vdf")).ok()) {
        if has_entry(&root, s) {
            here += 1;
        } else if has(&root, s, Ours::OtherName) {
            other += 1;
        }
    }
    (here, other)
}

/// Accounts with our launcher entry whose profile entries Add to Steam would change.
fn count_out_of_step(accs: &[PathBuf], spec: &Result<Spec, String>, game_dir: &Path) -> usize {
    let Ok(s) = spec else { return 0 };
    let wanted = steam_profiles::wanted(game_dir, &s.name);
    accs.iter().filter(|a| profiles_out_of_step(a, s, &wanted)).count()
}

/// `game_dir`: where profiles.json is (the profile shortcuts).
pub fn status(look: &Branding, game_dir: &Path) -> Status {
    let testing = look.testing;
    let accs = all_accounts();
    let (game_added, game_other_name) = count_added(&accs, &spec_here(look, Target::Game));
    let launcher = spec_here(look, Target::Launcher);
    let (launcher_added, launcher_other_name) = count_added(&accs, &launcher);
    Status {
        found: !roots().is_empty() && !accs.is_empty(),
        running: steam_running(),
        accounts: accs.len(),
        game_added,
        launcher_added,
        game_other_name,
        launcher_other_name,
        profiles_out_of_step: count_out_of_step(&accs, &launcher, game_dir),
        game_name: shortcut_name(testing, Target::Game),
        launcher_name: shortcut_name(testing, Target::Launcher),
    }
}

/// Adds the launcher shortcut for every Steam account, and one per profile when `game_dir` has two or more (steam_profiles.rs).
pub fn add(look: &Branding, game_dir: &Path) -> Result<String, String> {
    if steam_running() {
        return Err("Close Steam first (Steam, Exit), then press the button again. Steam only saves its shortcut list when it closes.".into());
    }
    let accs = all_accounts();
    if accs.is_empty() {
        return Err("Steam was not found on this PC, or nobody has signed in to it yet. Start Steam once, sign in, close it, and try again.".into());
    }
    let spec = spec_here(look, Target::Launcher)?;
    let profiles = steam_profiles::wanted(game_dir, &spec.name);
    for a in &accs {
        add_to_account(a, &spec, &profiles)?;
    }
    Ok(format!("Added \"{}\" to Steam for {} account{}. Start Steam again to see it, with its artwork.", spec.name, accs.len(), if accs.len() == 1 { "" } else { "s" }))
}

/// Removing the launcher shortcut also removes its profile shortcuts.
pub fn remove(look: &Branding, target: Target) -> Result<String, String> {
    if steam_running() {
        return Err("Close Steam first (Steam, Exit), then press the button again.".into());
    }
    let spec = spec_here(look, target)?;
    let mut n = 0;
    for a in all_accounts() {
        if remove_from_account(&a, &spec, target == Target::Launcher)? {
            n += 1;
        }
    }
    Ok(if n == 0 { "It was not in Steam.".into() } else { format!("Removed \"{}\" from Steam. Start Steam again.", spec.name) })
}

/// After a channel change: the shortcuts already in Steam get the channel's artwork. Only pictures that are still ours are replaced (a
/// player's own art from SteamGridDB stays), and shortcuts.vdf is not touched, so Steam may run; it shows the new pictures after a restart.
pub fn refresh_art(look: &Branding) -> Result<(), String> {
    for target in [Target::Game, Target::Launcher] {
        let spec = spec_here(look, target)?;
        for account in all_accounts() {
            let cfg = account.join("config");
            // read only: Steam may run
            let root = load_root(&cfg.join("shortcuts.vdf")).unwrap_or_default();
            let grid = cfg.join("grid");
            let mut ids = art_ids(&root, &spec);
            if target == Target::Launcher {
                ids.extend(steam_profiles::art_ids(&root, &spec));
            }
            for (path, kind) in ids.into_iter().flat_map(|id| art_files(&grid, id)) {
                let want = look.steam_art(kind);
                match fs::read(&path) {
                    Ok(cur) if cur != want && look.is_our_steam_art(kind, &cur) => {
                        look.note_steam_art(kind)?;
                        write_atomic(&path, want)?
                    }
                    _ => {}
                }
            }
        }
    }
    Ok(())
}

/// What `repoint_here` did.
#[derive(Debug, PartialEq)]
pub enum Repointed {
    /// Steam runs, so nothing was changed (it writes its own copy of the list back when it closes); Add to Steam does it later.
    SteamRunning,
    /// The number of accounts whose list changed.
    Accounts(usize),
}

/// After the launcher's file was renamed (rename_migrate.rs): our shortcuts, of both channels, that start the launcher's other file
/// name in this folder start this file. Only Exe and StartDir change, so each keeps its app id and with it Steam's play time,
/// collections, controller layout and the artwork named by it.
pub fn repoint_here() -> Result<Repointed, String> {
    if steam_running() {
        return Ok(Repointed::SteamRunning);
    }
    let mut specs = Vec::new();
    for testing in [false, true] {
        for target in [Target::Game, Target::Launcher] {
            specs.push(spec_here(&Branding { testing, art: None }, target)?);
        }
    }
    let mut n = 0;
    for account in all_accounts() {
        if repoint_account(&account, &specs)? {
            n += 1;
        }
    }
    Ok(Repointed::Accounts(n))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::steam_entry::testkit::{tmp, LOOK};
    use crate::steam_entry::short_id;
    use crate::steam_vdf::parse;

    #[test]
    fn the_old_game_shortcut_is_still_found_and_removed() {
        let g = shortcut_name(false, Target::Game);
        let l = shortcut_name(false, Target::Launcher);
        assert_eq!(g, "Recompia");
        assert_eq!(l, "Recompia Launcher");
        assert_eq!(shortcut_name(true, Target::Game), "Recompia (Testing)");
        assert_eq!(shortcut_name(true, Target::Launcher), "Recompia Launcher (Testing)");
        assert!(Target::parse("game").is_ok() && Target::parse("launcher").is_ok() && Target::parse("x").is_err());
        let acc = tmp("two");
        let exe = "\"/h/PokopiaLauncher.AppImage\"".to_string();
        // what an earlier launcher wrote: the game shortcut with its start option; the launcher's own spec for it has none and must still match
        let game = Spec { name: g, exe: exe.clone(), start_dir: "\"/h\"".into(), launch: "--play".into(), look: LOOK, other_exe: None };
        let launcher = Spec { name: l, exe, start_dir: "\"/h\"".into(), launch: String::new(), look: LOOK, other_exe: None };
        assert_ne!(short_id(&game.exe, &game.name), short_id(&launcher.exe, &launcher.name));
        add_to_account(&acc, &game, &[]).unwrap();
        add_to_account(&acc, &launcher, &[]).unwrap();
        let root = parse(&fs::read(acc.join("config/shortcuts.vdf")).unwrap()).unwrap();
        assert!(has_entry(&root, &game) && has_entry(&root, &launcher));
        // removing one leaves the other
        let plain = Spec { name: game.name.clone(), exe: game.exe.clone(), start_dir: game.start_dir.clone(), launch: String::new(), look: LOOK, other_exe: None };
        assert!(remove_from_account(&acc, &plain, false).unwrap());
        let root = parse(&fs::read(acc.join("config/shortcuts.vdf")).unwrap()).unwrap();
        assert!(!has_entry(&root, &game) && has_entry(&root, &launcher));
        let _ = fs::remove_dir_all(&acc);
    }
}
