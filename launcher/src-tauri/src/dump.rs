// SPDX-License-Identifier: GPL-3.0-or-later
//! Validates a decrypted game dump folder. Read-only: nothing here writes to the dump.
//!
//! Expected layout: `<dump>/base/{exefs,romfs}` and `<dump>/updates/<version>/{exefs,romfs}`.
//! The highest valid update is used; with none, the base. A folder that holds `exefs/` and `romfs/` directly
//! (an `updates/<version>` picked by hand, or a flattened dump) works too, and so does picking `exefs/` itself.
//! Text-mode FTP copies (CRLF-mangled NSOs) and older game versions get their own message.
//! The romfs must hold at least the files and bytes of the supported version (`dump_hashes.json` "romfs"): an update dumped without
//! the base game's files under it has the right exefs and only the files the update changes (fork #128: 22 of 36 files), and the game
//! then crashes at start (code 4). When the dump also has base/romfs and the two together are complete, the base is layered under the
//! update (`romfs_base`, served by pkp's `[fs] romfs_base`), as the .nup unpacker does.
//! Add-on content (DLC) goes in `<dump>/aoc/<16-digit hex id>/romfs/`; that folder becomes pkp's `[fs] aoc_dir`. It is found from the
//! dump folder and from an `updates/<version>`, `base` or exefs/ folder picked inside it.

use serde::Serialize;
use std::fs;
use std::collections::BTreeMap;
use std::io::Read;
use std::path::{Path, PathBuf};

const EXEFS_FILES: [&str; 5] = ["main", "sdk", "subsdk0", "rtld", "main.npdm"];
/// The NSO modules among them (main.npdm is a different format).
const NSO_FILES: [&str; 4] = ["main", "sdk", "subsdk0", "rtld"];
/// Main build ID (first 16 bytes) of the older game version. Their sources disagree on its number, so player text says "an older version".
const OLDER_MAIN_BUILD: &str = "816c5358e8178d802fcec4a7ce5a741a";
/// A folder every real RomFS has; a copy that stopped early lacks it.
const ROMFS_MARKER_DIR: [&str; 2] = ["motor_asset_re", "KIDS_PLATFORM_OUNCE"];
const TEXT_MODE_LABEL: &str = "copied in text mode";
const OLDER_LABEL: &str = "older version";
const INCOMPLETE_LABEL: &str = "romfs/ is complete";

#[derive(Serialize, Clone)]
pub struct Check {
    pub label: String,
    pub ok: bool,
}

#[derive(Serialize, Clone)]
pub struct Candidate {
    /// "base", "update", or "folder" (exefs/ and romfs/ directly in the picked folder)
    pub kind: String,
    /// Update version folder name; empty for the base.
    pub version: String,
    pub path: String,
    pub exefs: String,
    pub romfs: String,
    /// The base game's romfs to layer under `romfs` (its files fill in what the update lacks); empty: none needed.
    pub romfs_base: String,
    /// Files and bytes in the romfs as it will be served (with romfs_base under it when that is set).
    pub romfs_files: u64,
    pub romfs_bytes: u64,
    pub ok: bool,
    pub checks: Vec<Check>,
}

/// The least a complete romfs of the supported version holds (extra files such as desktop.ini pass).
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct RomfsNeed {
    pub files: u64,
    pub bytes: u64,
}

#[derive(Serialize, Clone)]
pub struct DumpReport {
    pub path: String,
    pub exists: bool,
    pub errors: Vec<String>,
    pub candidates: Vec<Candidate>,
    pub chosen: Option<Candidate>,
    /// The dump's add-on folder (`add_ons_near`) when it holds at least one add-on, else empty: served by pkp's `[fs] aoc_dir`.
    pub aoc_dir: String,
    /// The add-on ids found there (16 hex digits, upper case), sorted.
    pub aoc: Vec<String>,
    /// The id of the supported build `chosen` is ("300", "201", the `dump_hashes.json` ids); empty without a chosen candidate or without that file.
    pub build: String,
}

