// SPDX-License-Identifier: GPL-3.0-or-later
//! Background updater for modular external launcher/runtime components distributed via GitHub Releases (currently Modtopia).
//!
//! Each registered `ComponentSpec` checks its repository's `latest` release silently on a background thread at launcher startup, verifies
//! the asset size and SHA-256 digest (`gh_product::parse_digest` + `download::fetch`), unpacks it cleanly into `<app local data>/components/<id>/versions/<tag>/`,
//! and invokes `on_installed` with no prompts and no UI blocking. When offline, any previously installed version is still activated locally
//! during synchronous startup (`init_all`).

use serde::{Deserialize, Serialize};
use std::fs;
use std::path::{Path, PathBuf};
use std::sync::atomic::AtomicBool;
use std::sync::Mutex;
use std::time::Duration;

use crate::gh_product::{self, GhRelease, Latest};

const RELEASE_LIMIT: u64 = 1 << 20;
const VERSIONS_DIR: &str = "versions";
const CURRENT_FILE: &str = "current.json";

/// Description of one auto-updated GitHub release component.
pub struct ComponentSpec {
    pub id: &'static str,
    pub name: &'static str,
    /// The repository whose immutable, attested releases are installed (`verify_origin`); `latest_release_url` is its latest release.
    pub repo: &'static str,
    pub latest_release_url: &'static str,
    /// Asset suffixes tried in priority order (platform binary archive first, optional portable data fallback second).
    pub asset_suffixes: &'static [&'static str],
    /// Runs synchronously at startup for any cached version and in the background immediately after a new version is unpacked.
    pub on_installed: fn(version_dir: &Path, game_dir: &Path, tag: &str) -> Result<(), String>,
}

/// Registered components that auto-update in the background on every launch.
pub const ALL: &[&ComponentSpec] = &[&crate::modtopia_component::SPEC];

#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
pub struct InstalledRecord {
    pub tag: String,
    pub asset: String,
    pub sha256: String,
    /// The repository the download was verified against (`verify_origin`); empty for one this launcher did not verify.
    #[serde(default)]
    pub origin: String,
}

static UPDATE_LOCK: Mutex<()> = Mutex::new(());

pub fn component_root(spec: &ComponentSpec) -> Option<PathBuf> {
    crate::paths::local_data_dir().map(|d| d.join("components").join(spec.id))
}

pub fn read_current(root: &Path) -> Option<InstalledRecord> {
    let rec: InstalledRecord = serde_json::from_str(&fs::read_to_string(root.join(CURRENT_FILE)).ok()?).ok()?;
    (!rec.tag.is_empty() && !rec.sha256.is_empty()).then_some(rec)
}

pub fn write_current(root: &Path, rec: &InstalledRecord) -> Result<(), String> {
    fs::create_dir_all(root).map_err(|e| format!("Cannot create {}: {e}", root.display()))?;
    let json = serde_json::to_string_pretty(rec).map_err(|e| e.to_string())?;
    crate::fsutil::write_atomic(&root.join(CURRENT_FILE), format!("{json}\n").as_bytes())
        .map_err(|_| format!("Cannot write {}", root.join(CURRENT_FILE).display()))
}

pub fn version_dir_for(root: &Path, tag: &str) -> PathBuf {
    root.join(VERSIONS_DIR).join(gh_product::safe_tag(tag))
}

/// The installed version, only when it was verified against a registered component's repository: one another launcher downloaded
/// into the same folder (upstream's, from upstream's releases) is never activated.
pub fn active_version_dir(root: &Path) -> Option<(PathBuf, InstalledRecord)> {
    let rec = read_current(root)?;
    if !ALL.iter().any(|s| !rec.origin.is_empty() && s.repo.eq_ignore_ascii_case(&rec.origin)) {
        eprintln!("components.active_version_dir.unverified tag={} origin={:?}", rec.tag, rec.origin);
        return None;
    }
    let dir = version_dir_for(root, &rec.tag);
    dir.is_dir().then_some((dir, rec))
}

/// Parses a single `/releases/latest` JSON payload; refuses drafts and prereleases.
pub fn parse_latest_release(body: &[u8]) -> Result<GhRelease, String> {
    let r: GhRelease = serde_json::from_slice(body).map_err(|e| e.to_string())?;
    if r.draft || r.prerelease {
        return Err("Latest release payload is draft or prerelease".into());
    }
    Ok(r)
}

