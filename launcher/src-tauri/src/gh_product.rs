// SPDX-License-Identifier: GPL-3.0-or-later
//! A game whose releases come from a GitHub repository (Zonith, Crest): the pure part. The release list as the API gives it, the rows
//! What's New shows, which release this platform installs (`latest`: the newest stable one with this platform's asset and a digest to
//! check it against), the progress a download reports, and the one folder a release archive unpacks to. No AppHandle and no network:
//! gh_product_job.rs fetches, caches, downloads and unpacks with these.

use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

#[derive(Deserialize, Clone, Debug)]
pub struct GhAsset {
    pub name: String,
    #[serde(default)]
    pub size: u64,
    #[serde(default)]
    pub browser_download_url: String,
    /// "sha256:<hex>", which GitHub lists for assets
    #[serde(default)]
    pub digest: Option<String>,
}

#[derive(Deserialize, Clone, Debug)]
pub struct GhRelease {
    pub tag_name: String,
    #[serde(default)]
    pub name: Option<String>,
    #[serde(default)]
    pub published_at: Option<String>,
    #[serde(default)]
    pub body: Option<String>,
    #[serde(default)]
    pub html_url: String,
    #[serde(default)]
    pub prerelease: bool,
    #[serde(default)]
    pub draft: bool,
    /// GitHub's immutable release: its files and tag can no longer change (the release fork installs no other: zonith.rs verify_origin)
    #[serde(default)]
    pub immutable: bool,
    #[serde(default)]
    pub assets: Vec<GhAsset>,
}

impl GhRelease {
    /// The release's name, else "<product> <tag>".
    pub fn title(&self, product: &str) -> String {
        self.name.clone().filter(|n| !n.trim().is_empty()).unwrap_or_else(|| format!("{product} {}", self.tag_name))
    }
}

/// A release for the What's New page.
#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct ReleaseRow {
    pub tag: String,
    pub name: String,
    pub date: String,
    pub body: String,
    pub url: String,
    pub prerelease: bool,
}

/// The release this platform installs, plus what the download needs (not sent).
#[derive(Serialize, Clone, Debug, PartialEq)]
pub struct Latest {
    pub tag: String,
    pub name: String,
    pub date: String,
    pub url: String,
    /// the asset's file name
    pub asset: String,
    pub size: u64,
    #[serde(skip)]
    pub download_url: String,
    #[serde(skip)]
    pub sha256: String,
    /// the release is immutable on GitHub
    #[serde(skip)]
    pub immutable: bool,
}

/// The API's answer, drafts left out.
pub fn parse_releases(body: &[u8]) -> Result<Vec<GhRelease>, String> {
    let list: Vec<GhRelease> = serde_json::from_slice(body).map_err(|e| e.to_string())?;
    Ok(list.into_iter().filter(|r| !r.draft).collect())
}

/// The releases, newest first: by version (a total order: a tag that is no version sorts after every version, then by tag).
pub fn rows(list: &[GhRelease], product: &str) -> Vec<ReleaseRow> {
    let mut out: Vec<ReleaseRow> = list
        .iter()
        .map(|r| ReleaseRow { tag: r.tag_name.clone(), name: r.title(product), date: r.published_at.clone().unwrap_or_default(), body: r.body.clone().unwrap_or_default(), url: r.html_url.clone(), prerelease: r.prerelease })
        .collect();
    out.sort_by(|a, b| {
        let (x, y) = (crate::releases::Version::parse(&a.tag), crate::releases::Version::parse(&b.tag));
        y.is_some().cmp(&x.is_some()).then_with(|| y.cmp(&x)).then_with(|| a.tag.cmp(&b.tag))
    });
    out
}

/// The lower-case hex of a GitHub "sha256:<hex>" digest; None for any other form.
pub fn parse_digest(d: &str) -> Option<String> {
    let hex = d.trim().strip_prefix("sha256:")?;
    (hex.len() == 64 && hex.bytes().all(|b| b.is_ascii_hexdigit())).then(|| hex.to_ascii_lowercase())
}

/// The newest non-prerelease that `accept`s its tag and has an asset ending in `suffix` with a digest (an asset without one cannot be
/// checked, so it is skipped).
pub fn latest(list: &[GhRelease], suffix: &str, product: &str, accept: impl Fn(&str) -> bool) -> Option<Latest> {
    list.iter()
        .filter(|r| !r.prerelease && crate::releases::Version::parse(&r.tag_name).is_some() && accept(&r.tag_name))
        .filter_map(|r| {
            let a = r.assets.iter().find(|a| a.name.ends_with(suffix) && !a.browser_download_url.is_empty())?;
            let sha256 = parse_digest(a.digest.as_deref()?)?;
            Some(Latest {
                tag: r.tag_name.clone(),
                name: r.title(product),
                date: r.published_at.clone().unwrap_or_default(),
                url: r.html_url.clone(),
                asset: a.name.clone(),
                size: a.size,
                download_url: a.browser_download_url.clone(),
                sha256,
                immutable: r.immutable,
            })
        })
        .max_by(|a, b| crate::releases::Version::parse(&a.tag).cmp(&crate::releases::Version::parse(&b.tag)))
}