/// The add-ons in an add-on folder: its subfolders named by a 16-digit hex id that hold a `romfs/` folder (upper case, sorted).
/// pkp checks that they are this title's.
pub(crate) fn add_on_ids(dir: &Path) -> Vec<String> {
    let mut ids: Vec<String> = fs::read_dir(dir)
        .map(|rd| {
            rd.filter_map(|e| e.ok())
                .map(|e| e.file_name().to_string_lossy().to_string())
                .filter(|n| n.len() == 16 && n.bytes().all(|b| b.is_ascii_hexdigit()) && dir.join(n).join("romfs").is_dir())
                .map(|n| n.to_ascii_uppercase())
                .collect()
        })
        .unwrap_or_default();
    ids.sort();
    ids
}

/// The dump folder above a folder of game files: `<dump>` for `<dump>/base` and `<dump>/updates/<version>`, also when `p` is the
/// exefs/ or romfs/ inside them (or an exefs picked by its files). None when `p` is none of these (it may be the dump itself).
pub(crate) fn dump_root_of(p: &Path) -> Option<PathBuf> {
    let named = |q: &Path, n: &str| q.file_name().map_or(false, |f| f.eq_ignore_ascii_case(n));
    let exefs_files = p.join("main").is_file() && p.join("main.npdm").is_file();
    let p = if named(p, "exefs") || named(p, "romfs") || exefs_files { p.parent()? } else { p };
    if named(p, "base") {
        return p.parent().map(Path::to_path_buf);
    }
    p.parent().filter(|up| named(up, "updates")).and_then(Path::parent).map(Path::to_path_buf)
}

/// Add-ons for a picked folder or a folder of game files: `<p>/aoc`, else `<dump>/aoc` of the dump above it (an `updates/<version>`
/// or `base` folder picked by hand, or exefs/ itself). The folder (forward slashes) and its ids; empty when neither has any.
pub(crate) fn add_ons_near(p: &Path) -> (String, Vec<String>) {
    for dir in std::iter::once(p.join("aoc")).chain(dump_root_of(p).map(|d| d.join("aoc"))) {
        let ids = add_on_ids(&dir);
        if !ids.is_empty() {
            return (fwd(&dir), ids);
        }
    }
    (String::new(), Vec::new())
}

pub fn fwd(p: &Path) -> String {
    p.to_string_lossy().replace('\\', "/")
}

/// One game build this release supports (an entry of `dump_hashes.json` "builds").
#[derive(Clone, Debug, PartialEq)]
pub(crate) struct Build {
    /// "300" (3.0.0) or "201" (2.0.1a).
    pub id: String,
    /// Main build ID, lower-case hex.
    pub main_build_id: String,
    /// Player-facing version text, e.g. "3.0.0" or "2.0.1 (update 655360)".
    pub version: String,
    pub romfs: RomfsNeed,
}

/// The builds of a `dump_hashes.json` text, the main one (the version to dump) first; None when it has none or an entry is incomplete.
fn parse_builds(text: &str) -> Option<Vec<Build>> {
    let v: serde_json::Value = serde_json::from_str(text).ok()?;
    let builds: Vec<Build> = v["builds"]
        .as_array()?
        .iter()
        .map(|b| {
            Some(Build {
                id: b["id"].as_str()?.to_string(),
                main_build_id: b["main_build_id"].as_str()?.to_lowercase(),
                version: b["version"].as_str()?.to_string(),
                romfs: RomfsNeed { files: b["romfs"]["files"].as_u64()?, bytes: b["romfs"]["bytes"].as_u64()? },
            })
        })
        .collect::<Option<_>>()?;
    if builds.is_empty() { None } else { Some(builds) }
}

/// The builds this release supports, from `tools/build/dump_hashes.json` next to the launcher, the main one first.
/// None in a dev checkout without the file: then any version passes here and the build script still checks the hashes.
pub(crate) fn supported() -> Option<Vec<Build>> {
    let p = crate::paths::exe_dir().join("tools").join("build").join("dump_hashes.json");
    parse_builds(&fs::read_to_string(p).ok()?)
}

/// The romfs size of each supported build; empty without the file (no check).
pub(crate) fn supported_romfs() -> Vec<RomfsNeed> {
    supported().map(|b| b.into_iter().map(|x| x.romfs).collect()).unwrap_or_default()
}

