// SPDX-License-Identifier: GPL-3.0-or-later
//! The Mods page's Browse tab: the community mod hub's list, `hub/resolved.json` (schema 2) of the Modtopia repository, read raw from
//! GitHub. Mods are listed there without review: anyone can submit a GitHub repo, and the hub's Action resolves its latest release
//! every hour (the package's own mod.toml, the release file with its size and SHA-256, and warnings about what the mod can do). The
//! launcher keeps the last good copy in its settings folder for browsing offline, and shows the mods made for this game version whose
//! `needs` range holds the core this launcher carries (and that have code for this platform), plus the listed ones with no release yet
//! ("Coming soon"). Fields it does not know are ignored; an entry it cannot read is left out, never the whole list. Entries the
//! launcher never shows (mods_hidden.rs) are dropped here, so every reader of the list sees the same mods.

use serde::{Deserialize, Serialize};
use std::path::Path;
use std::sync::Mutex;

use crate::download;
use crate::modtopia_ffi as ffi;

pub const LIST_URL: &str = "https://raw.githubusercontent.com/Dittobyte/modtopia/main/hub/resolved.json";
/// The hub's site: its mods page and the way to submit a mod.
pub const HUB_SITE: &str = "https://dittobyte.github.io/modtopia/";
const SCHEMA: u64 = 2;
const LIST_LIMIT: u64 = 4 << 20;
/// Longest text the launcher keeps of one field the hub took from a package (a description): plain text, never markup, and a runaway
/// one is cut rather than drawn whole.
const TEXT_LIMIT: usize = 4000;
/// Longest short field (a name, an author, a host, a warning code), and how many items of a list field are kept.
const SHORT_LIMIT: usize = 200;
const ITEMS_LIMIT: usize = 20;

/// A field the launcher only shows: a wrong type reads as absent, never as an unreadable entry.
fn lenient<'de, D, T>(d: D) -> Result<T, D::Error>
where
    D: serde::Deserializer<'de>,
    T: serde::de::DeserializeOwned + Default,
{
    let v = serde_json::Value::deserialize(d)?;
    Ok(serde_json::from_value(v).unwrap_or_default())
}

fn clip(s: &str, max: usize) -> String {
    s.trim().chars().take(max).collect()
}

fn clip_all(list: &[String]) -> Vec<String> {
    list.iter().map(|s| clip(s, SHORT_LIMIT)).filter(|s| !s.is_empty()).take(ITEMS_LIMIT).collect()
}

/// A release file: its address on GitHub, file name, size and SHA-256, as the hub's Action found them.
#[derive(Deserialize, Serialize, Clone, Debug, PartialEq)]
pub struct Download {
    pub url: String,
    pub file: String,
    pub size: u64,
    pub sha256: String,
}

/// One mod of the list as the hub publishes it (the fields the launcher uses). Everything after `status` is the package's mod.toml, so a
/// record with no release (`status` "no_release") has placeholders there and only its repo and key count. One repo may list several
/// mods (each under its own tag prefix and key).
#[derive(Deserialize, Clone, Debug, Default)]
pub struct Entry {
    /// the GitHub repo the mod is released from, `owner/name`
    pub repo: String,
    /// the ratings key, as the hub gives it (`repo` with `/` as `__`, and `__<tag prefix>` after it for a repo that releases several
    /// mods): read, never worked out, since only the hub knows the prefix
    pub key: String,
    /// "ok" (a release with a valid package) or "no_release"; any other status is left out at `parse`
    pub status: String,
    #[serde(default, deserialize_with = "lenient")]
    pub id: String,
    #[serde(default, deserialize_with = "lenient")]
    pub name: String,
    #[serde(default, deserialize_with = "lenient")]
    pub version: String,
    #[serde(default, deserialize_with = "lenient")]
    pub description: String,
    #[serde(default, deserialize_with = "lenient")]
    pub authors: Vec<String>,
    #[serde(default, deserialize_with = "lenient")]
    pub license: String,
    #[serde(default, deserialize_with = "lenient")]
    pub game: Vec<String>,
    #[serde(default, deserialize_with = "lenient")]
    pub needs: String,
    /// "gameplay" or "visual" (legacy field from older resolved.json)
    #[serde(default, deserialize_with = "lenient")]
    pub affects: String,
    /// Link Play requirement: "all", "host", or "client"
    #[serde(default, deserialize_with = "lenient")]
    pub scope: String,
    /// category tags from hub/tags.json
    #[serde(default, deserialize_with = "lenient")]
    pub tags: Vec<String>,
    /// the platforms its package has code for (empty: a data-only mod, every platform)
    #[serde(default, deserialize_with = "lenient")]
    pub platforms: Vec<String>,
    /// the internet hosts it talks to
    #[serde(default, deserialize_with = "lenient")]
    pub network: Vec<String>,
    /// the hub's warning codes (`native_code`, `network`, ...): the page words them
    #[serde(default, deserialize_with = "lenient")]
    pub warnings: Vec<String>,
    #[serde(default, deserialize_with = "lenient")]
    pub source: String,
    #[serde(default, deserialize_with = "lenient")]
    pub page: String,
    #[serde(default, deserialize_with = "lenient")]
    pub download: Option<Download>,
    /// One of the project's own mods still downloaded from the old hub's server (`LEGACY_HOST`), until they move to GitHub releases.
    /// Only such a record may download from there.
    #[serde(default, deserialize_with = "lenient")]
    pub legacy: bool,
}

