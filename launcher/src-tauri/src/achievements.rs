// SPDX-License-Identifier: GPL-3.0-or-later
//! The Achievements page: a mirror of the Modtopia community tracker. The list is the launcher's own copy of the mod's
//! (`carried/achievements.json`, the version of the package the launcher carries, mods_carried.rs), everyone's counts come from the
//! Community Achievements service, the active player's own from the mod's `earned.tsv`, and the pictures from the mod's folder of the
//! Modtopia repository. The launcher only ever GETs: the mod is the one that reports (to the service, under a random number), so
//! nothing of the player's goes out from here. The mod's state on the page is read through mods.rs (the Mods page's list).
//!
//! What is fetched, and from where, is fixed here: the counts only from `STATS_URL`, pictures only from `PICTURES`, no redirects, a size
//! cap on each. The last counts are kept in the launcher's settings folder, the pictures too (fetched once each), so the page works
//! offline. Pictures reach the page as `data:` URLs because the launcher's CSP lets pages load only `'self' data:` images.

use base64::Engine;
use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::io::Read;
use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{LazyLock, Mutex};

use crate::download;

/// The Community Achievements service: the only host the counts are read from.
pub const STATS_HOST: &str = "https://achievements.pokopia-native.workers.dev/";
/// Where the pictures are: the mod's own folder in the Modtopia repository, `<id>.png` each.
pub const PICTURES: &str = "https://raw.githubusercontent.com/Dittobyte/modtopia/main/catalog/community-achievements/images/";

/// Everyone's counts: the service's `GET /api/stats`.
fn stats_url() -> String {
    format!("{STATS_HOST}api/stats")
}

/// One achievement of the mod's list (names and sentences are the mod's, in English).
#[derive(Deserialize, Clone, Debug, PartialEq)]
pub struct Achievement {
    pub id: String,
    pub name: String,
    #[serde(default)]
    pub desc: String,
    /// the group it is listed under; the list's order is the mod's order
    #[serde(default)]
    pub cat: String,
    #[serde(default)]
    pub goal: u64,
}

impl Achievement {
    /// Its picture's address (`picture_ok` checks it before any GET).
    fn picture(&self) -> String {
        format!("{PICTURES}{}.png", self.id)
    }
}

#[derive(Deserialize)]
struct List {
    /// the carried package's version this list is from (a test holds them together)
    #[cfg_attr(not(test), allow(dead_code))]
    mod_version: String,
    list: Vec<Achievement>,
}

fn read_list(text: &str) -> Result<List, String> {
    serde_json::from_str(text).map_err(|e| format!("achievements.json cannot be read: {e}"))
}

/// The mod's list, as the launcher carries it (empty, and logged, if the file does not read: a test makes sure it does).
static LIST: LazyLock<Vec<Achievement>> = LazyLock::new(|| match read_list(include_str!("../carried/achievements.json")) {
    Ok(l) => l.list,
    Err(e) => {
        eprintln!("achievements: {e}");
        Vec::new()
    }
});
const STATS_LIMIT: u64 = 64 << 10;
const PICTURE_LIMIT: u64 = 512 << 10;
/// How many pictures are fetched at once on the first look.
const PICTURE_THREADS: usize = 4;

/// The mod the page is about: its state comes from the Mods page's list, its page from the hub's list.
pub const MOD_ID: &str = "community_achievements";

/// The mod's files that are each player's own. From 0.4.2 the mod keeps them in `accounts/<key>/` of its data folder, the key being
/// the save identity (the account folder the runtime plays); before, in the data folder itself. The same list as the mod's `k_own`.
pub const PLAYER_FILES: [&str; 5] = ["earned.tsv", "tracked.tsv", "achievements.html", "achievements.json", "player.id"];

/// The mod's data folder under the game folder (`config/<mod id>/`): the files every player shares, and `accounts/`.
fn data_dir(game_dir: &Path) -> PathBuf {
    game_dir.join("config").join(MOD_ID)
}

/// One player's folder of the mod's: `accounts/<key>/`, `key` an account folder name (saveimport::locate).
fn player_dir(game_dir: &Path, key: &str) -> PathBuf {
    data_dir(game_dir).join("accounts").join(key)
}