/// "3.0.0 or 2.0.1 (update 655360)": every supported version, for player text.
fn versions_text(builds: &[Build]) -> String {
    builds.iter().map(|b| b.version.as_str()).collect::<Vec<_>>().join(" or ")
}

/// Every file below `root` as (path relative to it with '/', size). Unreadable folders count as empty.
fn romfs_files(root: &Path) -> BTreeMap<String, u64> {
    fn walk(dir: &Path, prefix: &str, depth: u32, out: &mut BTreeMap<String, u64>) {
        let Ok(rd) = fs::read_dir(dir) else { return };
        for e in rd.flatten() {
            let name = e.file_name().to_string_lossy().to_string();
            let Ok(ft) = e.file_type() else { continue };
            if ft.is_dir() && depth < 32 {
                walk(&e.path(), &format!("{}{}/", prefix, name), depth + 1, out);
            } else if ft.is_file() {
                out.insert(format!("{}{}", prefix, name), e.metadata().map(|m| m.len()).unwrap_or(0));
            }
        }
    }
    let mut out = BTreeMap::new();
    walk(root, "", 0, &mut out);
    out
}

fn totals(files: &BTreeMap<String, u64>) -> (u64, u64) {
    (files.len() as u64, files.values().sum())
}

fn gb(b: u64) -> f64 {
    b as f64 / 1e9
}

/// Build ID of a decrypted NSO (20 bytes at 0x40), lower-case hex; None if the file is missing, short or not an NSO.
pub(crate) fn main_build_id(main: &Path) -> Option<String> {
    let mut h = [0u8; 0x54];
    fs::File::open(main).ok()?.read_exact(&mut h).ok()?;
    if &h[..4] != b"NSO0" {
        return None;
    }
    Some(h[0x40..0x54].iter().map(|b| format!("{:02x}", b)).collect())
}

/// How many bytes an NSO lacks against the segments its header lists (0 = complete); None if the header cannot be read.
/// From pokopia-native (MIT), nxs2.py nso_short @7c3655d. A text-mode FTP copy drops a byte from every CR LF pair.
fn nso_short(p: &Path) -> Option<u64> {
    let mut h = [0u8; 0x70];
    fs::File::open(p).ok()?.read_exact(&mut h).ok()?;
    if &h[..4] != b"NSO0" {
        return None;
    }
    let u32at = |o: usize| u32::from_le_bytes([h[o], h[o + 1], h[o + 2], h[o + 3]]) as u64;
    let flags = u32at(0xC);
    let end = (0..3usize)
        .map(|i| u32at(0x10 + 0x10 * i) + if flags & (1 << i) != 0 { u32at(0x60 + 4 * i) } else { u32at(0x18 + 0x10 * i) })
        .max()
        .unwrap_or(0);
    Some(end.saturating_sub(fs::metadata(p).ok()?.len()))
}

fn dir_has_entries(p: &Path) -> bool {
    fs::read_dir(p).map(|mut rd| rd.next().is_some()).unwrap_or(false)
}

