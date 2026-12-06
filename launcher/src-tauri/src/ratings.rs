// SPDX-License-Identifier: GPL-3.0-or-later
//! Thumbs up and down for the community hub's mods, in the launcher only. There are no accounts: a rating is one issue opened on the
//! hub's repository (`ISSUES_URL`, through the build's token, ratings_token.rs) whose body is one JSON object (`vote_body`): this PC's
//! random id (machine_id.rs), the mod's ratings key, the vote (1, -1, or 0 to take it back) and the launcher's version. The hub's
//! Action keeps one vote per id and mod (a new one replaces the old) and writes the counts to `SUMMARY_URL`, which the launcher reads
//! like the mod list: one session copy, the last good one kept for offline. So a vote shows in the counts within a few minutes, not at
//! once; the player's own votes are kept in launcher.json (config.rs `mod_votes`) for the buttons.
//!
//! Rules kept here: only a mod of the list (mods_catalog.rs, after the hidden ones are dropped) is rated, a vote is -1, 0 or 1, and one
//! mod is sent at most once every `THROTTLE` (the hub takes the last one anyway). The token goes in the Authorization header and nowhere
//! else; nothing here logs it.

use serde::Serialize;
use std::collections::{BTreeMap, HashMap};
use std::io::Read;
use std::path::Path;
use std::sync::Mutex;
use std::time::{Duration, Instant};

use crate::download;

pub const ISSUES_URL: &str = "https://api.github.com/repos/Dittobyte/modtopia/issues";
pub const SUMMARY_URL: &str = "https://raw.githubusercontent.com/Dittobyte/modtopia/main/hub/ratings.json";
const SUMMARY_SCHEMA: u64 = 1;
const SUMMARY_LIMIT: u64 = 4 << 20;
pub const THROTTLE: Duration = Duration::from_secs(10);

/// One mod's counts.
#[derive(Serialize, Clone, Copy, Debug, Default, PartialEq)]
pub struct Counts {
    pub up: u64,
    pub down: u64,
}

/// Reads the hub's ratings summary: `{"schema": 1, "generated": "...", "mods": {"<key>": {"up": n, "down": n}}}`. A mod whose counts do
/// not read is left out.
pub fn parse_summary(body: &[u8]) -> Result<HashMap<String, Counts>, String> {
    let v: serde_json::Value = serde_json::from_slice(body).map_err(|e| format!("The ratings cannot be read: {e}"))?;
    if v.get("schema").and_then(|s| s.as_u64()) != Some(SUMMARY_SCHEMA) {
        return Err("The ratings are in a format this launcher does not read.".into());
    }
    let mods = v.get("mods").and_then(|m| m.as_object()).ok_or("The ratings have no mods.")?;
    Ok(mods
        .iter()
        .filter_map(|(k, c)| Some((k.clone(), Counts { up: c.get("up")?.as_u64()?, down: c.get("down")?.as_u64()? })))
        .collect())
}

/// This session's counts (and whether they are the kept copy), and when each mod was last rated from here.
#[derive(Default)]
pub struct RatingsStore {
    summary: Mutex<Option<(HashMap<String, Counts>, bool)>>,
    sent: Mutex<HashMap<String, Instant>>,
}

/// The counts: this session's copy unless `refresh`, else one GET, else the kept file `cache`. Nothing at all gives no counts (the
/// cards show none), never an error: ratings are an extra on the page.
pub fn load_summary(store: &RatingsStore, cache: &Path, refresh: bool) -> Option<(HashMap<String, Counts>, bool)> {
    let mut mem = store.summary.lock().unwrap_or_else(|e| e.into_inner());
    if let (Some(s), false) = (mem.as_ref(), refresh) {
        return Some(s.clone());
    }
    let fetched = fetch_summary().and_then(|body| parse_summary(&body).map(|s| (body, s)));
    let got = match fetched {
        Ok((body, s)) => {
            if let Err(e) = crate::settings::write_atomic(cache, &String::from_utf8_lossy(&body)) {
                eprintln!("ratings not kept: {e}");
            }
            Some((s, false))
        }
        Err(e) => {
            eprintln!("ratings: {e}");
            let kept = std::fs::read(cache).ok().and_then(|b| parse_summary(&b).ok());
            kept.or_else(|| mem.take().map(|(s, _)| s)).map(|s| (s, true))
        }
    };
    if got.is_some() {
        *mem = got.clone();
    }
    got
}

fn fetch_summary() -> Result<Vec<u8>, String> {
    let resp = download::agent(false).get(SUMMARY_URL).call().map_err(|e| e.to_string())?;
    let mut body = Vec::new();
    resp.into_reader().take(SUMMARY_LIMIT).read_to_end(&mut body).map_err(|e| e.to_string())?;
    Ok(body)
}

/// The issue body the hub's Action reads, in this order.
#[derive(Serialize)]
struct Vote<'a> {
    v: u32,
    uuid: &'a str,
    #[serde(rename = "mod")]
    key: &'a str,
    vote: i8,
    launcher: &'a str,
}

/// `{"v":1,"uuid":"<uuid>","mod":"<key>","vote":<vote>,"launcher":"<version>"}`, exactly.
pub fn vote_body(uuid: &str, key: &str, vote: i8, launcher: &str) -> String {
    serde_json::to_string(&Vote { v: 1, uuid, key, vote, launcher }).unwrap_or_default()
}