/// Some player already has a folder: the mod keeps each player's files apart (0.4.2 or newer has run).
fn any_player_dir(game_dir: &Path) -> bool {
    std::fs::read_dir(data_dir(game_dir).join("accounts")).is_ok_and(|rd| rd.flatten().any(|e| e.path().is_dir()))
}

/// Where the mod keeps what player `key` earned: their own file; while no player has a folder yet (the mod is still 0.4.1, or 0.4.2
/// has not run), the data folder's one file for all.
fn earned_path_for(game_dir: &Path, key: &str) -> PathBuf {
    let own = player_dir(game_dir, key).join("earned.tsv");
    if own.is_file() || any_player_dir(game_dir) {
        own
    } else {
        data_dir(game_dir).join("earned.tsv")
    }
}

/// Where the mod keeps what the active player earned (their account folder, as the runtime plays it).
pub fn earned_path(game_dir: &Path) -> PathBuf {
    earned_path_for(game_dir, &identity_key(game_dir))
}

/// The save identity the runtime gives the mod: the account folder of pkp.ini's [account] uid (apply_active writes the active
/// profile's), the runtime's built-in user when it is empty. Not saveimport::locate: without profiles that picks the newest save's
/// folder, which an imported save under another uid can make differ from the one the game plays.
fn identity_key(game_dir: &Path) -> String {
    let pkp = crate::settings::read_pkp(game_dir);
    crate::saveimport::account_key_of(pkp.get("account.uid").map(String::as_str).unwrap_or(""))
}

/// Where a player's copy is put together before it becomes their folder (the same name in the mod), beside `accounts/`, so a copy cut
/// off half way is never a player's folder.
const ADOPT_DIR: &str = "accounts.adopt";

/// The mod's rule for the progress kept before 0.4.2 (0.4.3 copies, as this does), for the profile migration to run before the first
/// start: when player `key` has no `earned.tsv`, the data folder has one and no player has a folder yet, the player's files are copied
/// into `accounts/<key>/`. The data folder keeps its own, so an older mod (0.4.1, one file for all) still shows them. The copy is made in
/// `accounts.adopt/` and renamed into place whole. Ok(true) when copied; Ok(false) when the rule says to leave them.
pub fn copy_global_to_player(game_dir: &Path, key: &str) -> Result<bool, String> {
    if key.is_empty() || !key.chars().all(|c| c.is_ascii_hexdigit()) {
        return Err(format!("Not an account folder name: {key:?}"));
    }
    let (from, to) = (data_dir(game_dir), player_dir(game_dir, key));
    if to.join("earned.tsv").exists() || !from.join("earned.tsv").is_file() || any_player_dir(game_dir) {
        return Ok(false);
    }
    let part = from.join(ADOPT_DIR);
    if part.exists() {
        // an earlier copy cut off half way: only copies are in it
        std::fs::remove_dir_all(&part).map_err(|e| format!("Could not clear {}: {e}", part.display()))?;
    }
    std::fs::create_dir_all(&part).map_err(|e| format!("Could not make {}: {e}", part.display()))?;
    for name in PLAYER_FILES {
        let file = from.join(name);
        if file.is_file() {
            std::fs::copy(&file, part.join(name)).map_err(|e| format!("Could not copy {} into {}: {e}", file.display(), part.display()))?;
        }
    }
    let accounts = data_dir(game_dir).join("accounts");
    std::fs::create_dir_all(&accounts).map_err(|e| format!("Could not make {}: {e}", accounts.display()))?;
    std::fs::rename(&part, &to).map_err(|e| format!("Could not put {} in place: {e}", to.display()))?;
    Ok(true)
}

/// Everyone's counts: players sharing, and how many of them earned each achievement.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Stats {
    pub players: u64,
    pub earned: HashMap<String, u64>,
}

/// Reads the service's answer to `GET /api/stats`: `{"players": n, "earned": {"<id>": n}}`. Entries that are not numbers are left out.
pub fn parse_stats(body: &[u8]) -> Result<Stats, String> {
    let v: serde_json::Value = serde_json::from_slice(body).map_err(|e| format!("The counts cannot be read: {}", e))?;
    let players = v.get("players").and_then(|p| p.as_u64()).ok_or("The counts have no number of players.")?;
    let earned = v.get("earned").and_then(|e| e.as_object()).map(|o| o.iter().filter_map(|(k, n)| n.as_u64().map(|n| (k.clone(), n))).collect()).unwrap_or_default();
    Ok(Stats { players, earned })
}