pub const OK: &str = "ok";
pub const NO_RELEASE: &str = "no_release";

/// The list, read: only the entries the launcher may show.
#[derive(Clone, Debug, Default)]
pub struct Catalog {
    pub mods: Vec<Entry>,
}

impl Catalog {
    /// Whether `key` is a mod of this list (ratings are only for those).
    pub fn has_key(&self, key: &str) -> bool {
        !key.is_empty() && self.mods.iter().any(|m| m.key == key)
    }
}

/// `owner/name` as GitHub allows them: an owner of letters, digits and `-`; a name of letters, digits, `.`, `_` and `-` (never `.` or
/// `..`). Anything else cannot be a repo, so no address is built from it.
pub fn repo_ok(repo: &str) -> bool {
    let Some((owner, name)) = repo.split_once('/') else { return false };
    let owner_ok = (1..=39).contains(&owner.len()) && owner.chars().all(|c| c.is_ascii_alphanumeric() || c == '-');
    let name_ok = (1..=100).contains(&name.len()) && name != "." && name != ".." && name.chars().all(|c| c.is_ascii_alphanumeric() || matches!(c, '.' | '_' | '-'));
    owner_ok && name_ok
}

fn key_ok(key: &str) -> bool {
    !key.is_empty() && key.len() <= 160 && key.chars().all(|c| c.is_ascii_alphanumeric() || matches!(c, '.' | '_' | '-'))
}

/// The entry is one the launcher may show: a readable repo and key, and for a release the package's id, name and version.
fn readable(e: &Entry) -> bool {
    let base = repo_ok(&e.repo) && key_ok(&e.key);
    match e.status.as_str() {
        OK => base && !e.id.trim().is_empty() && !e.name.trim().is_empty() && !e.version.trim().is_empty(),
        NO_RELEASE => base,
        _ => false,
    }
}

/// Reads a resolved.json. Err for anything but schema 2. Left out: entries that cannot be read, a status other than ok and no_release,
/// a second release of a mod id already listed (the hub's duplicate rule makes ids unique; the first one counts), and the mods
/// Recompia never shows (mods_hidden.rs).
pub fn parse(body: &[u8]) -> Result<Catalog, String> {
    let v: serde_json::Value = serde_json::from_slice(body).map_err(|e| format!("The mod list cannot be read: {}", e))?;
    if v.get("schema").and_then(|s| s.as_u64()) != Some(SCHEMA) {
        return Err("The mod list is in a newer format than this launcher reads. Update the launcher to browse mods.".into());
    }
    let mut mods: Vec<Entry> = Vec::new();
    for m in v.get("mods").and_then(|m| m.as_array()).map(Vec::as_slice).unwrap_or_default() {
        let Ok(e) = serde_json::from_value::<Entry>(m.clone()) else { continue };
        // a record with no release carries a placeholder id, which names no mod
        let id = if e.status == OK { e.id.as_str() } else { "" };
        if !readable(&e) || crate::mods_hidden::hidden(&e.repo, id) {
            continue;
        }
        if e.status == OK && mods.iter().any(|o| o.status == OK && o.id == e.id) {
            continue;
        }
        mods.push(e);
    }
    Ok(Catalog { mods })
}

