// SPDX-License-Identifier: GPL-3.0-or-later
//! Crest, the launcher's third game (Dittobyte/Crest): the pure part. The launcher downloads Crest's release package
//! (gh_product_job.rs), puts it over its one install folder (`install_over`), and drives the package's own `Crest-launcher` without its
//! window (Crest docs/HOSTING.md): `--status` says whether the game is set up (`parse_status`), `--prepare --json` sets it up
//! (`parse_prepare_line`), `--describe-settings` says which keys of Crest.ini and controls.ini a host may offer (`described_keys`,
//! `apply_edits`). The launcher starts Crest.exe itself. The processes are crest_host.rs, the commands crest_cmds.rs.
//!
//! `<app local data>/crest/`: `game/` is the install (the package, plus what Set up and the game write there: Crest.exe, build/,
//! shader_cache/, save/, Crest.ini, nup_dump/); `current.json` names the release in it; `<tag>/` holds a download while it runs.

use serde::{Deserialize, Serialize};
use serde_json::Value;
use std::collections::{BTreeMap, BTreeSet};
use std::fs;
use std::path::{Path, PathBuf};

/// Unauthenticated: until the repository is public this answers 404, which is "not public yet".
pub const RELEASES_URL: &str = "https://api.github.com/repos/Dittobyte/Crest/releases?per_page=20";

/// The release package this platform installs (by the end of its name).
pub const ASSET_SUFFIX: &str = if cfg!(windows) { "-win64.zip" } else { "-linux-x64.tar.gz" };

/// Off in the release fork (FORK.md): Crest's releases are neither immutable nor attested, so this launcher never downloads them.
pub const SUPPORTED: bool = false;

/// The package's own launcher, which the host flags are asked of. The Linux package ships it as an AppImage.
pub const HOST_EXE: &str = if cfg!(windows) { "Crest-launcher.exe" } else { "Crest-launcher.AppImage" };

/// The newest release without the host flags: its Crest-launcher opens its window for `--status`, so the launcher never installs it.
pub const LAST_WITHOUT_HOSTING: &str = "v0.1.0";

/// The install folder in the launcher's Crest folder, and the record of the release in it.
pub const INSTALL_DIR: &str = "game";
pub const CURRENT_FILE: &str = "current.json";

/// The `format` of --status and --describe-settings this launcher reads.
pub const FORMAT: u64 = 1;

/// The files a crash leaves in the install folder (HOSTING.md "Play"); Crest_fatal.txt's first line is a heading.
pub const REPORT_FILES: [&str; 3] = ["Crest_fatal.txt", "Crest_crash.txt", "Crest_freeze.txt"];
/// The exit code and the start of Crest_fatal.txt that say the build does not fit this processor: Set up again.
pub const CPU_EXIT: i32 = 4;
pub const CPU_FATAL: &str = "fefw cannot start on this processor";

/// A release this launcher can host: newer than the last one without the host flags.
pub fn hosts(tag: &str) -> bool {
    crate::releases::is_newer(tag, LAST_WITHOUT_HOSTING)
}

#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
pub struct Current {
    pub tag: String,
}

/// The release in the install, when its Crest-launcher is there.
pub fn read_current(crest: &Path) -> Option<Current> {
    let c: Current = serde_json::from_str(&fs::read_to_string(crest.join(CURRENT_FILE)).ok()?).ok()?;
    (!c.tag.is_empty() && crest.join(INSTALL_DIR).join(HOST_EXE).is_file()).then_some(c)
}

/// One step of Set up, as --status lists it.
#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
pub struct Step {
    pub id: String,
    pub title: String,
    pub state: String,
}

/// Where Crest's files are (absolute, forward slashes).
#[derive(Serialize, Deserialize, Clone, Debug, PartialEq, Default)]
#[serde(default)]
pub struct Files {
    pub install: String,
    pub exe: String,
    pub config: String,
    pub controls: String,
    pub mods: String,
    pub saves: String,
    pub log: String,
    pub setup_log: String,
}

/// `Crest-launcher --status`: `state` is ready | setup | no_game.
#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
pub struct HostStatus {
    pub format: u64,
    #[serde(default)]
    pub version: String,
    pub state: String,
    #[serde(default)]
    pub message: String,
    #[serde(default)]
    pub steps: Vec<Step>,
    #[serde(default)]
    pub paths: Files,
}

