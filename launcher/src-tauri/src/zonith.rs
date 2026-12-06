// SPDX-License-Identifier: GPL-3.0-or-later
//! Zonith, the launcher's second game. The launcher keeps Zonith's own setup app up to date and opens it to build the game from the
//! player's files; once the game is built the launcher starts the game itself. This file is the pure part: the release list, which
//! release this platform installs (the release list itself is gh_product.rs), what the launcher downloaded (`<data>/zonith/current.json`), the game the setup built (`find_game`)
//! and the progress the page shows. The commands are zonith_cmds.rs.

use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

/// The one place Zonith's repository is named (a macro so RELEASES_URL can be built from it at compile time).
macro_rules! zonith_repo {
    () => {
        "siaal/Zonith-Releases"
    };
}

/// The repository whose releases the launcher installs Zonith's setup from. Its releases must be immutable and attested by its own
/// `.github/workflows/release.yml` (attest.rs `verify_release`), or the download is refused (`verify_origin`).
pub const REPO: &str = zonith_repo!();

/// Unauthenticated: until the repository is public this answers 404, which is "not public yet".
pub const RELEASES_URL: &str = concat!("https://api.github.com/repos/", zonith_repo!(), "/releases?per_page=20");

/// The setup file this platform downloads (by the end of its name).
pub const ASSET_SUFFIX: &str = if cfg!(windows) { "-windows.zip" } else { ".AppImage" };

/// Zonith has Windows and Linux builds only.
pub const SUPPORTED: bool = cfg!(any(windows, target_os = "linux"));

/// What the launcher downloaded last, in `<data>/zonith/`.
pub const CURRENT_FILE: &str = "current.json";

/// The folder the Windows zip holds, with TotK-Setup.exe in it.
pub const WINDOWS_ROOT: &str = "TotK-Setup-windows";
pub const WINDOWS_EXE: &str = "TotK-Setup.exe";

pub use crate::gh_product::{parse_releases, safe_tag, GhRelease, Latest, ReleaseRow};

/// The `zonith-progress` payload.
pub type ZonithProgress = crate::gh_product::Progress;

/// The releases, newest first.
pub fn rows(list: &[GhRelease]) -> Vec<ReleaseRow> {
    crate::gh_product::rows(list, "Zonith")
}

/// The newest non-prerelease with this platform's setup and its digest.
pub fn latest(list: &[GhRelease], suffix: &str) -> Option<Latest> {
    crate::gh_product::latest(list, suffix, "Zonith", |_| true)
}

/// The proof, before anything is downloaded, that `l`'s setup with checksum `l.sha256` is the release's own: the release is immutable,
/// and `attested` (attest.rs `verify_release` for REPO) accepts the setup's build attestation. Err: the player's message.
pub fn verify_origin(l: &Latest, attested: impl FnOnce(&str) -> Result<(), String>) -> Result<(), String> {
    if !l.immutable {
        eprintln!("zonith.verify_origin.not_immutable tag={}", l.tag);
        return Err(format!("Zonith {} is not locked (immutable) on GitHub, so its files could still be replaced. The launcher only installs locked releases. Nothing was changed.", l.tag));
    }
    if let Err(e) = attested(&l.sha256) {
        eprintln!("zonith.verify_origin.not_attested tag={} asset={} reason={}", l.tag, l.asset, e);
        return Err(format!("The Zonith setup {} could not be proven to be built by {}'s release workflow: {}. Nothing was changed.", l.tag, REPO, e));
    }
    eprintln!("zonith.verify_origin.ok tag={} asset={}", l.tag, l.asset);
    Ok(())
}

#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
pub struct Current {
    pub tag: String,
    /// the release file it came from (the AppImage on Linux, the zip on Windows)
    #[serde(default)]
    pub asset: String,
}

/// The setup app to start, in the launcher's Zonith folder: Windows `<tag>/TotK-Setup-windows/TotK-Setup.exe`; Linux the AppImage at the
/// folder's top, always at the same path, because the rebuild command Zonith writes into an install starts that file (docs/installer.md).
pub fn app_path(zonith: &Path, c: &Current) -> std::path::PathBuf {
    if cfg!(windows) { zonith.join(safe_tag(&c.tag)).join(WINDOWS_ROOT).join(WINDOWS_EXE) } else { zonith.join(&c.asset) }
}