/// A release made for `game` (`ffi::game_version`) and a core this launcher has, with code for this platform (or none).
pub fn fits(e: &Entry, game: &str) -> bool {
    e.status == OK
        && e.game.iter().any(|g| g == game)
        && ffi::version_satisfies(&ffi::core_version(), &e.needs) == Some(true)
        && (e.platforms.is_empty() || e.platforms.iter().any(|p| p == ffi::platform_tag()))
}

/// The old hub's download server, kept for the records the hub flags `legacy` (the project's own mods, for now).
pub const LEGACY_HOST: &str = "https://downloads.pokopia-native.workers.dev/mods/";

/// A download the launcher takes: a release file of the entry's own repo
/// (`https://github.com/<owner>/<name>/releases/download/<tag>/<file>`, the repo compared without case), a plain `.pkmod` file name, a
/// size and a SHA-256. GitHub answers with a redirect to its file host; the size and SHA-256 are what make the file the one listed.
/// A `legacy` record may instead name a file under `LEGACY_HOST` (`.../mods/<path>/<file>`), fetched with no redirect.
pub fn download_ok(e: &Entry) -> bool {
    let Some(d) = e.download.as_ref() else { return false };
    let name_ok = !d.file.is_empty() && d.file.ends_with(".pkmod") && !d.file.starts_with('.') && !d.file.contains(['/', '\\', ':', '\0']);
    let hex_ok = d.sha256.len() == 64 && d.sha256.chars().all(|c| c.is_ascii_hexdigit());
    let plain = d.url.is_ascii() && !d.url.contains("..") && !d.url.chars().any(|c| c.is_ascii_control() || matches!(c, '%' | '?' | '#' | '@' | '\\' | ' ' | '"' | '&'));
    let release = release_path(&d.url, &e.repo).is_some_and(|rest| rest.split_once('/').is_some_and(|(tag, file)| !tag.is_empty() && file == d.file));
    let legacy = e.legacy && d.url.strip_prefix(LEGACY_HOST).is_some_and(|rest| !rest.split('/').any(str::is_empty) && rest.rsplit('/').next() == Some(d.file.as_str()));
    name_ok && hex_ok && d.size > 0 && plain && repo_ok(&e.repo) && (release || legacy)
}

/// The HTTP agent for a download `download_ok` took: GitHub's release address redirects to its file host; the old server does not.
pub fn download_agent(e: &Entry) -> ureq::Agent {
    crate::download::agent(!e.legacy)
}

/// What follows `https://github.com/<repo>/releases/download/` in `url`, None when it is not a release file address of `repo`.
fn release_path<'a>(url: &'a str, repo: &str) -> Option<&'a str> {
    let rest = url.strip_prefix("https://github.com/")?;
    let (head, tail) = (rest.get(..repo.len())?, rest.get(repo.len()..)?);
    head.eq_ignore_ascii_case(repo).then_some(())?;
    tail.strip_prefix("/releases/download/")
}

/// This session's copy of the list, and whether it came from the cache file (offline).
#[derive(Default)]
pub struct CatalogStore(Mutex<Option<(Catalog, bool)>>);

/// The list: this session's copy unless `refresh`, else one GET from GitHub, else the cache file `cache` (offline), else an error.
/// The lock is held over the GET, so the page's calls make one request between them.
pub fn load(store: &CatalogStore, cache: &Path, refresh: bool) -> Result<(Catalog, bool), String> {
    let mut mem = store.0.lock().unwrap_or_else(|e| e.into_inner());
    if let (Some(c), false) = (mem.as_ref(), refresh) {
        return Ok(c.clone());
    }
    let fetched = fetch().and_then(|body| parse(&body).map(|c| (body, c)));
    let got = match fetched {
        Ok((body, c)) => {
            if let Err(e) = crate::settings::write_atomic(cache, &String::from_utf8_lossy(&body)) {
                eprintln!("mod list not cached: {}", e);
            }
            eprintln!("mod list: {} mods read from the hub", c.mods.len());
            (c, false)
        }
        Err(e) => {
            eprintln!("mod list: {}", e);
            let cached = std::fs::read(cache).ok().and_then(|b| parse(&b).ok());
            match cached.or_else(|| mem.take().map(|(c, _)| c)) {
                Some(c) => (c, true),
                None => return Err("The mod list could not be loaded. Check the internet connection and try again.".into()),
            }
        }
    };
    *mem = Some(got.clone());
    Ok(got)
}