/// The JSON --status printed (exit 0 ready, 3 not: both are answers). A format this launcher does not know is refused.
pub fn parse_status(stdout: &str) -> Result<HostStatus, String> {
    let line = stdout.lines().map(str::trim).rfind(|l| l.starts_with('{')).ok_or("Crest's launcher gave no status.")?;
    let s: HostStatus = serde_json::from_str(line).map_err(|e| format!("Crest's launcher gave a status this launcher cannot read: {e}"))?;
    if s.format != FORMAT {
        return Err(format!("Crest's launcher speaks a newer status format ({}). Update this launcher.", s.format));
    }
    if !matches!(s.state.as_str(), "ready" | "setup" | "no_game") {
        return Err(format!("Crest's launcher gave an unknown state ({}).", s.state));
    }
    Ok(s)
}

/// One stdout line of `--prepare --json`.
#[derive(Deserialize, Clone, Debug, PartialEq)]
#[serde(tag = "state", rename_all = "lowercase")]
pub enum PrepareLine {
    Progress {
        pct: f64,
        #[serde(default)]
        message: String,
    },
    Log {
        #[serde(default)]
        message: String,
    },
    Done {
        #[serde(default)]
        message: String,
    },
    Error {
        #[serde(default)]
        kind: String,
        #[serde(default)]
        message: String,
    },
}

/// A line that is no JSON object of the contract is None (prepare prints nothing else, but a line is never trusted to).
pub fn parse_prepare_line(line: &str) -> Option<PrepareLine> {
    serde_json::from_str(line.trim()).ok()
}

/// The `crest-prepare` payload: { state: running | done | error | cancelled, pct, message, kind (input | cpu | setup) }.
#[derive(Serialize, Clone, Debug, Default, PartialEq)]
pub struct PrepareProgress {
    pub state: String,
    pub pct: Option<f64>,
    pub message: String,
    pub kind: Option<String>,
}

impl PrepareProgress {
    pub fn running(&self) -> bool {
        self.state == "running"
    }

    /// The progress after `line` (a log line changes nothing).
    pub fn after(&self, line: &PrepareLine) -> PrepareProgress {
        match line {
            PrepareLine::Progress { pct, message } => PrepareProgress { state: "running".into(), pct: Some(pct.clamp(0.0, 100.0)), message: message.clone(), kind: None },
            PrepareLine::Log { .. } => self.clone(),
            PrepareLine::Done { message } => PrepareProgress { state: "done".into(), pct: Some(100.0), message: message.clone(), kind: None },
            PrepareLine::Error { kind, message } if kind == "cancelled" => PrepareProgress { state: "cancelled".into(), pct: None, message: message.clone(), kind: None },
            PrepareLine::Error { kind, message } => PrepareProgress { state: "error".into(), pct: None, message: message.clone(), kind: Some(kind.clone()) },
        }
    }
}

/// The two files the settings are in, by the description's file ids.
pub fn file_name(file: &str) -> Option<&'static str> {
    match file {
        "game" => Some("Crest.ini"),
        "controls" => Some("controls.ini"),
        _ => None,
    }
}

/// Every `section.key` the description lets a host write into `file` ("game" or "controls"): each field's `key`, `keys`, `defaults`
/// and the keys its options `set`. Set up's own paths are never among them.
pub fn described_keys(desc: &Value, file: &str) -> BTreeSet<String> {
    let mut out = BTreeSet::new();
    let sections = desc.get("sections").and_then(Value::as_array).cloned().unwrap_or_default();
    for s in sections.iter().filter(|s| s.get("file").and_then(Value::as_str) == Some(file)) {
        for f in s.get("fields").and_then(Value::as_array).into_iter().flatten() {
            let mut add = |k: &str| {
                if k.contains('.') {
                    out.insert(k.to_ascii_lowercase());
                }
            };
            if let Some(k) = f.get("key").and_then(Value::as_str) {
                add(k);
            }
            for k in f.get("keys").and_then(Value::as_array).into_iter().flatten().filter_map(Value::as_str) {
                add(k);
            }
            for k in f.get("defaults").and_then(Value::as_object).into_iter().flat_map(|o| o.keys()) {
                add(k);
            }
            for o in f.get("options").and_then(Value::as_array).into_iter().flatten() {
                for k in o.get("set").and_then(Value::as_object).into_iter().flat_map(|o| o.keys()) {
                    add(k);
                }
            }
        }
    }
    out
}

fn split_key(key: &str) -> Option<(&str, &str)> {
    key.split_once('.').filter(|(s, k)| !s.is_empty() && !k.is_empty())
}