/// Reads the mod's `earned.tsv`: one `id<TAB>unix time` per line. Lines that do not fit are skipped.
pub fn parse_earned(text: &str) -> HashMap<String, i64> {
    text.lines()
        .filter_map(|line| {
            let (id, at) = line.split_once('\t')?;
            let at = at.trim().parse::<i64>().ok()?;
            (!id.is_empty()).then(|| (id.to_string(), at))
        })
        .collect()
}

/// What the active player earned so far (nothing when the mod has not written the file yet).
pub fn read_earned(game_dir: &Path) -> HashMap<String, i64> {
    std::fs::read_to_string(earned_path(game_dir)).map(|t| parse_earned(&t)).unwrap_or_default()
}

/// This session's counts, and whether they are the kept copy (the service could not be reached).
#[derive(Default)]
pub struct StatsStore(Mutex<Option<(Stats, bool)>>);

/// The counts: this session's copy unless `refresh`, else one GET from `url`, else the file `cache` (offline). None when there is
/// nothing at all. The lock is held over the GET, so the page's calls make one request between them.
pub fn load_stats(store: &StatsStore, url: &str, cache: &Path, refresh: bool) -> Option<(Stats, bool)> {
    let mut mem = store.0.lock().unwrap_or_else(|e| e.into_inner());
    if let (Some(s), false) = (mem.as_ref(), refresh) {
        return Some(s.clone());
    }
    let fetched = fetch_stats(url).and_then(|body| parse_stats(&body).map(|s| (body, s)));
    let got = match fetched {
        Ok((body, s)) => {
            if let Err(e) = crate::settings::write_atomic(cache, &String::from_utf8_lossy(&body)) {
                eprintln!("achievement counts not kept: {}", e);
            }
            Some((s, false))
        }
        Err(e) => {
            eprintln!("achievement counts: {}", e);
            let kept = std::fs::read(cache).ok().and_then(|b| parse_stats(&b).ok());
            kept.or_else(|| mem.take().map(|(s, _)| s)).map(|s| (s, true))
        }
    };
    if got.is_some() {
        *mem = got.clone();
    }
    got
}

fn fetch_stats(url: &str) -> Result<Vec<u8>, String> {
    let resp = download::agent(false).get(url).call().map_err(|e| e.to_string())?;
    let mut body = Vec::new();
    resp.into_reader().take(STATS_LIMIT).read_to_end(&mut body).map_err(|e| e.to_string())?;
    Ok(body)
}

/// A picture the launcher takes: in the mod's pictures folder (`PICTURES`) over https, a plain `.webp` or `.png` file name. Gives the
/// file name and its media type.
pub fn picture_ok(url: &str) -> Option<(&str, &'static str)> {
    let rest = url.strip_prefix(PICTURES)?;
    let name = rest.rsplit('/').next()?;
    let plain = !name.is_empty() && !name.starts_with('.') && name.chars().all(|c| c.is_ascii_alphanumeric() || matches!(c, '_' | '-' | '.'));
    let mime = if name.ends_with(".webp") { "image/webp" } else if name.ends_with(".png") { "image/png" } else { return None };
    (plain && !rest.contains("..") && !rest.contains(['?', '#', '&', '@', '\\', ' ', '"', ':'])).then_some((name, mime))
}

/// The file really is the picture its name says (a PNG signature, or RIFF....WEBP).
fn image_ok(bytes: &[u8], mime: &str) -> bool {
    match mime {
        "image/png" => bytes.starts_with(&[0x89, b'P', b'N', b'G', 0x0d, 0x0a, 0x1a, 0x0a]),
        _ => bytes.len() > 12 && &bytes[..4] == b"RIFF" && &bytes[8..12] == b"WEBP",
    }
}

fn data_url(bytes: &[u8], mime: &str) -> String {
    format!("data:{};base64,{}", mime, base64::engine::general_purpose::STANDARD.encode(bytes))
}