fn fetch() -> Result<Vec<u8>, String> {
    use std::io::Read;
    let resp = download::agent(false).get(LIST_URL).call().map_err(|e| e.to_string())?;
    let mut body = Vec::new();
    resp.into_reader().take(LIST_LIMIT).read_to_end(&mut body).map_err(|e| e.to_string())?;
    Ok(body)
}

/// One mod of the Browse tab.
#[derive(Serialize, Clone, Debug)]
pub struct CardView {
    /// the ratings key
    pub key: String,
    /// the mod's id ("" while it has no release)
    pub id: String,
    pub repo: String,
    /// the package's name; the repo's name while it has no release
    pub name: String,
    pub version: String,
    pub description: String,
    pub authors: Vec<String>,
    pub license: String,
    pub gameplay: bool,
    pub scope: String,
    pub tags: Vec<String>,
    /// the internet hosts it talks to
    pub network: Vec<String>,
    /// the hub's warning codes, as the hub gave them (the page words the ones it knows)
    pub warnings: Vec<String>,
    /// the package size in bytes, 0 when there is no download
    pub size: u64,
    /// the repo's page and its release page, "" when not a link the launcher opens (open.rs)
    pub source: String,
    pub page: String,
    /// listed, with no release yet ("Coming soon")
    pub soon: bool,
    /// it has a download the launcher takes
    pub available: bool,
    /// the installed version, "" when it is not installed
    pub installed: String,
    /// the list has a newer version than the installed one
    pub newer: bool,
}

/// The Browse tab.
#[derive(Serialize, Clone, Debug)]
pub struct CatalogView {
    /// read from the copy kept for offline browsing
    pub offline: bool,
    /// the game version this launcher is for
    pub game: String,
    /// the hub's site (its mods page and the way to submit one)
    pub hub: String,
    /// canonical tag IDs in display order (from Modtopia core's shared taxonomy)
    pub tags: Vec<String>,
    pub mods: Vec<CardView>,
}

/// The cards of the mods that fit, and of the listed ones with no release yet, with what is installed (`installed`: id and version of
/// each installed mod).
pub fn view(c: &Catalog, offline: bool, installed: &[(String, String)]) -> CatalogView {
    view_for(c, offline, installed, ffi::game_version())
}

/// `view` for the game version `game`.
pub fn view_for(c: &Catalog, offline: bool, installed: &[(String, String)], game: &str) -> CatalogView {
    let link = |u: &str| if crate::open::openable_link(u) { u.to_string() } else { String::new() };
    let mods = c
        .mods
        .iter()
        .filter(|e| e.status == NO_RELEASE || fits(e, game))
        .map(|e| {
            if e.status == NO_RELEASE {
                return soon_card(e);
            }
            let have = installed.iter().find(|(id, _)| *id == e.id).map(|(_, v)| v.clone()).unwrap_or_default();
            let scope = match e.scope.as_str() {
                "all" | "host" | "client" => e.scope.clone(),
                _ => match e.affects.as_str() {
                    "visual" | "local" => "client".to_string(),
                    _ => "all".to_string(),
                },
            };
            let mut tags = clip_all(&e.tags);
            if tags.is_empty() {
                let aff = clip(&e.affects, SHORT_LIMIT);
                if !aff.is_empty() {
                    tags.push(aff);
                }
            }
            CardView {
                key: e.key.clone(),
                id: e.id.clone(),
                repo: e.repo.clone(),
                name: clip(&e.name, SHORT_LIMIT),
                version: clip(&e.version, SHORT_LIMIT),
                description: clip(&e.description, TEXT_LIMIT),
                authors: clip_all(&e.authors),
                license: clip(&e.license, SHORT_LIMIT),
                gameplay: scope == "all",
                scope,
                tags,
                network: clip_all(&e.network),
                warnings: clip_all(&e.warnings),
                size: e.download.as_ref().map_or(0, |d| d.size),
                source: link(&e.source),
                page: link(&e.page),
                soon: false,
                available: download_ok(e),
                newer: !have.is_empty() && ffi::version_compare(&e.version, &have) == std::cmp::Ordering::Greater,
                installed: have,
            }
        })
        .collect();
    CatalogView { offline, game: game.to_string(), hub: HUB_SITE.to_string(), tags: ffi::known_tags(), mods }
}

