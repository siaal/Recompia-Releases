// SPDX-License-Identifier: GPL-3.0-or-later
//! The SteamGridDB API: the player's own key and a game's list of heroes, for the background picker. A key belongs to one SteamGridDB
//! account (its terms allow personal use only), so the launcher ships none: the player adds theirs. It is kept in
//! `<local data>/griddb-key`, never handed to the page, and sent only as the Authorization header to www.steamgriddb.com.

use serde::Serialize;

const API: &str = "https://www.steamgriddb.com/api/v2";

fn key_path() -> Result<std::path::PathBuf, String> {
    Ok(crate::paths::local_data_dir().ok_or("The launcher's data folder is not known.")?.join("griddb-key"))
}

/// A key as SteamGridDB hands them out: letters and digits only.
fn key_ok(key: &str) -> bool {
    (16..=64).contains(&key.len()) && key.bytes().all(|b| b.is_ascii_alphanumeric())
}

fn key() -> Option<String> {
    let k = std::fs::read_to_string(key_path().ok()?).ok()?.trim().to_owned();
    key_ok(&k).then_some(k)
}

pub fn has_key() -> bool {
    key().is_some()
}

/// Saves the player's key; empty removes it.
pub fn set_key(key: &str) -> Result<(), String> {
    let path = key_path()?;
    let key = key.trim();
    if key.is_empty() {
        return match std::fs::remove_file(&path) {
            Err(e) if e.kind() != std::io::ErrorKind::NotFound => Err(format!("cannot remove {}: {e}", path.display())),
            _ => Ok(()),
        };
    }
    if !key_ok(key) {
        return Err("That is not a SteamGridDB API key: it has only letters and digits.".into());
    }
    crate::fsutil::write_atomic(&path, key.as_bytes()).map_err(|_| format!("cannot save {}", path.display()))
}

/// One hero of the list: its CDN address, its preview's, and who made it.
#[derive(Serialize, Debug, PartialEq)]
pub struct Hero {
    pub url: String,
    pub thumb: String,
    pub artist: String,
}

#[derive(Serialize, Debug)]
pub struct Heroes {
    pub heroes: Vec<Hero>,
    /// another page follows
    pub more: bool,
}

/// The heroes of an API answer the launcher can fetch (griddb.rs); anything else in it is left out.
fn parse(body: &[u8]) -> Result<Heroes, String> {
    let v: serde_json::Value = serde_json::from_slice(body).map_err(|e| format!("SteamGridDB's answer cannot be read: {e}"))?;
    let data = v["data"].as_array().cloned().unwrap_or_default();
    let heroes: Vec<Hero> = data
        .iter()
        .filter_map(|h| {
            let (url, thumb) = (h["url"].as_str()?, h["thumb"].as_str()?);
            (crate::griddb::hero_file(url).is_some() && crate::griddb::thumb_file(thumb).is_some()).then(|| Hero {
                url: url.into(),
                thumb: thumb.into(),
                artist: h["author"]["name"].as_str().unwrap_or("").chars().take(60).collect(),
            })
        })
        .collect();
    let (page, limit, total) = (v["page"].as_u64().unwrap_or(0), v["limit"].as_u64().unwrap_or(0), v["total"].as_u64().unwrap_or(0));
    Ok(Heroes { more: limit > 0 && (page + 1) * limit < total, heroes })
}

/// Page `page` (from 0) of game `game`'s still, safe banner heroes.
pub fn heroes(game: u64, page: u32) -> Result<Heroes, String> {
    let key = key().ok_or("Add your SteamGridDB API key first.")?;
    let url = format!("{API}/heroes/game/{game}?dimensions=1920x620,3840x1240&types=static&nsfw=false&humor=false&epilepsy=false&page={page}");
    let resp = crate::download::agent(false).get(&url).set("Authorization", &format!("Bearer {key}")).call().map_err(|e| match e {
        ureq::Error::Status(401, _) => "SteamGridDB did not accept your API key.".to_owned(),
        e => format!("SteamGridDB did not answer: {e}"),
    })?;
    let mut body = Vec::new();
    std::io::Read::read_to_end(&mut std::io::Read::take(resp.into_reader(), 4_000_000), &mut body).map_err(|e| e.to_string())?;
    parse(&body)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn keys_are_letters_and_digits() {
        assert!(key_ok("0123456789abcdef0123456789abcdef"));
        for bad in ["short", "0123456789abcdef0123456789abcde\n", "0123456789abcdef 0123456789abcdef"] {
            assert!(!key_ok(bad), "{bad}");
        }
    }

    #[test]
    fn keeps_only_heroes_it_can_fetch() {
        let body = br#"{"success":true,"page":0,"total":3,"limit":2,"data":[
            {"url":"https://cdn2.steamgriddb.com/hero/2ae92c49c7bf7541caa804e8c47b28a8.png","thumb":"https://cdn2.steamgriddb.com/hero_thumb/2ae92c49c7bf7541caa804e8c47b28a8.jpg","author":{"name":"Graywolf The 45th"}},
            {"url":"https://evil.example/x.png","thumb":"https://cdn2.steamgriddb.com/hero_thumb/2ae92c49c7bf7541caa804e8c47b28a8.jpg","author":{"name":"x"}}]}"#;
        let h = parse(body).unwrap();
        assert_eq!(h.heroes.len(), 1);
        assert_eq!(h.heroes[0].artist, "Graywolf The 45th");
        assert!(h.more);
    }
}