/// The request to open the issue: title `rating`, label `rating`, the vote as its body.
pub fn issue_request(body: &str) -> String {
    serde_json::json!({ "title": "rating", "labels": ["rating"], "body": body }).to_string()
}

impl RatingsStore {
    /// Whether `key` may be sent now (at most once every THROTTLE); a yes counts as the send.
    fn claim(&self, key: &str, now: Instant) -> bool {
        let mut sent = self.sent.lock().unwrap_or_else(|e| e.into_inner());
        if sent.get(key).is_some_and(|at| now.duration_since(*at) < THROTTLE) {
            return false;
        }
        sent.insert(key.to_string(), now);
        true
    }
}

/// Checks a vote before anything is sent: a vote the hub takes, for a mod of the list, not too soon after the last one for it.
pub fn check(store: &RatingsStore, listed: bool, key: &str, vote: i8, now: Instant) -> Result<(), String> {
    if !(-1..=1).contains(&vote) {
        return Err("A rating is up, down or taken back.".into());
    }
    if !listed {
        return Err("Only mods in the mod list can be rated.".into());
    }
    if !store.claim(key, now) {
        return Err("Wait a few seconds before rating this mod again.".into());
    }
    Ok(())
}

/// Opens the rating issue. The token is only the Authorization header; an error names the answer, never the request.
pub fn send(token: &str, body: &str) -> Result<(), String> {
    eprintln!("ratings: sending {body}");
    let answer = download::agent(false)
        .post(ISSUES_URL)
        .set("Authorization", &format!("Bearer {token}"))
        .set("Accept", "application/vnd.github+json")
        .set("X-GitHub-Api-Version", "2022-11-28")
        .set("Content-Type", "application/json")
        .send_string(&issue_request(body));
    match answer {
        Ok(_) => Ok(()),
        Err(ureq::Error::Status(code, _)) => {
            eprintln!("ratings: GitHub answered {code}");
            Err(format!("The rating could not be sent: GitHub answered {code}."))
        }
        Err(e) => {
            eprintln!("ratings: {}", e.kind());
            Err("The rating could not be sent. Check the internet connection and try again.".into())
        }
    }
}

/// The player's own votes after one more: 0 takes it back.
pub fn remember(votes: &mut BTreeMap<String, i8>, key: &str, vote: i8) {
    if vote == 0 {
        votes.remove(key);
    } else {
        votes.insert(key.to_string(), vote);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_vote_body_is_exactly_the_hubs_json() {
        let uuid = "123e4567-e89b-42d3-a456-426614174000";
        assert_eq!(vote_body(uuid, "someone__auto-run", 1, "0.9.0"), r#"{"v":1,"uuid":"123e4567-e89b-42d3-a456-426614174000","mod":"someone__auto-run","vote":1,"launcher":"0.9.0"}"#);
        assert_eq!(vote_body(uuid, "k", -1, "1.0.0"), r#"{"v":1,"uuid":"123e4567-e89b-42d3-a456-426614174000","mod":"k","vote":-1,"launcher":"1.0.0"}"#);
        assert!(vote_body(uuid, "k", 0, "1").contains(r#""vote":0"#));
        let req: serde_json::Value = serde_json::from_str(&issue_request(&vote_body(uuid, "k", 1, "1"))).unwrap();
        assert_eq!(req["title"], "rating");
        assert_eq!(req["labels"], serde_json::json!(["rating"]));
        assert_eq!(req["body"].as_str().unwrap(), vote_body(uuid, "k", 1, "1"), "the body is the vote as a string");
    }

    #[test]
    fn reads_the_summary_and_skips_what_does_not_read() {
        let s = parse_summary(br#"{"schema": 1, "generated": "2026-12-04T20:00:00Z", "mods": {"a__b": {"up": 3, "down": 1}, "c__d": {"up": "x"}, "e__f": {"up": 0, "down": 0}}}"#).unwrap();
        assert_eq!(s.len(), 2);
        assert_eq!(s["a__b"], Counts { up: 3, down: 1 });
        assert!(parse_summary(br#"{"schema": 2, "mods": {}}"#).is_err() && parse_summary(b"nope").is_err() && parse_summary(br#"{"schema": 1}"#).is_err());
    }

    #[test]
    fn only_listed_mods_with_a_real_vote_and_one_send_every_ten_seconds() {
        let store = RatingsStore::default();
        let now = Instant::now();
        assert!(check(&store, true, "a", 2, now).is_err());
        assert!(check(&store, false, "a", 1, now).is_err(), "a mod that is not listed (or hidden) is not rated");
        assert!(check(&store, true, "a", 1, now).is_ok());
        assert!(check(&store, true, "a", -1, now + Duration::from_secs(9)).is_err(), "too soon for the same mod");
        assert!(check(&store, true, "b", 0, now + Duration::from_secs(1)).is_ok(), "another mod is its own");
        assert!(check(&store, true, "a", 0, now + THROTTLE).is_ok());
    }

    #[test]
    fn pressing_the_active_vote_again_takes_it_back() {
        let mut votes = BTreeMap::new();
        remember(&mut votes, "a", 1);
        remember(&mut votes, "b", -1);
        remember(&mut votes, "a", -1);
        assert_eq!(votes.get("a"), Some(&-1));
        remember(&mut votes, "a", 0);
        assert!(!votes.contains_key("a") && votes.len() == 1);
    }
}
