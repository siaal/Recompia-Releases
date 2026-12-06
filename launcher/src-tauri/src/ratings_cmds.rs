// SPDX-License-Identifier: GPL-3.0-or-later
//! The Mods page's rating commands (ratings.rs holds the logic). They go to the network, so they run off the UI thread.

use serde::Serialize;
use std::collections::{BTreeMap, HashMap};
use std::path::PathBuf;
use std::time::Instant;
use tauri::AppHandle;

use crate::config::{config_path, load_config, store_config};
use crate::ratings::{self, Counts};
use crate::states::States;
use crate::{machine_id, mods_catalog, mods_cmds, ratings_token};

/// What the page shows: whether this build can rate (a build without the token cannot), the counts by ratings key, this PC's own
/// votes, and whether the counts are the kept copy.
#[derive(Serialize)]
pub struct RatingsView {
    available: bool,
    counts: HashMap<String, Counts>,
    mine: BTreeMap<String, i8>,
    offline: bool,
}

/// Where the last good counts are kept for offline: beside launcher.json.
fn summary_cache(app: &AppHandle) -> PathBuf {
    config_path(app).map(|p| p.with_file_name("ratings-summary.json")).unwrap_or_default()
}

async fn off_thread<T: Send + 'static>(f: impl FnOnce() -> Result<T, String> + Send + 'static) -> Result<T, String> {
    tauri::async_runtime::spawn_blocking(f).await.map_err(|e| e.to_string())?
}

/// The counts and this PC's votes. `refresh` reads the counts again.
#[tauri::command]
pub async fn mods_ratings(app: AppHandle, refresh: Option<bool>) -> Result<RatingsView, String> {
    off_thread(move || {
        let got = ratings::load_summary(&app.ratings(), &summary_cache(&app), refresh.unwrap_or(false));
        let (counts, offline) = got.unwrap_or_default();
        Ok(RatingsView { available: ratings_token::get().is_some(), counts, mine: load_config(&app).mod_votes, offline })
    })
    .await
}

/// Rates the mod with ratings key `key`: 1 up, -1 down, 0 takes the vote back. Answers the page's view with the vote kept.
#[tauri::command]
pub async fn mods_rate(app: AppHandle, key: String, vote: i8) -> Result<RatingsView, String> {
    off_thread(move || {
        let token = ratings_token::get().ok_or("Ratings are not available in this build.")?;
        let (catalog, _) = mods_catalog::load(&app.mod_catalog(), &mods_cmds::catalog_cache(&app), false)?;
        ratings::check(&app.ratings(), catalog.has_key(&key), &key, vote, Instant::now())?;
        let uuid = machine_id::get()?;
        ratings::send(&token, &ratings::vote_body(&uuid, &key, vote, env!("CARGO_PKG_VERSION")))?;
        let mut cfg = load_config(&app);
        ratings::remember(&mut cfg.mod_votes, &key, vote);
        store_config(&app, &cfg)?;
        let (counts, offline) = ratings::load_summary(&app.ratings(), &summary_cache(&app), false).unwrap_or_default();
        Ok(RatingsView { available: true, counts, mine: cfg.mod_votes, offline })
    })
    .await
}