/// What the launcher downloaded: current.json, when its setup app is still there.
pub fn read_current(zonith: &Path) -> Option<Current> {
    let c: Current = serde_json::from_str(&std::fs::read_to_string(zonith.join(CURRENT_FILE)).ok()?).ok()?;
    if c.tag.is_empty() {
        return None;
    }
    app_path(zonith, &c).is_file().then_some(c)
}

/// The release tag is newer than the downloaded one ("v0.5.1" against "0.5.0"; releases::Version drops a leading v).
pub fn update_available(installed: &str, tag: &str) -> bool {
    crate::releases::is_newer(tag, installed)
}

/// The file Zonith's setup writes at the top of every game folder it installs (docs/installer.md).
pub const INSTALL_MARKER: &str = "totk-install.json";

/// The game's file in the install folder.
pub const GAME_EXE: &str = if cfg!(windows) { "totk.exe" } else { "totk" };

/// The game Zonith's setup built, as its own files tell it (Zonith docs/installer.md, "Starting the game from another program").
#[derive(Clone, Debug, PartialEq)]
pub struct Game {
    /// the install folder
    pub dir: PathBuf,
    /// the Zonith release whose setup last finished on it ("0.5.1")
    pub release: String,
    /// the game is built: a setup run finished and the game's file is there
    pub ready: bool,
}

/// The file Zonith's setup records its last install folder in: `%LOCALAPPDATA%\TotK Recomp\setup.json` on Windows, elsewhere
/// `$XDG_STATE_HOME/totk-recomp/setup.json` (default `~/.local/state`). TOTK_SETUP_RECENT names another file, for the setup and for us.
pub fn recent_file() -> Option<PathBuf> {
    let var = |k: &str| std::env::var_os(k).filter(|v| !v.is_empty()).map(PathBuf::from);
    if let Some(p) = var("TOTK_SETUP_RECENT") {
        return Some(p);
    }
    if cfg!(windows) {
        return Some(var("LOCALAPPDATA")?.join("TotK Recomp").join("setup.json"));
    }
    let state = var("XDG_STATE_HOME").or_else(|| Some(var("HOME")?.join(".local").join("state")))?;
    Some(state.join("totk-recomp").join("setup.json"))
}

/// The install the setup last ran on: `dest` of `recent`, when that folder holds an INSTALL_MARKER. The setup records the folder when
/// the player presses Start, so it may be unfinished: `ready` needs the game's file and the marker's `complete` not false (true once a
/// setup run finished; a marker from Zonith 0.5.1 or older has no such entry, and there the game's file alone decides).
pub fn read_game(recent: &Path) -> Option<Game> {
    let dir = PathBuf::from(read_json(recent)?.get("dest")?.as_str()?);
    if !dir.is_absolute() {
        return None;
    }
    let state = read_json(&dir.join(INSTALL_MARKER))?;
    let release = state.get("release").and_then(|v| v.as_str()).unwrap_or_default().to_string();
    let complete = state.get("complete").and_then(|v| v.as_bool()).unwrap_or(true);
    let ready = complete && dir.join(GAME_EXE).is_file();
    Some(Game { dir, release, ready })
}

fn read_json(p: &Path) -> Option<serde_json::Value> {
    serde_json::from_str(&std::fs::read_to_string(p).ok()?).ok()
}

/// The launcher's own record of the last folder it saw a ready game in, in `<data>/zonith/`, written like the setup's recent file
/// (`dest`) so read_game reads both.
pub const KNOWN_GAME_FILE: &str = "game.json";