/// `base_romfs`: the base game's romfs of the same dump (for an update), layered under this romfs when this one alone is incomplete.
fn check_candidate(kind: &str, version: &str, dir: &Path, want: Option<&[Build]>, base_romfs: Option<&Path>) -> Candidate {
    let exefs = dir.join("exefs");
    // the build this exefs is, when it is a supported one: its romfs is held to that build's size. An unknown build is held to the
    // main one's (its version check fails anyway, and the message names the version).
    let got = main_build_id(&exefs.join("main"));
    let need = want.and_then(|b| b.iter().find(|x| Some(&x.main_build_id) == got.as_ref()).or(b.first())).map(|b| b.romfs);
    let romfs = dir.join("romfs");
    let mut romfs_base = String::new();
    let (mut romfs_files_n, mut romfs_bytes_n) = (0u64, 0u64);
    let mut checks = Vec::new();
    for f in EXEFS_FILES {
        checks.push(Check { label: format!("exefs/{}", f), ok: exefs.join(f).is_file() });
    }
    checks.push(Check { label: "romfs/".to_string(), ok: romfs.is_dir() });
    if romfs.is_dir() {
        let filled = dir_has_entries(&romfs);
        checks.push(Check { label: "romfs/ is not empty".to_string(), ok: filled });
        if filled {
            let marker = ROMFS_MARKER_DIR.iter().fold(romfs.clone(), |a, b| a.join(b));
            checks.push(Check { label: "romfs/ holds the game data".to_string(), ok: dir_has_entries(&marker) });
        }
        let mut files = romfs_files(&romfs);
        (romfs_files_n, romfs_bytes_n) = totals(&files);
        if let Some(n) = need {
            let complete = |f: u64, b: u64| f >= n.files && b >= n.bytes;
            let mut ok = complete(romfs_files_n, romfs_bytes_n);
            if !ok {
                // an update that only holds the files it changes: the base game's romfs underneath (the update's files win)
                if let Some(b) = base_romfs.filter(|b| b.is_dir()) {
                    for (rel, size) in romfs_files(b) {
                        files.entry(rel).or_insert(size);
                    }
                    let (f, by) = totals(&files);
                    if complete(f, by) {
                        ok = true;
                        romfs_base = fwd(b);
                        (romfs_files_n, romfs_bytes_n) = (f, by);
                        checks.push(Check { label: format!("romfs/ completed from {}", fwd(b)), ok: true });
                    }
                }
            }
            checks.push(Check {
                label: if ok {
                    INCOMPLETE_LABEL.to_string()
                } else {
                    format!("{} ({} of {} files, {:.2} of {:.2} GB)", INCOMPLETE_LABEL, romfs_files_n, n.files, gb(romfs_bytes_n), gb(n.bytes))
                },
                ok,
            });
        }
    }
    for f in NSO_FILES {
        if let Some(short) = nso_short(&exefs.join(f)) {
            if short > 0 {
                checks.push(Check { label: format!("exefs/{} {} ({} bytes short)", f, TEXT_MODE_LABEL, short), ok: false });
            }
        }
    }
    // the right game version, up front: an older or newer update would otherwise be chosen and fail minutes into Set up
    if let Some(builds) = want {
        if exefs.join("main").is_file() {
            let ok = builds.iter().any(|b| Some(&b.main_build_id) == got.as_ref());
            checks.push(Check { label: format!("version {}", versions_text(builds)), ok });
            if !ok && got.as_deref().map_or(false, |g| g.starts_with(OLDER_MAIN_BUILD)) {
                checks.push(Check { label: OLDER_LABEL.to_string(), ok: false });
            }
        }
    }
    let ok = checks.iter().all(|c| c.ok);
    Candidate {
        kind: kind.to_string(),
        version: version.to_string(),
        path: fwd(dir),
        exefs: fwd(&exefs),
        romfs: fwd(&romfs),
        romfs_base,
        romfs_files: romfs_files_n,
        romfs_bytes: romfs_bytes_n,
        ok,
        checks,
    }
}

/// The id of the supported build whose main build ID the `exefs` folder holds; empty when it is none of them (or `want` is None).
fn build_id_of(exefs: &str, want: Option<&[Build]>) -> String {
    let got = main_build_id(&Path::new(exefs).join("main"));
    want.and_then(|b| b.iter().find(|x| Some(&x.main_build_id) == got.as_ref())).map(|b| b.id.clone()).unwrap_or_default()
}

/// The build id (see `DumpReport::build`) of the dump the launcher has saved; empty when none is saved, it is a bare .nup file, or it is unusable.
pub fn saved_build(dump_dir: &str) -> String {
    let p = dump_dir.trim();
    if p.is_empty() || Path::new(p).is_file() {
        return String::new();
    }
    scan(p).build
}

/// Newest first: numeric versions by value, then anything non-numeric by name.
fn version_order(a: &str, b: &str) -> std::cmp::Ordering {
    match (a.parse::<u64>(), b.parse::<u64>()) {
        (Ok(x), Ok(y)) => y.cmp(&x),
        (Ok(_), Err(_)) => std::cmp::Ordering::Less,
        (Err(_), Ok(_)) => std::cmp::Ordering::Greater,
        (Err(_), Err(_)) => b.cmp(a),
    }
}