/// The values `text` holds for `keys` (only those it has).
pub fn values_of(text: &str, keys: &BTreeSet<String>) -> BTreeMap<String, String> {
    let ini = crate::ini::Ini::parse(text);
    keys.iter().filter_map(|k| {
        let (s, key) = split_key(k)?;
        ini.get(s, key).map(|v| (k.clone(), v.trim().to_string()))
    }).collect()
}

/// One change the page sends: `section.key` = value.
#[derive(Deserialize, Clone, Debug)]
pub struct Edit {
    pub key: String,
    pub value: String,
}

/// `text` with `edits` applied line by line (ini.rs keeps comments, order and unknown keys). A key the description does not offer for
/// this file is refused, so nothing here can touch Set up's paths.
pub fn apply_edits(text: &str, edits: &[Edit], allowed: &BTreeSet<String>) -> Result<String, String> {
    let mut ini = crate::ini::Ini::parse(text);
    for e in edits {
        let key = e.key.to_ascii_lowercase();
        let (s, k) = split_key(&key).filter(|_| allowed.contains(&key)).ok_or_else(|| format!("{} is not a setting this launcher may change.", e.key))?;
        ini.set(s, k, &e.value);
    }
    Ok(ini.to_text())
}

/// The release package `top` takes the place of the one in `install` (HOSTING.md "Updates"): every file of the package replaces its
/// old self; in the package's own folders (tools/ and the like), files the package no longer has go; a table already in `locales/` is
/// kept (it may be the player's own translation); everything else in the folder is the player's or Set up's (Crest.exe, Crest.ini,
/// controls.ini, save/, shader_cache/, build/, mods/, nup_dump/, logs) and is never looked at. Old files go to `old` first, and any
/// failure moves back what had moved, so the install is either the old package or the new one. `old` is deleted on success.
pub fn install_over(install: &Path, top: &Path, old: &Path) -> Result<(), String> {
    let fwd = crate::dump::fwd;
    let _ = fs::remove_dir_all(old);
    fs::create_dir_all(install).map_err(|e| format!("Could not make {}: {e}", fwd(install)))?;
    let new_files = files_under(top);
    let new_set: BTreeSet<&PathBuf> = new_files.iter().collect();
    let locales = |rel: &Path| rel.components().next().is_some_and(|c| c.as_os_str().to_string_lossy().eq_ignore_ascii_case("locales"));
    let mut stale = Vec::new();
    for e in fs::read_dir(top).map_err(|e| e.to_string())?.flatten() {
        let name = PathBuf::from(e.file_name());
        if e.file_type().is_ok_and(|t| t.is_dir()) && !locales(&name) {
            stale.extend(files_under(&install.join(&name)).into_iter().map(|r| name.join(r)).filter(|r| !new_set.contains(r)));
        }
    }
    // (relative path, its old file went to `old`, the new file is in place)
    let mut done: Vec<(PathBuf, bool, bool)> = Vec::new();
    let mut step = || -> Result<(), String> {
        let aside = |rel: &Path| -> Result<(), String> {
            let dest = old.join(rel);
            fs::create_dir_all(dest.parent().unwrap_or(old)).map_err(|e| format!("Could not make {}: {e}", fwd(old)))?;
            crate::update_apply::mv(&install.join(rel), &dest).map_err(|e| format!("Could not move {} aside (is Crest or another program using it?): {e}", fwd(&install.join(rel))))
        };
        for rel in &stale {
            aside(rel)?;
            done.push((rel.clone(), true, false));
        }
        for rel in &new_files {
            let target = install.join(rel);
            let had = fs::symlink_metadata(&target).is_ok();
            if had && locales(rel) {
                continue;
            }
            if had {
                aside(rel)?;
            }
            done.push((rel.clone(), had, false));
            fs::create_dir_all(target.parent().unwrap_or(install)).map_err(|e| format!("Could not make {}: {e}", fwd(install)))?;
            crate::update_apply::mv(&top.join(rel), &target).map_err(|e| format!("Could not put {} in place: {e}", fwd(&target)))?;
            if let Some(last) = done.last_mut() {
                last.2 = true;
            }
        }
        Ok(())
    };
    if let Err(e) = step() {
        for (rel, had, placed) in done.iter().rev() {
            let target = install.join(rel);
            if *placed {
                let _ = fs::remove_file(&target);
            }
            if *had {
                let _ = crate::update_apply::mv(&old.join(rel), &target);
            }
        }
        return Err(format!("{e} Nothing was changed."));
    }
    let _ = fs::remove_dir_all(old);
    Ok(())
}