/// The game to show and start: the setup's recent install when it is ready; else the last ready game the launcher saw (`known`,
/// KNOWN_GAME_FILE), checked again on disk; else the recent install as it is (unfinished) or nothing. The recent file alone loses a
/// built game when the player started a setup run on another folder and cancelled it (`dest` is recorded at Start), or when the
/// setup ran under another environment (its state folder differs: Steam, Flatpak, another XDG_STATE_HOME).
pub fn find_game(recent: Option<&Path>, known: &Path) -> Option<Game> {
    let last = recent.and_then(read_game);
    if last.as_ref().is_some_and(|g| g.ready) {
        return last;
    }
    read_game(known).filter(|g| g.ready).or(last)
}

/// Records `g` as the last ready game when it is ready and `known` does not name its folder already (status is asked often, the file
/// changes rarely). An unwritable file only loses the fallback.
pub fn remember_game(known: &Path, g: &Game) -> Result<(), String> {
    let named = read_json(known).and_then(|v| v.get("dest")?.as_str().map(PathBuf::from));
    if !g.ready || named.as_deref() == Some(g.dir.as_path()) {
        return Ok(());
    }
    let text = serde_json::json!({ "dest": g.dir.to_string_lossy() }).to_string();
    if let Some(parent) = known.parent() {
        std::fs::create_dir_all(parent).map_err(|e| e.to_string())?;
    }
    crate::settings::write_atomic(known, &text)
}

/// The downloaded setup is newer than the release that built the game: the setup has to run on it once more ("v0.5.2" against "0.5.1").
/// A release that is no version (a development build's) is never stale.
pub fn game_stale(release: &str, setup_tag: &str) -> bool {
    crate::releases::is_newer(setup_tag, release)
}

/// A game Zonith's setup installed somewhere inside `dir` (its INSTALL_MARKER), without following links.
pub fn holds_install(dir: &Path) -> bool {
    let mut todo = vec![dir.to_path_buf()];
    while let Some(d) = todo.pop() {
        if d.join(INSTALL_MARKER).is_file() {
            return true;
        }
        for e in std::fs::read_dir(&d).map(|r| r.flatten().collect::<Vec<_>>()).unwrap_or_default() {
            if e.file_type().is_ok_and(|t| t.is_dir()) {
                todo.push(e.path());
            }
        }
    }
    false
}