pub fn scan(path: &str) -> DumpReport {
    scan_need(path, supported())
}

/// Validates the choice, saves it, and points pkp.ini at its game files.
pub fn save_choice(game_dir: &Path, cfg: &mut crate::config::Config, path: &str) -> Result<DumpReport, String> {
    use crate::settings::{self, Edit};

    let report = scan(path);
    let chosen = report.chosen.as_ref().ok_or_else(|| report.errors.join(" "))?;
    fs::create_dir_all(game_dir).map_err(|e| format!("Cannot create {}: {e}", game_dir.display()))?;
    cfg.dump_dir.clone_from(&report.path);
    crate::config::store_config_on_disk(cfg)?;
    let base = if chosen.romfs_base.is_empty() { String::new() } else { settings::portable(game_dir, &chosen.romfs_base) };
    let edit = |key: &str, value| Edit { file: "pkp".into(), section: "fs".into(), key: key.into(), value };
    settings::apply(game_dir, &[
        edit("exefs", settings::portable(game_dir, &chosen.exefs)),
        edit("romfs", settings::portable(game_dir, &chosen.romfs)),
        edit("romfs_base", base),
    ])?;
    Ok(report)
}

fn scan_need(path: &str, want: Option<Vec<Build>>) -> DumpReport {
    let want = want.as_deref();
    let root = PathBuf::from(path.trim());
    let mut report = DumpReport {
        path: fwd(&root),
        exists: root.is_dir(),
        errors: Vec::new(),
        candidates: Vec::new(),
        chosen: None,
        aoc_dir: String::new(),
        aoc: Vec::new(),
        build: String::new(),
    };
    if path.trim().is_empty() {
        report.errors.push("No folder chosen yet.".to_string());
        return report;
    }
    if !report.exists {
        report.errors.push("That folder does not exist or cannot be read.".to_string());
        return report;
    }
    let base = root.join("base");
    let updates = root.join("updates");
    // exefs/ and romfs/ directly in the picked folder, or the picked folder is exefs/ itself: use its parent
    let direct = if root.join("exefs").is_dir() {
        Some(root.clone())
    } else if root.join("main").is_file() && root.join("main.npdm").is_file() {
        root.parent().filter(|p| p.join("romfs").is_dir()).map(|p| p.to_path_buf())
    } else {
        None
    };
    if !base.is_dir() && !updates.is_dir() && direct.is_none() {
        report.errors.push(
            "This folder has no base/ or updates/ subfolder, and no exefs/ and romfs/ either. Pick the folder that contains them (for example Game_v3.0.0).".to_string(),
        );
        return report;
    }

    let base_romfs = base.join("romfs");
    if let Some(d) = &direct {
        // updates/<version> picked by hand: the base game is at ../../base
        let up = d.parent().filter(|p| p.file_name().map_or(false, |n| n.eq_ignore_ascii_case("updates")));
        let near = up.and_then(|p| p.parent()).map(|p| p.join("base").join("romfs"));
        report.candidates.push(check_candidate("folder", "", d, want, near.as_deref()));
    }
    if updates.is_dir() {
        let mut versions: Vec<String> = fs::read_dir(&updates)
            .map(|rd| {
                rd.filter_map(|e| e.ok())
                    .filter(|e| e.path().is_dir())
                    .map(|e| e.file_name().to_string_lossy().to_string())
                    .collect()
            })
            .unwrap_or_default();
        versions.sort_by(|a, b| version_order(a, b));
        for v in versions {
            report.candidates.push(check_candidate("update", &v, &updates.join(&v), want, Some(&base_romfs)));
        }
    }
    if base.is_dir() {
        report.candidates.push(check_candidate("base", "", &base, want, None));
    }

    report.chosen = report.candidates.iter().find(|c| c.ok).cloned();
    report.build = report.chosen.as_ref().map(|c| build_id_of(&c.exefs, want)).unwrap_or_default();
    (report.aoc_dir, report.aoc) = add_ons_near(&root);
    if report.chosen.is_none() {
        let failed = |pat: &str| report.candidates.iter().any(|c| c.checks.iter().any(|k| k.label.contains(pat) && !k.ok));
        let mut msg = String::new();
        let bad = |c: &Candidate, pat: &str| c.checks.iter().any(|k| k.label.starts_with(pat) && !k.ok);
        // the right version with game data missing: said before the version messages (the base of a base+update dump never matches)
        let incomplete = report.candidates.iter().find(|c| bad(c, INCOMPLETE_LABEL) && !bad(c, "version ") && !c.checks.iter().any(|k| k.label.contains(TEXT_MODE_LABEL)));
        // the size that candidate's own build needs (it is one of the supported builds: its version check passed)
        let need_of = |c: &Candidate| {
            let id = main_build_id(&Path::new(&c.exefs).join("main"));
            want.and_then(|b| b.iter().find(|x| Some(&x.main_build_id) == id.as_ref()).or(b.first())).map(|b| b.romfs)
        };
        if let (Some(c), Some(n)) = (incomplete, incomplete.and_then(need_of)) {
            msg = format!(
                "The game data (romfs) in {} is incomplete: {} of {} files, {:.2} of {:.2} GB. This happens when the update is dumped without the \
                 base game's files under it (an update only holds the files it changes), or when copying the romfs folder stopped early. Put the \
                 base game (base/ with exefs and romfs) next to updates/ and pick the folder that holds both: the launcher then adds the missing \
                 files from it. Otherwise dump the game again with the update merged into the base game.",
                c.romfs, c.romfs_files, n.files, gb(c.romfs_bytes), gb(n.bytes)
            );
        } else if failed(TEXT_MODE_LABEL) {
            msg = "Some game files are shorter than they should be: the dump was copied in text mode, which damages them. Copy the exefs and romfs folders again in binary mode (FileZilla: Transfer > Transfer type > Binary).".to_string();
        } else if let Some(builds) = want {
            // the main build (first) is the version to dump; the others still work
            let version = builds[0].version.split_whitespace().next().unwrap_or(&builds[0].version);
            let update_hint = format!("Update the game on your Switch 2 to {}, then dump again.", version);
            let has_update = report.candidates.iter().any(|c| c.kind == "update");
            if failed(OLDER_LABEL) {
                msg = format!("These game files are from an older version. {}", update_hint);
            } else if failed("version ") && !has_update && direct.is_none() {
                msg = format!("This dump holds the base game only. {}", update_hint);
            } else if failed("version ") {
                msg = format!("These game files are a different version. This release needs {}.", versions_text(builds));
            }
        }
        if msg.is_empty() && failed("romfs/ ") {
            msg = "The romfs folder is empty or incomplete. Dump the game again, or copy the romfs folder again in binary mode.".to_string();
        }
        if msg.is_empty() {
            msg = "No usable game files found. Each of base/ or an updates/<version>/ folder needs exefs/ (main, sdk, subsdk0, rtld, main.npdm) and romfs/.".to_string();
        }
        report.errors.push(msg);
    }
    report
}