/// The card of a mod listed with no release yet: its package fields are the hub's placeholders, so it is named after its repo (and
/// the tag prefix its key carries, for a repo that releases several mods) and links to the repo only.
fn soon_card(e: &Entry) -> CardView {
    let repo_name = e.repo.split_once('/').map_or("", |(_, n)| n);
    let repo_key = e.repo.replace('/', "__");
    let prefix = match (e.key.get(..repo_key.len()), e.key.get(repo_key.len()..)) {
        (Some(head), Some(rest)) if head.eq_ignore_ascii_case(&repo_key) => rest.strip_prefix("__").unwrap_or(""),
        _ => "",
    };
    let name = if prefix.is_empty() { repo_name.to_string() } else { format!("{repo_name} ({prefix})") };
    CardView {
        key: e.key.clone(),
        id: String::new(),
        repo: e.repo.clone(),
        name: clip(&name, SHORT_LIMIT),
        version: String::new(),
        description: String::new(),
        authors: Vec::new(),
        license: String::new(),
        gameplay: false,
        scope: String::new(),
        tags: Vec::new(),
        network: Vec::new(),
        warnings: Vec::new(),
        size: 0,
        source: format!("https://github.com/{}", e.repo),
        page: String::new(),
        soon: true,
        available: false,
        installed: String::new(),
        newer: false,
    }
}

#[cfg(test)]
pub(crate) mod tests {
    use super::*;

    pub(crate) const SHA: &str = "e70a6ef937952a9fe23aa7847df56f787fa8164129d53a081c1bec664b228ab8";