/// The files under `root`, relative to it (links are files: python-build-standalone ships some).
fn files_under(root: &Path) -> Vec<PathBuf> {
    let mut out = Vec::new();
    let mut todo = vec![PathBuf::new()];
    while let Some(rel) = todo.pop() {
        for e in fs::read_dir(root.join(&rel)).map(|r| r.flatten().collect::<Vec<_>>()).unwrap_or_default() {
            let r = rel.join(e.file_name());
            if e.file_type().is_ok_and(|t| t.is_dir()) {
                todo.push(r);
            } else {
                out.push(r);
            }
        }
    }
    out.sort();
    out
}

/// What a game that ended with `code` left for the player: the explanation of the newest report file written since `started`
/// (Crest_fatal.txt's first line is its heading), and whether it asks for Set up again (exit 4 and the processor message).
pub fn crash_report(install: &Path, started: std::time::SystemTime, code: Option<i32>) -> (Option<String>, bool) {
    if code == Some(0) {
        return (None, false);
    }
    let fresh = |name: &str| {
        let p = install.join(name);
        let at = fs::metadata(&p).and_then(|m| m.modified()).ok()?;
        (at >= started).then(|| fs::read_to_string(&p).ok()).flatten()
    };
    for name in REPORT_FILES {
        if let Some(text) = fresh(name) {
            let setup = code == Some(CPU_EXIT) && name == REPORT_FILES[0] && text.trim_start().starts_with(CPU_FATAL);
            let body = if name == REPORT_FILES[0] { text.lines().skip(1).collect::<Vec<_>>().join("\n") } else { text };
            let body = body.trim().to_string();
            return ((!body.is_empty()).then_some(body), setup);
        }
    }
    (None, false)
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn tmp(name: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("crest-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    fn put(p: PathBuf, s: &str) {
        fs::create_dir_all(p.parent().unwrap()).unwrap();
        fs::write(p, s).unwrap();
    }

    #[test]
    fn only_releases_with_the_host_flags() {
        assert!(!hosts("v0.1.0") && !hosts("0.0.9"));
        assert!(hosts("v0.1.1") && hosts("v0.2.0"));
    }

    #[test]
    fn status_is_read_and_unknown_formats_refused() {
        let ok = json!({"format": 1, "version": "0.2.0", "state": "setup", "message": "Set up is needed", "steps": [{"id": "build", "title": "B", "state": "todo"}],
            "paths": {"install": "C:/G", "exe": "C:/G/Crest.exe", "config": "C:/G/Crest.ini"}});
        let s = parse_status(&format!("noise\n{ok}\n")).unwrap();
        assert_eq!((s.state.as_str(), s.paths.exe.as_str(), s.steps.len()), ("setup", "C:/G/Crest.exe", 1));
        assert!(parse_status(&json!({"format": 2, "state": "ready"}).to_string()).is_err());
        assert!(parse_status(&json!({"format": 1, "state": "odd"}).to_string()).is_err());
        assert!(parse_status("").is_err());
    }

    #[test]
    fn prepare_lines_move_the_progress() {
        let p = PrepareProgress::default();
        let p = p.after(&parse_prepare_line(r#"{"state":"progress","pct":42.5,"message":"Translating the shaders"}"#).unwrap());
        assert_eq!((p.state.as_str(), p.pct), ("running", Some(42.5)));
        let same = p.after(&parse_prepare_line(r#"{"state":"log","message":"x"}"#).unwrap());
        assert_eq!(same, p);
        let err = p.after(&parse_prepare_line(r#"{"state":"error","kind":"input","message":"no"}"#).unwrap());
        assert_eq!((err.state.as_str(), err.kind.as_deref()), ("error", Some("input")));
        let stop = p.after(&parse_prepare_line(r#"{"state":"error","kind":"cancelled","message":""}"#).unwrap());
        assert_eq!(stop.state, "cancelled");
        assert_eq!(p.after(&parse_prepare_line(r#"{"state":"done","message":"Ready to play"}"#).unwrap()).pct, Some(100.0));
        assert!(parse_prepare_line("progress 0.5 text").is_none());
    }

    fn desc() -> Value {
        json!({"format": 1, "sections": [
            {"id": "picture", "file": "game", "fields": [
                {"id": "preset", "type": "select", "stored": false, "defaults": {"fefw.render_ratio": "0"}, "options": [{"value": "low", "set": {"fefw.shadow_size": "1024"}}]},
                {"id": "output", "type": "select", "key": "fefw.output", "defaults": {"fefw.output": "console"}},
                {"id": "size", "type": "size", "keys": ["display.width", "display.height"]}]},
            {"id": "sound", "file": "controls", "fields": [{"id": "volume", "type": "range", "key": "audio.volume"}]}]})
    }

    #[test]
    fn only_described_keys_are_written() {
        let keys = described_keys(&desc(), "game");
        assert_eq!(keys.iter().cloned().collect::<Vec<_>>(), ["display.height", "display.width", "fefw.output", "fefw.render_ratio", "fefw.shadow_size"]);
        assert_eq!(described_keys(&desc(), "controls").len(), 1);
        let text = "; mine\r\n[fs]\r\nexefs = x\r\n[fefw]\r\noutput = 1080p ; picked\r\nunknown = 7\r\n";
        let out = apply_edits(text, &[Edit { key: "fefw.output".into(), value: "4k".into() }, Edit { key: "FEFW.shadow_size".into(), value: "2048".into() }], &keys).unwrap();
        assert!(out.contains("output = 4k ; picked\r\n") && out.contains("unknown = 7") && out.contains("shadow_size = 2048") && out.starts_with("; mine\r\n"));
        assert!(apply_edits(text, &[Edit { key: "fs.exefs".into(), value: "y".into() }], &keys).is_err());
        let v = values_of(&out, &keys);
        assert_eq!(v.get("fefw.output").map(String::as_str), Some("4k"));
        assert!(!v.contains_key("display.width"));
    }

    #[test]
    fn a_new_package_replaces_only_its_own_files() {
        let d = tmp("over");
        let (inst, top, old) = (d.join("game"), d.join("new/Crest-0.2.0"), d.join("old"));
        put(inst.join("Crest-launcher.exe"), "old launcher");
        put(inst.join("tools/build/gone.py"), "stale");
        put(inst.join("tools/build/kept.py"), "old");
        put(inst.join("locales/zh.ini"), "the player's zh");
        put(inst.join("Crest.ini"), "mine");
        put(inst.join("save/slot"), "save");
        put(inst.join("build/done.json"), "{}");
        put(top.join("Crest-launcher.exe"), "new launcher");
        put(top.join("tools/build/kept.py"), "new");
        put(top.join("locales/zh.ini"), "shipped zh");
        put(top.join("locales/fr.ini"), "shipped fr");
        install_over(&inst, &top, &old).unwrap();
        let get = |p: &str| fs::read_to_string(inst.join(p)).unwrap();
        assert_eq!(get("Crest-launcher.exe"), "new launcher");
        assert_eq!(get("tools/build/kept.py"), "new");
        assert!(!inst.join("tools/build/gone.py").exists());
        assert_eq!(get("locales/zh.ini"), "the player's zh");
        assert_eq!(get("locales/fr.ini"), "shipped fr");
        assert_eq!((get("Crest.ini"), get("save/slot"), get("build/done.json")), ("mine".into(), "save".into(), "{}".into()));
        assert!(!old.exists());
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn the_first_package_makes_the_install() {
        let d = tmp("first");
        put(d.join("new/Crest-0.2.0/Crest-launcher.exe"), "x");
        install_over(&d.join("game"), &d.join("new/Crest-0.2.0"), &d.join("old")).unwrap();
        assert!(d.join("game/Crest-launcher.exe").is_file());
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn crash_reports_and_the_processor_check() {
        let d = tmp("crash");
        let before = std::time::SystemTime::now() - std::time::Duration::from_secs(5);
        assert_eq!(crash_report(&d, before, Some(1)), (None, false));
        put(d.join("Crest_fatal.txt"), "fefw cannot start on this processor\nIt needs AVX2.\n");
        assert_eq!(crash_report(&d, before, Some(4)), (Some("It needs AVX2.".into()), true));
        assert_eq!(crash_report(&d, before, Some(1)).1, false);
        assert_eq!(crash_report(&d, before, Some(0)), (None, false));
        let later = std::time::SystemTime::now() + std::time::Duration::from_secs(60);
        assert_eq!(crash_report(&d, later, Some(4)), (None, false), "an old report is not this run's");
        let _ = fs::remove_dir_all(&d);
    }

    #[test]
    fn current_needs_its_launcher() {
        let d = tmp("current");
        assert!(read_current(&d).is_none());
        put(d.join(CURRENT_FILE), &json!({"tag": "v0.2.0"}).to_string());
        assert!(read_current(&d).is_none());
        put(d.join(INSTALL_DIR).join(HOST_EXE), "x");
        assert_eq!(read_current(&d).unwrap().tag, "v0.2.0");
        let _ = fs::remove_dir_all(&d);
    }
}
