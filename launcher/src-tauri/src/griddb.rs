// SPDX-License-Identifier: GPL-3.0-or-later
//! Hero pictures from SteamGridDB, the pure part and the cache. The launcher carries no game art: a game's picture (games.js `LOOKS`,
//! or one the player picked) is a SteamGridDB CDN address, downloaded once into `<local data>/griddb/` (its 380 x 178 preview into
//! `griddb/thumb/`) and served to the window by the `griddb-data` protocol. Only `https://cdn2.steamgriddb.com/hero/` and `/hero_thumb/`
//! `<32 hex>.<png|jpg|webp>` are ever fetched, with no redirects and a size cap, so a page can never make the launcher fetch or serve
//! anything else. Listing a game's heroes is griddb_api.rs; the commands are griddb_cmds.rs.

use std::io::Read;
use std::path::{Path, PathBuf};

/// The protocol the window loads a cached picture through (http://griddb-data.localhost/ on Windows, griddb-data://localhost/ elsewhere).
pub const PROTOCOL: &str = "griddb-data";
const CDN_HERO: &str = "https://cdn2.steamgriddb.com/hero/";
const CDN_THUMB: &str = "https://cdn2.steamgriddb.com/hero_thumb/";
const THUMBS: &str = "thumb";
/// A hero is a 1920 x 620 or 3840 x 1240 picture; the largest PNGs on SteamGridDB stay well under this.
const MAX_PICTURE: u64 = 24_000_000;

/// The cache's file name of a picture: `<32 hex>.<png|jpg|webp>`, the CDN's own name. None for anything else.
pub fn file_name(name: &str) -> Option<&str> {
    let (stem, ext) = name.split_once('.')?;
    let hex = stem.len() == 32 && stem.bytes().all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b));
    (hex && matches!(ext, "png" | "jpg" | "webp")).then_some(name)
}

/// The file name of a hero's CDN address, when the address is exactly one the launcher fetches.
pub fn hero_file(url: &str) -> Option<&str> {
    url.strip_prefix(CDN_HERO).and_then(file_name)
}

/// The file name of a hero preview's CDN address, when the address is exactly one the launcher fetches.
pub fn thumb_file(url: &str) -> Option<&str> {
    url.strip_prefix(CDN_THUMB).and_then(file_name)
}

/// `<local data>/griddb`.
fn cache_dir() -> Result<PathBuf, String> {
    Ok(crate::paths::local_data_dir().ok_or("The launcher's data folder is not known.")?.join("griddb"))
}

/// The hero at `url` in the cache, downloaded first when it is not there yet. Returns its path for the protocol: its file name.
pub fn fetch(url: &str) -> Result<String, String> {
    let name = hero_file(url).ok_or("That is not a SteamGridDB hero picture.")?;
    keep(url, &cache_dir()?, name).map(|()| name.to_owned())
}

/// The preview of a hero at `url` in the cache, downloaded first when it is not there yet. Returns its path for the protocol:
/// `thumb/<file name>`.
pub fn fetch_thumb(url: &str) -> Result<String, String> {
    let name = thumb_file(url).ok_or("That is not a SteamGridDB hero preview.")?;
    keep(url, &cache_dir()?.join(THUMBS), name).map(|()| format!("{THUMBS}/{name}"))
}

/// `url`'s picture as `dir/name`, downloaded when it is not there yet.
fn keep(url: &str, dir: &Path, name: &str) -> Result<(), String> {
    let path = dir.join(name);
    if path.is_file() {
        return Ok(());
    }
    std::fs::create_dir_all(dir).map_err(|e| format!("cannot create {}: {e}", dir.display()))?;
    let resp = crate::download::agent(false).get(url).call().map_err(|e| format!("SteamGridDB did not send the picture: {e}"))?;
    // with redirects off, a 3xx comes back as an answer: only the picture itself is kept
    if resp.status() != 200 {
        return Err(format!("SteamGridDB answered {} instead of the picture.", resp.status()));
    }
    let mut bytes = Vec::new();
    resp.into_reader().take(MAX_PICTURE + 1).read_to_end(&mut bytes).map_err(|e| format!("The picture did not arrive whole: {e}"))?;
    if bytes.len() as u64 > MAX_PICTURE {
        return Err("The picture is larger than a hero picture can be.".into());
    }
    // a kept file is never fetched again, so a page or an empty answer must never be kept under a picture's name
    if !is_picture(&bytes) {
        return Err("SteamGridDB sent something that is not a picture.".into());
    }
    write(&path, &bytes)
}