/// One picture as a `data:` URL: the kept file, else (when `fetch` and GitHub answers) one GET that is then kept. "" for none.
fn picture_data(dir: &Path, url: &str, fetch: bool, down: &AtomicBool) -> String {
    let Some((name, mime)) = picture_ok(url) else { return String::new() };
    let kept = dir.join(name);
    if let Some(b) = std::fs::read(&kept).ok().filter(|b| image_ok(b, mime)) {
        return data_url(&b, mime);
    }
    if !fetch || down.load(Ordering::SeqCst) {
        return String::new();
    }
    let got = download::agent(false).get(url).call().map_err(|e| e.to_string()).and_then(|resp| {
        let mut body = Vec::new();
        resp.into_reader().take(PICTURE_LIMIT + 1).read_to_end(&mut body).map_err(|e| e.to_string())?;
        if body.len() as u64 > PICTURE_LIMIT || !image_ok(&body, mime) {
            return Err("not a picture of the allowed kind and size".to_string());
        }
        Ok(body)
    });
    match got {
        Ok(body) => {
            if std::fs::create_dir_all(dir).is_ok() {
                if crate::fsutil::write_atomic(&kept, &body).is_err() {
                    eprintln!("achievement picture {} not kept in {}", name, dir.display());
                }
            }
            data_url(&body, mime)
        }
        Err(e) => {
            eprintln!("achievement picture {}: {}", url, e);
            down.store(true, Ordering::SeqCst);   // GitHub does not answer: the rest are not tried this time
            String::new()
        }
    }
}

/// The pictures of `urls` in order, a few fetched at once.
fn pictures(dir: &Path, urls: &[String], fetch: bool) -> Vec<String> {
    let down = AtomicBool::new(false);
    let mut out = vec![String::new(); urls.len()];
    let per = urls.len().div_ceil(PICTURE_THREADS).max(1);
    std::thread::scope(|s| {
        for (items, slots) in urls.chunks(per).zip(out.chunks_mut(per)) {
            let down = &down;
            s.spawn(move || {
                for (url, slot) in items.iter().zip(slots.iter_mut()) {
                    *slot = picture_data(dir, url, fetch, down);
                }
            });
        }
    });
    out
}

/// One achievement of the page.
#[derive(Serialize, Clone, Debug)]
pub struct ItemView {
    pub id: String,
    pub name: String,
    pub desc: String,
    pub cat: String,
    pub goal: u64,
    /// a `data:` URL, "" when there is no picture
    pub picture: String,
    /// how many players have it; None when the counts are not known
    pub players: Option<u64>,
}

/// Everyone's counts as the page shows them.
#[derive(Serialize, Clone, Debug)]
pub struct StatsView {
    pub players: u64,
    /// the service could not be reached: these are the last counts the launcher saw
    pub kept: bool,
}

/// The Achievements page.
#[derive(Serialize, Clone, Debug)]
pub struct AchievementsView {
    /// the mod's id, to find it in the Mods page's list (modsList)
    pub mod_id: &'static str,
    /// in the mod's order; each item names its group in `cat`
    pub list: Vec<ItemView>,
    /// None when no counts are known (nothing was ever fetched)
    pub stats: Option<StatsView>,
    /// the active player's `earned.tsv`: achievement id to the unix time it was earned
    pub earned: HashMap<String, i64>,
}

/// The files the page keeps in the launcher's settings folder.
pub struct Kept {
    pub stats: PathBuf,
    pub pictures: PathBuf,
}