/// Deletes the folders of older setups once the new one is recorded (`keep`: its folder). Only the launcher's own release folders
/// (`<tag>`, `<tag>.old`) go, and never one holding a game: the setup window starts in the launcher's folder (its working directory), so
/// its folder picker opens there, and a player may install the game into it. The setup app's starter exits at once, so the launcher
/// cannot tell whether an old setup window is still open: each folder is renamed first, which Windows refuses while a program has its
/// working directory in it (as the setup window does), and a folder that will not rename is left for the next update rather than half
/// deleted under the window.
pub fn remove_old(zonith: &Path, keep: &str) {
    for e in std::fs::read_dir(zonith).map(|r| r.flatten().collect::<Vec<_>>()).unwrap_or_default() {
        let name = e.file_name().to_string_lossy().into_owned();
        if !e.file_type().is_ok_and(|t| t.is_dir()) || name == keep {
            continue;
        }
        let tag = name.strip_suffix(".old").unwrap_or(&name);
        if crate::releases::Version::parse(tag).is_none() || holds_install(&e.path()) {
            continue;
        }
        let gone = if name.ends_with(".old") { e.path() } else { zonith.join(format!("{name}.old")) };
        if gone == e.path() || std::fs::rename(e.path(), &gone).is_ok() {
            let _ = std::fs::remove_dir_all(&gone);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    const HEX: &str = "9a44d60023efd21255ba43b88ca72480d81330899ace099845df3e72da0917b2";

    fn list() -> Vec<GhRelease> {
        let asset = |name: &str, digest: Option<&str>| json!({"name": name, "size": 10, "browser_download_url": format!("https://x/{name}"), "digest": digest});
        let d = format!("sha256:{HEX}");
        let body = json!([
            {"tag_name": "v0.6.0-rc.1", "prerelease": true, "assets": [asset("TotK-Setup-0.6.0-windows.zip", Some(&d)), asset("TotK-Setup-x86_64.AppImage", Some(&d))]},
            {"tag_name": "v0.5.1", "name": "Zonith 0.5.1", "assets": [asset("TotK-Setup-0.5.1-windows.zip", None), asset("TotK-Setup-x86_64.AppImage", Some(&d))]},
            {"tag_name": "v0.5.0", "name": "", "published_at": "2026-11-19T03:33:51Z", "body": "notes", "html_url": "https://github.com/Dittobyte/Zonith/releases/tag/v0.5.0",
             "assets": [asset("TotK-Setup-0.5.0-windows.zip", Some(&d)), asset("TotK-Setup-x86_64.AppImage", Some(&d))]},
            {"tag_name": "v9.9.9", "draft": true, "assets": []}
        ]);
        parse_releases(body.to_string().as_bytes()).unwrap()
    }

    #[test]
    fn latest_skips_prereleases_drafts_and_unchecked_assets() {
        let l = list();
        assert_eq!(l.len(), 3, "the draft is dropped");
        let w = latest(&l, "-windows.zip").unwrap();
        assert_eq!((w.tag.as_str(), w.name.as_str(), w.asset.as_str(), w.sha256.as_str()), ("v0.5.0", "Zonith v0.5.0", "TotK-Setup-0.5.0-windows.zip", HEX));
        assert_eq!(latest(&l, ".AppImage").unwrap().tag, "v0.5.1");
        assert!(latest(&l, ".dmg").is_none());
        let sent = serde_json::to_value(&w).unwrap();
        assert!(sent.get("sha256").is_none() && sent.get("download_url").is_none());
        let r = rows(&l);
        assert_eq!(r.iter().map(|r| r.tag.as_str()).collect::<Vec<_>>(), ["v0.6.0-rc.1", "v0.5.1", "v0.5.0"]);
        assert!(r[0].prerelease && !r[1].prerelease);
    }

    #[test]
    fn only_an_immutable_attested_release_is_installed() {
        let body = json!([{"tag_name": "v0.5.0", "immutable": true, "assets": [{"name": "TotK-Setup-x86_64.AppImage", "size": 10, "browser_download_url": "https://x/a", "digest": format!("sha256:{HEX}")}]}]);
        let locked = parse_releases(body.to_string().as_bytes()).unwrap();
        let l = latest(&locked, ".AppImage").unwrap();
        assert!(l.immutable);
        assert!(!latest(&list(), ".AppImage").unwrap().immutable, "a release without the field is not immutable");

        let asked = std::cell::Cell::new(false);
        let open = Latest { immutable: false, ..l.clone() };
        let e = verify_origin(&open, |_| {
            asked.set(true);
            Ok(())
        })
        .unwrap_err();
        assert!(e.contains("not locked") && e.contains("Nothing was changed"), "{e}");
        assert!(!asked.get(), "a release that is not immutable is refused before its attestation is looked up");
        let e = verify_origin(&l, |_| Err("no build attestation".into())).unwrap_err();
        assert!(e.contains("no build attestation") && e.contains(REPO), "{e}");
        assert_eq!(
            verify_origin(&l, |s| {
                assert_eq!(s, HEX, "the attestation is checked for the published digest");
                Ok(())
            }),
            Ok(())
        );
        assert_eq!(RELEASES_URL, format!("https://api.github.com/repos/{REPO}/releases?per_page=20"));
    }

    #[test]
    fn versions_with_and_without_v() {
        assert!(update_available("0.5.0", "v0.5.1"));
        assert!(update_available("v0.5.0", "v0.6.0"));
        assert!(!update_available("v0.5.0", "v0.5.0"));
        assert!(!update_available("0.6.0", "v0.5.0"));
        assert!(!update_available("", "v0.5.0"));
    }

    #[test]
    fn current_needs_its_app() {
        let dir = std::env::temp_dir().join(format!("zonith-test-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        assert!(read_current(&dir).is_none());
        let asset = "TotK-Setup-x86_64.AppImage";
        std::fs::write(dir.join(CURRENT_FILE), json!({"tag": "v0.5.0", "asset": asset}).to_string()).unwrap();
        assert!(read_current(&dir).is_none(), "no setup app yet");
        let app = app_path(&dir, &Current { tag: "v0.5.0".into(), asset: asset.into() });
        std::fs::create_dir_all(app.parent().unwrap()).unwrap();
        std::fs::write(&app, b"x").unwrap();
        assert_eq!(read_current(&dir), Some(Current { tag: "v0.5.0".into(), asset: asset.into() }));
        std::fs::write(dir.join(CURRENT_FILE), "not json").unwrap();
        assert!(read_current(&dir).is_none());
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn the_game_the_setup_built() {
        let dir = std::env::temp_dir().join(format!("zonith-game-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let game = dir.join("TotK");
        std::fs::create_dir_all(&game).unwrap();
        let recent = dir.join("setup.json");
        assert!(read_game(&recent).is_none(), "the setup never ran");
        std::fs::write(&recent, json!({"format": 1, "dest": game.to_str().unwrap()}).to_string()).unwrap();
        assert!(read_game(&recent).is_none(), "the folder holds no install");
        let marker = |v: serde_json::Value| std::fs::write(game.join(INSTALL_MARKER), v.to_string()).unwrap();
        marker(json!({"format": 1, "release": "0.5.1", "steps": {}}));
        assert_eq!(read_game(&recent), Some(Game { dir: game.clone(), release: "0.5.1".into(), ready: false }), "no game file yet");
        std::fs::write(game.join(GAME_EXE), b"x").unwrap();
        assert!(read_game(&recent).unwrap().ready, "0.5.1 and older: the game's file decides");
        marker(json!({"format": 1, "release": "0.5.2", "complete": false, "steps": {}}));
        assert!(!read_game(&recent).unwrap().ready, "the game's file is there, the first install did not finish");
        marker(json!({"format": 1, "release": "0.5.2", "complete": true, "steps": {}}));
        assert!(read_game(&recent).unwrap().ready);
        std::fs::write(&recent, json!({"dest": "TotK"}).to_string()).unwrap();
        assert!(read_game(&recent).is_none(), "a relative folder is nobody's");
        std::fs::write(&recent, "not json").unwrap();
        assert!(read_game(&recent).is_none());
        assert!(game_stale("0.5.1", "v0.5.2") && !game_stale("0.5.2", "v0.5.2") && !game_stale("0.5.3", "v0.5.2"));
        assert!(!game_stale("", "v0.5.2") && !game_stale("unknown", "v0.5.2"));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_built_game_is_remembered() {
        let dir = std::env::temp_dir().join(format!("zonith-known-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let (built, other) = (dir.join("TotK"), dir.join("Other"));
        for g in [&built, &other] {
            std::fs::create_dir_all(g).unwrap();
        }
        std::fs::write(built.join(INSTALL_MARKER), json!({"release": "0.5.2", "complete": true}).to_string()).unwrap();
        std::fs::write(built.join(GAME_EXE), b"x").unwrap();
        let recent = dir.join("setup.json");
        let known = dir.join("launcher").join(KNOWN_GAME_FILE);
        let point = |to: &Path| std::fs::write(&recent, json!({"dest": to.to_str().unwrap()}).to_string()).unwrap();
        assert!(find_game(Some(&recent), &known).is_none() && find_game(None, &known).is_none(), "nothing recorded anywhere");

        point(&built);
        let g = find_game(Some(&recent), &known).unwrap();
        assert!(g.ready && g.dir == built);
        remember_game(&known, &g).unwrap();
        assert_eq!(read_game(&known), Some(g.clone()), "the launcher's record reads like the setup's");

        // the player pressed Start on another folder and cancelled: the recent file names a folder with no install, or an unfinished one
        point(&other);
        assert_eq!(find_game(Some(&recent), &known), Some(g.clone()), "no install there: the remembered game");
        std::fs::write(other.join(INSTALL_MARKER), json!({"release": "0.5.2", "complete": false}).to_string()).unwrap();
        assert_eq!(find_game(Some(&recent), &known), Some(g.clone()), "an unfinished install there: the remembered game");
        assert_eq!(find_game(None, &known), Some(g.clone()), "no recent file (another environment): the remembered game");
        assert!(find_game(Some(&dir.join("gone.json")), &known).unwrap().ready);

        // a setup run again on the remembered folder itself: unfinished there too, so not ready
        point(&built);
        std::fs::write(built.join(INSTALL_MARKER), json!({"release": "0.5.3", "complete": false}).to_string()).unwrap();
        assert!(!find_game(Some(&recent), &known).unwrap().ready, "the remembered game is checked again on disk");
        std::fs::remove_file(built.join(INSTALL_MARKER)).unwrap();
        point(&other);
        let left = find_game(Some(&recent), &known).unwrap();
        assert!(!left.ready && left.dir == other, "the remembered folder lost its install: the recent one as it is");

        // only a ready game is written, and only when it moved
        let named = || read_json(&known).and_then(|v| v.get("dest")?.as_str().map(PathBuf::from));
        std::fs::write(other.join(GAME_EXE), b"x").unwrap();
        remember_game(&known, &left).unwrap();
        assert_eq!(named(), Some(built.clone()), "an unfinished game is not remembered");
        std::fs::write(other.join(INSTALL_MARKER), json!({"release": "0.5.3", "complete": true}).to_string()).unwrap();
        remember_game(&known, &find_game(Some(&recent), &known).unwrap()).unwrap();
        assert_eq!(named(), Some(other.clone()));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn tags_and_progress() {
        assert_eq!(safe_tag("v0.5.0"), "v0.5.0");
        assert_eq!(safe_tag("../x"), "..x");
        assert_eq!(safe_tag(".."), "latest");
        assert_eq!(safe_tag("/"), "latest");
        assert_eq!(ZonithProgress::download(50, 100).pct, Some(45.0));
        assert_eq!(ZonithProgress::download(0, 0).pct, Some(0.0));
        assert_eq!(ZonithProgress::unpack().pct, Some(90.0));
        assert_eq!(ZonithProgress::end("done", None).pct, Some(100.0));
        assert_eq!(ZonithProgress::end("error", Some("x".into())).pct, None);
    }

    #[test]
    fn old_setups_go_files_stay() {
        let dir = std::env::temp_dir().join(format!("zonith-old-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        for d in ["v0.5.0/TotK-Setup-windows", "v0.5.1", "v0.4.0.old"] {
            std::fs::create_dir_all(dir.join(d)).unwrap();
        }
        std::fs::write(dir.join("v0.5.0/TotK-Setup-windows/x"), b"x").unwrap();
        std::fs::write(dir.join(CURRENT_FILE), "{}").unwrap();
        std::fs::write(dir.join("TotK-Setup-x86_64.AppImage"), b"x").unwrap();
        // games the player installed into the launcher's folder: next to the setups, inside an old one, and a folder that is no release
        for d in ["v0.4.1/TotK-Setup-windows/TotK", "TotK", "v0.3.0.old/game", "Zonith games/empty"] {
            std::fs::create_dir_all(dir.join(d)).unwrap();
        }
        for d in ["v0.4.1/TotK-Setup-windows/TotK", "TotK", "v0.3.0.old/game"] {
            std::fs::write(dir.join(d).join(INSTALL_MARKER), b"{}").unwrap();
        }
        remove_old(&dir, "v0.5.1");
        let mut left: Vec<String> = std::fs::read_dir(&dir).unwrap().flatten().map(|e| e.file_name().to_string_lossy().into_owned()).collect();
        left.sort();
        assert_eq!(left, ["TotK", "TotK-Setup-x86_64.AppImage", "Zonith games", CURRENT_FILE, "v0.3.0.old", "v0.4.1", "v0.5.1"]);
        assert!(dir.join("v0.4.1/TotK-Setup-windows/TotK").join(INSTALL_MARKER).is_file());
        assert!(holds_install(&dir.join("v0.4.1")) && !holds_install(&dir.join("v0.5.1")));
        let _ = std::fs::remove_dir_all(&dir);
    }
}