/// Selects the highest-priority asset matching `suffixes` with a non-empty URL, positive size, and valid `sha256:` digest.
pub fn pick_asset(release: &GhRelease, suffixes: &[&str], product: &str) -> Option<Latest> {
    for suffix in suffixes {
        if let Some(found) = release.assets.iter().find_map(|a| {
            if !a.name.ends_with(suffix) || a.browser_download_url.is_empty() || a.size == 0 {
                return None;
            }
            let sha256 = gh_product::parse_digest(a.digest.as_deref()?)?;
            Some(Latest {
                tag: release.tag_name.clone(),
                name: release.title(product),
                date: release.published_at.clone().unwrap_or_default(),
                url: release.html_url.clone(),
                asset: a.name.clone(),
                size: a.size,
                download_url: a.browser_download_url.clone(),
                sha256,
                immutable: release.immutable,
            })
        }) {
            return Some(found);
        }
    }
    None
}

pub fn prune_old_versions(root: &Path, keep_tag: &str) {
    let keep = gh_product::safe_tag(keep_tag);
    let versions = root.join(VERSIONS_DIR);
    let Ok(entries) = fs::read_dir(&versions) else { return };
    for entry in entries.flatten() {
        let p = entry.path();
        if p.file_name().and_then(|n| n.to_str()) == Some(keep.as_str()) {
            continue;
        }
        // Best-effort cleanup: on Windows another running game process may hold an older DLL mapped.
        let _ = fs::remove_dir_all(p);
    }
}

fn fetch_latest(url: &str, app_version: &str) -> Result<GhRelease, String> {
    use std::io::Read;
    let agent = ureq::AgentBuilder::new()
        .timeout(Duration::from_secs(15))
        .user_agent(&crate::releases::user_agent(app_version))
        .build();
    let resp = agent
        .get(url)
        .set("Accept", "application/vnd.github+json")
        .call()
        .map_err(|e| format!("release check failed: {e}"))?;
    let mut body = Vec::new();
    resp.into_reader()
        .take(RELEASE_LIMIT)
        .read_to_end(&mut body)
        .map_err(|e| format!("reading release JSON failed: {e}"))?;
    parse_latest_release(&body)
}

/// Downloads, checks SHA-256, unpacks, and activates `release` if it differs from `current.json`. Returns `Ok(true)` when a new download
/// occurred, `Ok(false)` when already at the latest tag and digest (or no matching verified asset exists).
pub fn install_if_newer(spec: &ComponentSpec, root: &Path, game_dir: &Path, release: &GhRelease) -> Result<bool, String> {
    let Some(picked) = pick_asset(release, spec.asset_suffixes, spec.name) else {
        return Ok(false);
    };
    let dest = version_dir_for(root, &picked.tag);
    if let Some(cur) = read_current(root) {
        if cur.tag == picked.tag && cur.sha256 == picked.sha256 && cur.asset == picked.asset && cur.origin == spec.repo && dest.is_dir() {
            prune_old_versions(root, &cur.tag);
            return Ok(false);
        }
    }

    let safe = gh_product::safe_tag(&picked.tag);
    let staging = root.join("staging").join(&safe);
    let _ = fs::remove_dir_all(&staging);
    fs::create_dir_all(&staging).map_err(|e| format!("Cannot create {}: {e}", staging.display()))?;

    let result = (|| -> Result<(), String> {
        let agent = crate::download::agent(true);
        verify_origin(spec, &picked, |sum| crate::attest::verify_release(&agent, spec.repo, &picked.tag, &picked.asset, sum))?;
        let cancel = AtomicBool::new(false);
        let pinned = crate::download::Pinned {
            file: &picked.asset,
            url: &picked.download_url,
            size: picked.size,
            sha256: &picked.sha256,
        };
        let fetched = crate::download::fetch(&crate::download::agent(true), &pinned, &staging, &cancel, &mut |_| {})?;
        if !fetched {
            return Err("download cancelled".into());
        }
        crate::update::extract(&staging, &picked.asset, "unpacked", &cancel)?;
        let top = gh_product::single_top(&staging.join("unpacked"))
            .ok_or_else(|| format!("{} {} archive did not unpack to a single folder", spec.name, picked.tag))?;

        let _ = fs::remove_dir_all(&dest);
        if let Some(parent) = dest.parent() {
            fs::create_dir_all(parent).map_err(|e| format!("Cannot create {}: {e}", parent.display()))?;
        }
        fs::rename(&top, &dest).map_err(|e| format!("Cannot stage {} to {}: {e}", spec.name, dest.display()))?;
        (spec.on_installed)(&dest, game_dir, &picked.tag)?;
        write_current(
            root,
            &InstalledRecord {
                tag: picked.tag.clone(),
                asset: picked.asset.clone(),
                sha256: picked.sha256.clone(),
                origin: spec.repo.to_string(),
            },
        )?;
        Ok(())
    })();

    let _ = fs::remove_dir_all(&staging);
    result?;
    prune_old_versions(root, &picked.tag);
    Ok(true)
}