/// Whether `bytes` start as a PNG, JPEG or WebP file.
fn is_picture(bytes: &[u8]) -> bool {
    bytes.starts_with(b"\x89PNG\r\n\x1a\n") || bytes.starts_with(&[0xFF, 0xD8, 0xFF]) || (bytes.len() >= 12 && &bytes[..4] == b"RIFF" && &bytes[8..12] == b"WEBP")
}

fn write(path: &Path, bytes: &[u8]) -> Result<(), String> {
    crate::fsutil::write_atomic(path, bytes).map_err(|e| match e {
        crate::fsutil::AtomicFail::Write { tmp, error } => format!("cannot write {}: {error}", tmp.display()),
        crate::fsutil::AtomicFail::Replace { error } => format!("cannot save {}: {error}", path.display()),
    })
}

/// What the protocol serves: `<file name>` (a hero) or `thumb/<file name>` (a preview), nothing else.
fn served(path: &str) -> Option<&str> {
    let p = path.trim_start_matches('/');
    file_name(p.strip_prefix("thumb/").unwrap_or(p))
}

/// The `griddb-data` protocol: one cached picture or preview, nothing else.
pub fn respond(request: &tauri::http::Request<Vec<u8>>) -> tauri::http::Response<Vec<u8>> {
    let path = crate::local_files::percent_decode(request.uri().path());
    match (served(&path), cache_dir()) {
        (Some(_), Ok(dir)) => crate::local_files::respond(&dir, request),
        _ => tauri::http::Response::builder().status(404).body(Vec::new()).unwrap_or_else(|_| tauri::http::Response::new(Vec::new())),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fetches_only_cdn_hero_pictures() {
        let ok = "https://cdn2.steamgriddb.com/hero/2ae92c49c7bf7541caa804e8c47b28a8.png";
        assert_eq!(hero_file(ok), Some("2ae92c49c7bf7541caa804e8c47b28a8.png"));
        for bad in [
            "http://cdn2.steamgriddb.com/hero/2ae92c49c7bf7541caa804e8c47b28a8.png",
            "https://cdn2.steamgriddb.com/grid/2ae92c49c7bf7541caa804e8c47b28a8.png",
            "https://cdn2.steamgriddb.com/hero/2ae92c49c7bf7541caa804e8c47b28a8.gif",
            "https://cdn2.steamgriddb.com/hero/../2ae92c49c7bf7541caa804e8c47b28a8.png",
            "https://cdn2.steamgriddb.com/hero/2AE92C49C7BF7541CAA804E8C47B28A8.png",
            "https://cdn2.steamgriddb.com/hero/2ae92c49c7bf7541caa804e8c47b28a8.png?x=1",
            "https://evil.example/hero/2ae92c49c7bf7541caa804e8c47b28a8.png",
        ] {
            assert_eq!(hero_file(bad), None, "{bad}");
        }
        assert_eq!(file_name("../x.png"), None);
        assert_eq!(thumb_file("https://cdn2.steamgriddb.com/hero_thumb/2ae92c49c7bf7541caa804e8c47b28a8.jpg"), Some("2ae92c49c7bf7541caa804e8c47b28a8.jpg"));
        assert_eq!(thumb_file(ok), None);
    }

    #[test]
    fn serves_only_cached_pictures() {
        assert!(served("/2ae92c49c7bf7541caa804e8c47b28a8.png").is_some());
        assert!(served("/thumb/2ae92c49c7bf7541caa804e8c47b28a8.jpg").is_some());
        for bad in ["/thumb/../key", "/../griddb-key", "/thumb/thumb/2ae92c49c7bf7541caa804e8c47b28a8.jpg", "/x/2ae92c49c7bf7541caa804e8c47b28a8.jpg"] {
            assert!(served(bad).is_none(), "{bad}");
        }
    }

    #[test]
    fn keeps_only_pictures() {
        assert!(is_picture(b"\x89PNG\r\n\x1a\n...."));
        assert!(is_picture(&[0xFF, 0xD8, 0xFF, 0xE0]));
        assert!(is_picture(b"RIFF\x10\0\0\0WEBPVP8 "));
        for bad in [&b""[..], b"<!DOCTYPE html>", b"RIFF\x10\0\0\0WAVE", b"\x89PN"] {
            assert!(!is_picture(bad));
        }
    }
}