/// Builds the page. `refresh` reads the counts again; otherwise this session's copy is used.
pub fn view(game_dir: &Path, stats: &StatsStore, kept: &Kept, refresh: bool) -> Result<AchievementsView, String> {
    let earned = read_earned(game_dir);
    let counts = load_stats(stats, &stats_url(), &kept.stats, refresh);
    let pics = pictures(&kept.pictures, &LIST.iter().map(Achievement::picture).collect::<Vec<_>>(), true);
    let list = LIST
        .iter()
        .cloned()
        .zip(pics)
        .map(|(a, picture)| ItemView {
            players: counts.as_ref().map(|(s, _)| s.earned.get(&a.id).copied().unwrap_or(0)),
            id: a.id,
            name: a.name,
            desc: a.desc,
            cat: a.cat,
            goal: a.goal,
            picture,
        })
        .collect();
    Ok(AchievementsView {
        mod_id: MOD_ID,
        list,
        stats: counts.map(|(s, from_copy)| StatsView { players: s.players, kept: from_copy }),
        earned,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_the_services_counts() {
        let s = parse_stats(br#"{"players": 12, "earned": {"dex_5": 9, "dex_25": 3, "odd": "x"}, "more": 1}"#).unwrap();
        assert_eq!(s.players, 12);
        assert_eq!((s.earned["dex_5"], s.earned["dex_25"], s.earned.len()), (9, 3, 2));
        assert_eq!(parse_stats(br#"{"players": 0}"#).unwrap(), Stats::default());
        assert!(parse_stats(br#"{"earned": {}}"#).is_err() && parse_stats(b"nope").is_err());
    }

    #[test]
    fn counts_come_from_the_service_host() {
        assert_eq!(stats_url(), format!("{STATS_HOST}api/stats"));
        assert!(STATS_HOST.starts_with("https://") && STATS_HOST.ends_with('/'));
    }

    #[test]
    fn the_carried_list_reads_and_is_the_carried_packages() {
        let l = read_list(include_str!("../carried/achievements.json")).unwrap();
        assert_eq!(l.mod_version, crate::mods_carried::find(MOD_ID).unwrap().version, "the list follows the package the launcher carries");
        assert_eq!(LIST.len(), l.list.len());
        assert!(LIST.len() > 40);
        for a in LIST.iter() {
            assert!(picture_ok(&a.picture()).is_some(), "{} has a picture address the launcher takes", a.id);
            assert!(!a.name.is_empty() && !a.cat.is_empty() && a.goal > 0, "{}", a.id);
        }
        let mut ids: Vec<&str> = LIST.iter().map(|a| a.id.as_str()).collect();
        ids.sort();
        ids.dedup();
        assert_eq!(ids.len(), LIST.len(), "ids are unique");
    }

    #[test]
    fn reads_the_mods_earned_file() {
        let e = parse_earned("dex_5\t1762900000\nstreak_3\t1762990000\r\nbroken\nbad\tx\n\t5\n");
        assert_eq!((e.len(), e["dex_5"], e["streak_3"]), (2, 1762900000, 1762990000));
        assert!(parse_earned("").is_empty());
    }

    #[test]
    fn a_missing_earned_file_is_nothing_earned() {
        let dir = std::env::temp_dir().join(format!("recompia-ach-test-{}", std::process::id()));
        assert!(read_earned(&dir).is_empty());
        let file = earned_path(&dir);
        std::fs::create_dir_all(file.parent().unwrap()).unwrap();
        std::fs::write(&file, "relic_1\t5\n").unwrap();
        assert_eq!(read_earned(&dir)["relic_1"], 5);
        let _ = std::fs::remove_dir_all(&dir);
    }

    fn temp_game(tag: &str) -> PathBuf {
        static N: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
        let dir = std::env::temp_dir().join(format!("recompia-ach-{tag}-{}-{}", std::process::id(), N.fetch_add(1, Ordering::SeqCst)));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(data_dir(&dir)).unwrap();
        dir
    }

    #[test]
    fn the_active_players_file_comes_first_and_the_old_one_only_before_the_split() {
        let dir = temp_game("player");
        let key = crate::saveimport::locate(&dir).1;
        std::fs::write(data_dir(&dir).join("earned.tsv"), "relic_1\t5\n").unwrap();
        assert_eq!(earned_path(&dir), data_dir(&dir).join("earned.tsv"), "a 0.4.1 install: the one file");
        std::fs::create_dir_all(player_dir(&dir, "0011")).unwrap();
        assert!(read_earned(&dir).is_empty(), "another player has a folder: not this player's");
        std::fs::create_dir_all(player_dir(&dir, &key)).unwrap();
        std::fs::write(player_dir(&dir, &key).join("earned.tsv"), "dex_5\t7\n").unwrap();
        assert_eq!(read_earned(&dir).into_iter().collect::<Vec<_>>(), [("dex_5".to_string(), 7)]);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn the_old_progress_is_copied_to_the_first_player_only() {
        let dir = temp_game("move");
        let (data, key) = (data_dir(&dir), "000000000000000170636552484e4341");
        assert_eq!(copy_global_to_player(&dir, key), Ok(false), "nothing to copy");
        for name in ["earned.tsv", "player.id", "list.tsv", "shared.tsv"] {
            std::fs::write(data.join(name), name).unwrap();
        }
        // a copy cut off before: its leftovers are not a player's folder and are replaced
        std::fs::create_dir_all(data.join(ADOPT_DIR)).unwrap();
        std::fs::write(data.join(ADOPT_DIR).join("earned.tsv"), "half").unwrap();
        assert!(copy_global_to_player(&dir, "../x").is_err() && copy_global_to_player(&dir, "").is_err());
        assert_eq!(copy_global_to_player(&dir, key), Ok(true));
        let own = player_dir(&dir, key);
        assert_eq!(std::fs::read_to_string(own.join("earned.tsv")).unwrap(), "earned.tsv");
        assert!(own.join("player.id").is_file() && !own.join("tracked.tsv").exists());
        assert!(!data.join(ADOPT_DIR).exists());
        assert_eq!(std::fs::read_to_string(data.join("earned.tsv")).unwrap(), "earned.tsv", "copy, never move: an older mod reads it");
        assert!(data.join("player.id").is_file() && data.join("list.tsv").is_file() && data.join("shared.tsv").is_file());
        std::fs::write(data.join("earned.tsv"), "again").unwrap();
        assert_eq!(copy_global_to_player(&dir, "0011"), Ok(false), "a player has a folder: nobody else gets a copy");
        assert_eq!(copy_global_to_player(&dir, key), Ok(false), "the player has their own: nothing changes");
        assert_eq!(std::fs::read_to_string(own.join("earned.tsv")).unwrap(), "earned.tsv");
        assert!(data.join("earned.tsv").is_file() && !player_dir(&dir, "0011").exists());
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn pictures_come_from_the_mods_pictures_folder_only() {
        const AT: &str = "https://raw.githubusercontent.com/Dittobyte/modtopia/main/catalog/community-achievements/images";
        assert_eq!(picture_ok(&format!("{AT}/fresh_start.png")), Some(("fresh_start.png", "image/png")));
        assert_eq!(picture_ok(&format!("{AT}/a-b.webp")), Some(("a-b.webp", "image/webp")));
        for bad in [
            format!("{AT}.evil.example/fresh_start.png"),
            format!("{AT}2/fresh_start.png"),
            "https://raw.githubusercontent.com/Dittobyte/modtopia/main/catalog/other/images/fresh_start.png".to_string(),
            "https://raw.githubusercontent.com.evil.example/Dittobyte/modtopia/main/catalog/community-achievements/images/a.png".to_string(),
            "https://evil.example/images/fresh_start.png".to_string(),
            format!("{AT}/fresh_start.png").replace("https://", "http://"),
            format!("{AT}/fresh_start.svg"),
            format!("{AT}/fresh_start.png?x=1"),
            format!("{AT}/../x.png"),
            format!("{AT}/.png"),
            format!("{AT}/"),
            format!("{AT}/a b.png"),
            format!("{AT}/a@b.png"),
            String::new(),
        ] {
            assert!(picture_ok(&bad).is_none(), "{bad}");
        }
    }

    #[test]
    fn a_picture_must_be_the_kind_its_name_says() {
        let mut png = vec![0x89, b'P', b'N', b'G', 0x0d, 0x0a, 0x1a, 0x0a];
        png.extend_from_slice(&[0; 8]);
        let mut webp = b"RIFF\0\0\0\0WEBPVP8 ".to_vec();
        webp.extend_from_slice(&[0; 8]);
        assert!(image_ok(&png, "image/png") && !image_ok(&png, "image/webp"));
        assert!(image_ok(&webp, "image/webp") && !image_ok(&webp, "image/png"));
        assert!(!image_ok(b"<html>", "image/png") && !image_ok(b"", "image/webp"));
        assert_eq!(data_url(b"ab", "image/png"), "data:image/png;base64,YWI=");
    }

    #[test]
    fn kept_pictures_are_used_without_the_network() {
        let dir = std::env::temp_dir().join(format!("recompia-ach-pics-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let mut png = vec![0x89, b'P', b'N', b'G', 0x0d, 0x0a, 0x1a, 0x0a];
        png.push(1);
        std::fs::write(dir.join("a.png"), &png).unwrap();
        let at = |name: &str| format!("{PICTURES}{name}");
        let got = pictures(&dir, &[at("a.png"), at("b.png"), "https://evil.example/c.png".to_string(), String::new()], false);
        assert!(got[0].starts_with("data:image/png;base64,") && got[1..].iter().all(|p| p.is_empty()));
        let _ = std::fs::remove_dir_all(&dir);
    }
}