/// The proof, before anything is downloaded, that `l` (checksum `l.sha256`) is `spec.repo`'s own: the release is immutable and
/// `attested` (attest.rs `verify_release` for `spec.repo`) accepts its build attestation.
pub fn verify_origin(spec: &ComponentSpec, l: &Latest, attested: impl FnOnce(&str) -> Result<(), String>) -> Result<(), String> {
    if !l.immutable {
        eprintln!("components.verify_origin.not_immutable id={} tag={}", spec.id, l.tag);
        return Err(format!("{} {} is not locked (immutable) on GitHub, so it was not installed", spec.name, l.tag));
    }
    if let Err(e) = attested(&l.sha256) {
        eprintln!("components.verify_origin.not_attested id={} tag={} asset={} reason={}", spec.id, l.tag, l.asset, e);
        return Err(format!("{} {} could not be proven to be built by {}'s release workflow: {e}", spec.name, l.tag, spec.repo));
    }
    eprintln!("components.verify_origin.ok id={} tag={} asset={}", spec.id, l.tag, l.asset);
    Ok(())
}

/// Synchronously activates already-downloaded component versions at launcher startup (works offline).
pub fn init_all(game_dir: &Path) {
    for spec in ALL {
        let Some(root) = component_root(spec) else { continue };
        let Some((dir, rec)) = active_version_dir(&root) else { continue };
        if let Err(e) = (spec.on_installed)(&dir, game_dir, &rec.tag) {
            eprintln!("component {} ({}) activation failed: {e}", spec.id, rec.tag);
        }
        prune_old_versions(&root, &rec.tag);
    }
}