#[cfg(test)]
mod build_tests {
    use super::*;

    const JSON: &str = r#"{"title":"t","program_id":"0400A3A01EE4C000","builds":[
        {"id":"300","version":"3.0.0","main_build_id":"AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA","romfs":{"files":2,"bytes":10},"sha256":{}},
        {"id":"201","version":"2.0.1 (update 655360)","main_build_id":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","romfs":{"files":1,"bytes":5},"sha256":{}}]}"#;

    /// A dump folder with exefs/ and romfs/ directly in it: a main NSO header whose build ID is `id` (a byte), `files` romfs files.
    fn dump(name: &str, id: u8, files: usize) -> PathBuf {
        let root = std::env::temp_dir().join(format!("pkp-builds-{}-{}", name, std::process::id()));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(root.join("exefs")).unwrap();
        let mut head = vec![0u8; 0x70];
        head[..4].copy_from_slice(b"NSO0");
        head[0x40..0x54].fill(id);
        for f in EXEFS_FILES {
            fs::write(root.join("exefs").join(f), &head).unwrap();
        }
        let marker = ROMFS_MARKER_DIR.iter().fold(root.join("romfs"), |a, b| a.join(b));
        fs::create_dir_all(&marker).unwrap();
        for i in 0..files {
            fs::write(marker.join(format!("f{i}.bin")), [0u8; 5]).unwrap();
        }
        root
    }

    #[test]
    fn both_builds_are_accepted_and_the_main_one_is_named_to_update_to() {
        let builds = parse_builds(JSON).unwrap();
        assert_eq!(builds[0].id, "300");
        assert_eq!(builds[0].main_build_id, "aa".repeat(20),"build IDs are compared lower-case");
        assert_eq!(builds[1].romfs, RomfsNeed { files: 1, bytes: 5 });
        assert!(parse_builds(r#"{"builds":[]}"#).is_none() && parse_builds("{}").is_none());
        let (new, old, other) = (dump("new", 0xaa, 2), dump("old", 0xbb, 1), dump("other", 0xcc, 2));
        let (rn, ro) = (scan_need(new.to_str().unwrap(), Some(builds.clone())), scan_need(old.to_str().unwrap(), Some(builds.clone())));
        assert!(rn.chosen.is_some(), "{:?}", rn.errors);
        assert!(ro.chosen.is_some(), "the smaller 2.0.1a romfs is complete for its own build: {:?}", ro.errors);
        // 2.0.1a's one file is not enough for 3.0.0: the size is held to the build the exefs is
        let short = dump("short", 0xaa, 1);
        assert!(scan_need(short.to_str().unwrap(), Some(builds.clone())).chosen.is_none());
        let r = scan_need(other.to_str().unwrap(), Some(builds.clone()));
        assert!(r.chosen.is_none());
        assert_eq!(r.errors.join(" "), "These game files are a different version. This release needs 3.0.0 or 2.0.1 (update 655360).");
        // a dump without the update names the main version to update to
        let base = std::env::temp_dir().join(format!("pkp-builds-baseonly-{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        fs::create_dir_all(&base).unwrap();
        fs::rename(&other, base.join("base")).unwrap();
        let r = scan_need(base.to_str().unwrap(), Some(builds.clone()));
        assert_eq!(r.errors.join(" "), "This dump holds the base game only. Update the game on your Switch 2 to 3.0.0, then dump again.");
        let _ = fs::remove_dir_all(&base);
        for d in [new, old, short] {
            let _ = fs::remove_dir_all(d);
        }
    }
}

#[cfg(test)]
mod add_on_tests {
    use super::*;

    fn add_on(dir: &Path) {
        fs::create_dir_all(dir.join("0400A3A01EE4D001").join("romfs")).unwrap();
    }

    #[test]
    fn add_ons_are_found_from_the_dump_or_a_folder_inside_it() {
        let dump = std::env::temp_dir().join(format!("pkp-aoc-near-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dump);
        let update = dump.join("updates").join("655360");
        fs::create_dir_all(update.join("exefs")).unwrap();
        fs::create_dir_all(dump.join("base").join("romfs")).unwrap();
        fs::write(update.join("exefs").join("main"), b"").unwrap();
        fs::write(update.join("exefs").join("main.npdm"), b"").unwrap();
        // no add-ons anywhere
        assert!(add_ons_near(&dump).1.is_empty());
        // a folder that is not an add-on id, or has no romfs/, does not count
        fs::create_dir_all(dump.join("aoc").join("notanid").join("romfs")).unwrap();
        fs::create_dir_all(dump.join("aoc").join("0400A3A01EE4D002")).unwrap();
        assert!(add_ons_near(&dump).1.is_empty());
        add_on(&dump.join("aoc"));
        let want = (fwd(&dump.join("aoc")), vec!["0400A3A01EE4D001".to_string()]);
        for picked in [dump.clone(), update.clone(), update.join("exefs"), dump.join("base"), dump.join("base").join("romfs")] {
            assert_eq!(add_ons_near(&picked), want, "picked {}", picked.display());
        }
        assert_eq!(dump_root_of(&update.join("exefs")), Some(dump.clone()));
        assert_eq!(dump_root_of(&dump), None);
        let _ = fs::remove_dir_all(&dump);
    }
}