/// The tag as a folder name.
pub fn safe_tag(tag: &str) -> String {
    let t: String = tag.chars().filter(|c| c.is_ascii_alphanumeric() || matches!(c, '.' | '-' | '_')).collect();
    if t.is_empty() || t.chars().all(|c| c == '.') { "latest".into() } else { t }
}

/// The one folder an unpacked release archive holds (`Crest-0.2.0/`), or None when it holds anything else beside it.
pub fn single_top(unpacked: &Path) -> Option<PathBuf> {
    let entries: Vec<_> = std::fs::read_dir(unpacked).ok()?.flatten().collect();
    match entries.as_slice() {
        [one] if one.file_type().is_ok_and(|t| t.is_dir()) => Some(one.path()),
        _ => None,
    }
}

/// The `<product>-progress` payload of a download.
#[derive(Serialize, Clone, Debug, Default, PartialEq)]
pub struct Progress {
    /// download | unpack | done | error | cancelled
    pub state: String,
    pub done: Option<u64>,
    pub total: Option<u64>,
    pub pct: Option<f64>,
    pub message: Option<String>,
}

const DOWNLOAD_SHARE: f64 = 90.0;

impl Progress {
    pub fn download(done: u64, total: u64) -> Self {
        let frac = if total > 0 { (done as f64 / total as f64).min(1.0) } else { 0.0 };
        Progress { state: "download".into(), done: Some(done), total: Some(total), pct: Some((DOWNLOAD_SHARE * frac * 10.0).round() / 10.0), message: None }
    }
    pub fn unpack() -> Self {
        Progress { state: "unpack".into(), pct: Some(DOWNLOAD_SHARE), ..Default::default() }
    }
    pub fn end(state: &str, message: Option<String>) -> Self {
        Progress { state: state.into(), pct: (state == "done").then_some(100.0), message, ..Default::default() }
    }
    /// A download or unpack is under way.
    pub fn running(&self) -> bool {
        matches!(self.state.as_str(), "download" | "unpack")
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    const HEX: &str = "9a44d60023efd21255ba43b88ca72480d81330899ace099845df3e72da0917b2";

    #[test]
    fn digests() {
        assert_eq!(parse_digest(&format!("sha256:{HEX}")).as_deref(), Some(HEX));
        assert_eq!(parse_digest(&format!("sha256:{}", HEX.to_uppercase())).as_deref(), Some(HEX));
        assert!(parse_digest("sha512:abcd").is_none());
        assert!(parse_digest("sha256:abc").is_none());
    }

    #[test]
    fn rows_sort_versions_first_in_a_total_order() {
        let body = json!([{"tag_name": "nightly"}, {"tag_name": "v0.1.0"}, {"tag_name": "alpha"}, {"tag_name": "v0.2.0"}]);
        let r = rows(&parse_releases(body.to_string().as_bytes()).unwrap(), "Crest");
        assert_eq!(r.iter().map(|r| r.tag.as_str()).collect::<Vec<_>>(), ["v0.2.0", "v0.1.0", "alpha", "nightly"]);
        assert_eq!(r[0].name, "Crest v0.2.0");
    }

    #[test]
    fn latest_takes_only_accepted_tags() {
        let d = format!("sha256:{HEX}");
        let asset = |n: &str| json!({"name": n, "size": 5, "browser_download_url": format!("https://x/{n}"), "digest": d});
        let body = json!([
            {"tag_name": "v0.1.0", "assets": [asset("Crest-0.1.0-win64.zip")]},
            {"tag_name": "v0.2.0", "assets": [asset("Crest-0.2.0-win64.zip")]},
        ]);
        let l = parse_releases(body.to_string().as_bytes()).unwrap();
        assert_eq!(latest(&l, "-win64.zip", "Crest", |_| true).unwrap().tag, "v0.2.0");
        assert!(latest(&l, "-win64.zip", "Crest", |t| t == "v9").is_none());
        assert_eq!(latest(&l, "-win64.zip", "Crest", |t| t == "v0.1.0").unwrap().asset, "Crest-0.1.0-win64.zip");
    }

    #[test]
    fn one_top_folder() {
        let dir = std::env::temp_dir().join(format!("gh-top-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(dir.join("Crest-0.2.0")).unwrap();
        assert_eq!(single_top(&dir), Some(dir.join("Crest-0.2.0")));
        std::fs::write(dir.join("stray.txt"), b"x").unwrap();
        assert_eq!(single_top(&dir), None);
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn progress_runs_until_it_ends() {
        assert!(Progress::download(1, 2).running() && Progress::unpack().running());
        assert!(!Progress::end("done", None).running());
    }
}