/// Spawns one silent background thread to update every registered component to its latest GitHub Release.
pub fn update_all_async(app_version: String, game_dir: PathBuf) {
    std::thread::spawn(move || {
        let _guard = UPDATE_LOCK.lock().unwrap_or_else(|e| e.into_inner());
        for spec in ALL {
            let Some(root) = component_root(spec) else { continue };
            match fetch_latest(spec.latest_release_url, &app_version) {
                Ok(release) => match install_if_newer(spec, &root, &game_dir, &release) {
                    Ok(true) => eprintln!("component {}: updated in background to {}", spec.id, release.tag_name),
                    Ok(false) => {}
                    Err(e) => eprintln!("component {}: background update to {} failed: {e}", spec.id, release.tag_name),
                },
                Err(e) => eprintln!("component {}: {e}", spec.id),
            }
        }
    });
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    const HEX_A: &str = "1111111111111111111111111111111111111111111111111111111111111111";
    const HEX_B: &str = "2222222222222222222222222222222222222222222222222222222222222222";

    fn temp_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("recompia-comp-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn picks_platform_asset_before_data_fallback_and_requires_digest() {
        let body = json!({
            "tag_name": "v0.13.0",
            "html_url": "https://github.com/Dittobyte/modtopia/releases/tag/v0.13.0",
            "assets": [
                {"name": "modtopia-data.zip", "size": 100, "browser_download_url": "https://example/data.zip", "digest": format!("sha256:{HEX_A}")},
                {"name": "modtopia-windows-x64.zip", "size": 200, "browser_download_url": "https://example/win.zip", "digest": format!("sha256:{HEX_B}")}
            ]
        });
        let rel = parse_latest_release(body.to_string().as_bytes()).unwrap();
        let chosen = pick_asset(&rel, &["-windows-x64.zip", "-data.zip"], "Modtopia").unwrap();
        assert_eq!(chosen.asset, "modtopia-windows-x64.zip");
        assert_eq!(chosen.sha256, HEX_B);

        let fallback = pick_asset(&rel, &["-linux-x64.tar.gz", "-data.zip"], "Modtopia").unwrap();
        assert_eq!(fallback.asset, "modtopia-data.zip");

        let no_digest = json!({
            "tag_name": "v0.13.0",
            "assets": [{"name": "modtopia-data.zip", "size": 100, "browser_download_url": "https://example/data.zip"}]
        });
        let rel2 = parse_latest_release(no_digest.to_string().as_bytes()).unwrap();
        assert!(pick_asset(&rel2, &["-data.zip"], "Modtopia").is_none());
    }

    #[test]
    fn rejects_draft_or_prerelease_payloads() {
        assert!(parse_latest_release(json!({"tag_name": "v1.0.0", "draft": true, "assets": []}).to_string().as_bytes()).is_err());
        assert!(parse_latest_release(json!({"tag_name": "v1.0.0-rc1", "prerelease": true, "assets": []}).to_string().as_bytes()).is_err());
    }

    #[test]
    fn current_roundtrip_and_version_pruning() {
        let root = temp_dir("prune");
        fs::create_dir_all(version_dir_for(&root, "v0.12.0")).unwrap();
        fs::create_dir_all(version_dir_for(&root, "v0.13.0")).unwrap();
        write_current(
            &root,
            &InstalledRecord {
                tag: "v0.13.0".into(),
                asset: "modtopia-data.zip".into(),
                sha256: HEX_A.into(),
                origin: crate::modtopia_component::REPO.into(),
            },
        )
        .unwrap();
        let (active, rec) = active_version_dir(&root).unwrap();
        assert_eq!(rec.tag, "v0.13.0");
        assert_eq!(active, version_dir_for(&root, "v0.13.0"));
        prune_old_versions(&root, "v0.13.0");
        assert!(!version_dir_for(&root, "v0.12.0").exists());
        assert!(version_dir_for(&root, "v0.13.0").is_dir());
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn a_download_not_verified_against_the_mirror_is_never_activated() {
        let root = temp_dir("origin");
        fs::create_dir_all(version_dir_for(&root, "v0.13.0")).unwrap();
        let rec = |origin: &str| InstalledRecord { tag: "v0.13.0".into(), asset: "modtopia-data.zip".into(), sha256: HEX_A.into(), origin: origin.into() };
        // what upstream's launcher writes: no origin
        fs::write(root.join(CURRENT_FILE), json!({"tag": "v0.13.0", "asset": "modtopia-data.zip", "sha256": HEX_A}).to_string()).unwrap();
        assert!(active_version_dir(&root).is_none(), "a record without an origin");
        write_current(&root, &rec("Dittobyte/modtopia")).unwrap();
        assert!(active_version_dir(&root).is_none(), "a record verified against another repository");
        write_current(&root, &rec(&crate::modtopia_component::REPO.to_uppercase())).unwrap();
        assert!(active_version_dir(&root).is_some(), "the mirror, whatever its case");
        let _ = fs::remove_dir_all(root);
    }

    #[test]
    fn only_an_immutable_attested_release_is_downloaded() {
        let spec = &crate::modtopia_component::SPEC;
        assert_eq!(spec.latest_release_url, format!("https://api.github.com/repos/{}/releases/latest", spec.repo));
        let body = |immutable: bool| {
            json!({"tag_name": "v0.13.0", "immutable": immutable, "assets": [
                {"name": "modtopia-data.zip", "size": 100, "browser_download_url": "https://example/data.zip", "digest": format!("sha256:{HEX_A}")}]})
        };
        let open = pick_asset(&parse_latest_release(body(false).to_string().as_bytes()).unwrap(), &["-data.zip"], "Modtopia").unwrap();
        let asked = std::cell::Cell::new(false);
        let e = verify_origin(spec, &open, |_| {
            asked.set(true);
            Ok(())
        })
        .unwrap_err();
        assert!(e.contains("not locked") && !asked.get(), "refused before the attestation is looked up: {e}");

        let locked = pick_asset(&parse_latest_release(body(true).to_string().as_bytes()).unwrap(), &["-data.zip"], "Modtopia").unwrap();
        let e = verify_origin(spec, &locked, |_| Err("no build attestation".into())).unwrap_err();
        assert!(e.contains("no build attestation") && e.contains(spec.repo), "{e}");
        assert_eq!(verify_origin(spec, &locked, |s| if s == HEX_A { Ok(()) } else { Err(s.into()) }), Ok(()));

        // install_if_newer stops at the check: nothing is downloaded or recorded
        let root = temp_dir("refused");
        let rel = parse_latest_release(body(false).to_string().as_bytes()).unwrap();
        let e = install_if_newer(spec, &root, &root.join("game"), &rel).unwrap_err();
        assert!(e.contains("not locked"), "{e}");
        assert!(read_current(&root).is_none() && !version_dir_for(&root, "v0.13.0").exists());
        let _ = fs::remove_dir_all(root);
    }
}