    /// One release entry of a hand-made resolved.json: mod `id` at `version` from repo `repo`, `extra` fields before the download.
    pub(crate) fn entry(repo: &str, id: &str, version: &str, extra: &str) -> String {
        let key = repo.replace('/', "__");
        format!(
            r#"{{"repo": "{repo}", "key": "{key}", "id": "{id}", "name": "{id} name", "version": "{version}", "game": ["2.0.1"], "needs": ">=0.2.0 <1.0.0",
               "affects": "visual", "status": "ok", {extra}
               "download": {{"url": "https://github.com/{repo}/releases/download/v{version}/{id}-{version}.pkmod", "file": "{id}-{version}.pkmod", "size": 10, "sha256": "{SHA}"}}}}"#
        )
    }

    pub(crate) fn list(mods: &[String]) -> Catalog {
        parse(format!(r#"{{"schema": 2, "generated": "2026-12-04T20:00:00Z", "mods": [{}]}}"#, mods.join(",")).as_bytes()).unwrap()
    }

    const SAMPLE: &str = r#"{"schema": 2, "generated": "2026-12-04T20:00:00Z", "future_field": [1, 2],
      "mods": [
        {"repo": "someone/auto-run", "key": "someone__auto-run", "id": "auto_run", "name": "Auto-Run", "version": "1.0.0", "description": "Runs.\nOn its own.",
         "authors": ["A", "B"], "license": "MIT", "game": ["2.0.1"], "needs": ">=0.2.0 <1.0.0", "affects": "visual", "platforms": [],
         "network": ["host.example"], "tag": "v1.0.0", "published": "2026-12-01T10:00:00Z",
         "download": {"url": "https://github.com/someone/auto-run/releases/download/v1.0.0/auto_run-1.0.0.pkmod", "file": "auto_run-1.0.0.pkmod", "size": 12345,
                      "sha256": "e70a6ef937952a9fe23aa7847df56f787fa8164129d53a081c1bec664b228ab8"},
         "source": "https://github.com/someone/auto-run", "page": "https://github.com/someone/auto-run/releases/tag/v1.0.0",
         "warnings": ["native_code", "network", "something_new"], "status": "ok", "new": true},
        {"repo": "someone/soon", "key": "someone__soon", "id": "auto_run", "name": "placeholder", "version": "0.0.0", "status": "no_release"},
        {"repo": "someone/soon", "key": "someone__soon__part-two-v", "id": "", "name": "", "status": "no_release"},
        {"repo": "someone/broken", "key": "someone__broken", "id": "x", "name": "x", "reason": "no .pkmod in the latest release", "status": "bad_package"},
        {"repo": "someone/odd", "key": "someone__odd", "status": "later"},
        {"repo": "not a repo", "key": "x", "id": "x", "name": "X", "version": "1.0.0", "status": "ok"},
        {"repo": "someone/noid", "key": "someone__noid", "name": "No id", "version": "1.0.0", "status": "ok"},
        {"repo": "someone/again", "key": "someone__again", "id": "auto_run", "name": "Second", "version": "2.0.0", "status": "ok"},
        {"repo": "someone/old", "key": "someone__old", "id": "old_only", "name": "Old", "version": "1.0.0", "game": ["1.0.5"], "needs": ">=0.1.0", "status": "ok"},
        {"repo": "someone/new", "key": "someone__new", "id": "too_new", "name": "New", "version": "1.0.0", "game": ["2.0.1"], "needs": ">=99.0.0", "status": "ok"},
        {"repo": "someone/elsewhere", "key": "someone__elsewhere", "id": "other_os", "name": "Other OS", "version": "1.0.0", "game": ["2.0.1"], "needs": ">=0.2.0",
         "platforms": ["no-such-platform"], "status": "ok"},
        {"repo": "someone/typed", "key": "someone__typed", "id": "typed", "name": "Typed", "version": "1.0.0", "game": ["2.0.1"], "needs": ">=0.2.0",
         "authors": "not a list", "description": 7, "network": true, "warnings": {"a": 1}, "download": "nope", "status": "ok"},
        {"key": "no_repo", "status": "no_release"},
        "not an object"
      ]}"#;

    #[test]
    fn reads_schema_2_and_skips_what_it_cannot_read() {
        let c = parse(SAMPLE.as_bytes()).unwrap();
        let keys: Vec<&str> = c.mods.iter().map(|m| m.key.as_str()).collect();
        assert_eq!(keys, ["someone__auto-run", "someone__soon", "someone__soon__part-two-v", "someone__old", "someone__new", "someone__elsewhere", "someone__typed"],
            "bad_package, an unknown status, a bad repo, no id, a second auto_run, no repo and a non-object are left out; a placeholder id is no duplicate");
        let t = &c.mods[6];
        assert!(t.authors.is_empty() && t.description.is_empty() && t.network.is_empty() && t.warnings.is_empty() && t.download.is_none(), "a wrong type is absent");
        assert!(c.has_key("someone__soon") && !c.has_key("someone__broken") && !c.has_key(""));
        assert!(parse(br#"{"schema": 1, "mods": []}"#).is_err() && parse(b"nope").is_err());
        assert!(parse(br#"{"schema": 2}"#).unwrap().mods.is_empty());
    }

    #[test]
    fn shows_what_fits_and_what_is_coming() {
        let c = parse(SAMPLE.as_bytes()).unwrap();
        let v = view_for(&c, false, &[("auto_run".into(), "0.9.0".into())], "2.0.1");
        let keys: Vec<&str> = v.mods.iter().map(|m| m.key.as_str()).collect();
        assert_eq!(keys, ["someone__auto-run", "someone__soon", "someone__soon__part-two-v", "someone__typed"], "another game version, a newer core and another platform are not shown");
        let a = &v.mods[0];
        assert!(a.available && a.newer && !a.gameplay && !a.soon && a.installed == "0.9.0");
        assert_eq!((a.size, a.network.as_slice(), a.warnings.len()), (12345, ["host.example".to_string()].as_slice(), 3));
        assert_eq!((a.source.as_str(), a.page.as_str()), ("https://github.com/someone/auto-run", "https://github.com/someone/auto-run/releases/tag/v1.0.0"));
        let s = &v.mods[1];
        assert!(s.soon && !s.available && s.id.is_empty() && s.installed.is_empty() && s.version.is_empty(), "the placeholders are not shown, nor installed");
        assert_eq!(s.name, "soon", "a mod with no release is named after its repo");
        assert_eq!(s.source, "https://github.com/someone/soon");
        assert_eq!(v.mods[2].name, "soon (part-two-v)", "and the tag prefix its key carries");
        assert!(!v.mods[3].available, "no download: nothing to install");
        assert_eq!(v.hub, HUB_SITE);
    }

    #[test]
    fn one_repo_may_list_several_mods_each_under_its_own_key() {
        let one = entry("Dittobyte/modtopia", "auto_run", "1.0.0", "").replace("\"key\": \"Dittobyte__modtopia\"", "\"key\": \"Dittobyte__modtopia__auto-run-v\"");
        let two = entry("Dittobyte/modtopia", "hide_hud", "1.0.0", "").replace("\"key\": \"Dittobyte__modtopia\"", "\"key\": \"Dittobyte__modtopia__hide-hud-v\"");
        let c = list(&[one, two]);
        assert_eq!(c.mods.iter().map(|m| m.key.as_str()).collect::<Vec<_>>(), ["Dittobyte__modtopia__auto-run-v", "Dittobyte__modtopia__hide-hud-v"], "the key is read as given");
        assert!(c.mods.iter().all(download_ok), "both are release files of the one repo");
        assert!(c.has_key("Dittobyte__modtopia__hide-hud-v") && !c.has_key("Dittobyte__modtopia"));
    }

    #[test]
    fn the_mods_recompia_never_shows_are_left_out() {
        let hidden = crate::mods_hidden::IDS[0];
        let c = list(&[entry("someone/voices", hidden, "1.0.0", ""), entry("someone/auto-run", "auto_run", "1.0.0", "")]);
        assert_eq!(c.mods.iter().map(|m| m.id.as_str()).collect::<Vec<_>>(), ["auto_run"]);
        assert!(!c.has_key("someone__voices"), "nor rated");
    }

    #[test]
    fn a_long_description_is_cut_not_dropped() {
        let long = "x".repeat(TEXT_LIMIT + 500);
        let c = list(&[entry("a/b", "a", "1.0.0", &format!(r#""description": "{long}","#))]);
        assert_eq!(view_for(&c, false, &[], "2.0.1").mods[0].description.chars().count(), TEXT_LIMIT);
    }

    #[test]
    fn downloads_come_from_the_entrys_own_releases_only() {
        let good = || parse(format!(r#"{{"schema": 2, "mods": [{}]}}"#, entry("Some-One/my.mod", "a", "1.0.0", "")).as_bytes()).unwrap().mods.remove(0);
        assert!(download_ok(&good()));
        let bad = |f: &dyn Fn(&mut Entry)| {
            let mut e = good();
            f(&mut e);
            !download_ok(&e)
        };
        let url = |e: &mut Entry, u: &str| e.download.as_mut().unwrap().url = u.to_string();
        assert!(!bad(&|e| url(e, "https://github.com/some-one/MY.MOD/releases/download/v1.0.0/a-1.0.0.pkmod")), "the repo is compared without case");
        assert!(bad(&|e| url(e, "http://github.com/Some-One/my.mod/releases/download/v1.0.0/a-1.0.0.pkmod")));
        assert!(bad(&|e| url(e, "https://github.com/other/my.mod/releases/download/v1.0.0/a-1.0.0.pkmod")), "another repo");
        assert!(bad(&|e| url(e, "https://github.com/Some-One/my.mod2/releases/download/v1.0.0/a-1.0.0.pkmod")), "a repo that only starts the same");
        assert!(bad(&|e| url(e, "https://github.com.evil.example/Some-One/my.mod/releases/download/v1.0.0/a-1.0.0.pkmod")));
        assert!(bad(&|e| url(e, "https://github.com/Some-One/my.mod/archive/v1.0.0/a-1.0.0.pkmod")), "not a release file");
        assert!(bad(&|e| url(e, "https://github.com/Some-One/my.mod/releases/download/a-1.0.0.pkmod")), "no tag");
        assert!(bad(&|e| url(e, "https://github.com/Some-One/my.mod/releases/download/v1.0.0/x/a-1.0.0.pkmod")), "a deeper path");
        assert!(bad(&|e| url(e, "https://github.com/Some-One/my.mod/releases/download/v1.0.0/b-1.0.0.pkmod")), "another file than the one named");
        assert!(bad(&|e| url(e, "https://github.com/Some-One/my.mod/releases/download/../../x/releases/download/v1/a-1.0.0.pkmod")));
        assert!(bad(&|e| url(e, "https://github.com/Some-One/my.mod/releases/download/v1%2F/a-1.0.0.pkmod")));
        assert!(bad(&|e| url(e, "https://github.com/Some-One/my.mod/releases/download/v1.0.0/a-1.0.0.pkmod?x=1")));
        assert!(bad(&|e| url(e, "https://user@github.com/Some-One/my.mod/releases/download/v1.0.0/a-1.0.0.pkmod")));
        assert!(bad(&|e| url(e, "https://downloads.example/mods/a/1.0.0/a-1.0.0.pkmod")), "the old hub's own server");
        assert!(bad(&|e| e.repo = "Some-One/../my.mod".into()));
        assert!(bad(&|e| e.download.as_mut().unwrap().file = "a.dll".into()));
        assert!(bad(&|e| e.download.as_mut().unwrap().sha256 = "zz".into()));
        assert!(bad(&|e| e.download.as_mut().unwrap().size = 0));
        assert!(bad(&|e| e.download = None));
    }

    #[test]
    fn only_a_legacy_record_may_download_from_the_old_server() {
        let old = "https://downloads.pokopia-native.workers.dev/mods/auto_run/1.0.0/auto_run-1.0.0.pkmod";
        let at = |legacy: bool, url: &str| {
            let flag = if legacy { r#""legacy": true,"# } else { "" };
            let mut e = list(&[entry("Dittobyte/modtopia", "auto_run", "1.0.0", flag)]).mods.remove(0);
            e.download.as_mut().unwrap().url = url.to_string();
            e
        };
        assert!(download_ok(&at(true, old)), "a flagged record");
        assert!(!download_ok(&at(false, old)), "an unflagged one keeps the GitHub release rule");
        assert!(download_ok(&at(true, "https://github.com/Dittobyte/modtopia/releases/download/v1.0.0/auto_run-1.0.0.pkmod")), "a flagged record may still use its release");
        for bad in [
            "http://downloads.pokopia-native.workers.dev/mods/auto_run/1.0.0/auto_run-1.0.0.pkmod",
            "https://downloads.pokopia-native.workers.dev/other/auto_run-1.0.0.pkmod",
            "https://downloads.pokopia-native.workers.dev/mods/auto_run/1.0.0/other-1.0.0.pkmod",
            "https://downloads.pokopia-native.workers.dev/mods//auto_run-1.0.0.pkmod",
            "https://downloads.pokopia-native.workers.dev/mods/../x/auto_run-1.0.0.pkmod",
            "https://downloads.pokopia-native.workers.dev.evil.example/mods/auto_run-1.0.0.pkmod",
            "https://downloads.pokopia-native.workers.dev/mods/auto_run-1.0.0.pkmod?x=1",
        ] {
            assert!(!download_ok(&at(true, bad)), "{bad}");
        }
        assert!(!at(false, old).legacy && list(&[entry("a/b", "b", "1.0.0", r#""legacy": "yes","#)]).mods[0].download.is_some(), "a flag that does not read is no flag");
    }

    #[test]
    fn repo_names_are_githubs() {
        for ok in ["a/b", "Some-One/my.mod", "x/y_z-1"] {
            assert!(repo_ok(ok), "{ok}");
        }
        for bad in ["", "a", "a/", "/b", "a/b/c", "a/..", "a/.", "a b/c", "a/b?", "a_b/c", "a/b%2F"] {
            assert!(!repo_ok(bad), "{bad}");
        }
    }

    #[test]
    fn scope_and_tags_keep_new_fields_and_fall_back_to_legacy_affects() {
        let c = list(&[
            entry("a/host", "h", "1.0.0", r#""scope": "host", "tags": ["time", "weather"],"#),
            entry("a/cli", "c", "1.0.0", r#""scope": "client", "tags": ["camera"],"#),
            entry("a/legacy_vis", "v", "1.0.0", ""),
            entry("a/legacy_gp", "g", "1.0.0", r#""affects": "gameplay","#).replace(r#""affects": "visual", "status": "ok""#, r#""status": "ok""#),
        ]);
        let v = view_for(&c, false, &[], "2.0.1");
        assert!(!v.tags.is_empty() && v.tags.iter().any(|t| t == "time") && v.tags.iter().any(|t| t == "camera"));
        let by_id = |id: &str| v.mods.iter().find(|m| m.id == id).unwrap();
        let h = by_id("h");
        assert_eq!(h.scope, "host");
        assert!(!h.gameplay);
        assert_eq!(h.tags, ["time", "weather"]);
        let cli = by_id("c");
        assert_eq!(cli.scope, "client");
        assert!(!cli.gameplay);
        assert_eq!(cli.tags, ["camera"]);
        let lv = by_id("v");
        assert_eq!(lv.scope, "client");
        assert_eq!(lv.tags, ["visual"]);
        let lg = by_id("g");
        assert_eq!(lg.scope, "all");
        assert!(lg.gameplay);
        assert_eq!(lg.tags, ["gameplay"]);
    }
}
