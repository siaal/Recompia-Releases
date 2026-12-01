// SPDX-License-Identifier: GPL-3.0-or-later
//! Signing this device in to a Cloud Islands account (launcher/cloud-gateway signin.rs), for the sign-in screen the
//! launcher starts on and Home's account chip opens (launcher/src/pages/welcome.js, cloud-signin.js).
//!
//! Only while Cloud Islands are switched on (Settings > Game > Online, launcher.json `cloud_islands`): off, the state is
//! "off", the chip is hidden and nothing here runs. The portal is cloud_account.rs `PORTAL`, or pkp.ini's `[net]
//! cloud_portal` (a test server).
//! Signed in, the device's four files are in the playing player's device folder (cloud_account.rs `device_dir`: each
//! profile has its own) and the account gateway (cloud_account.rs) presents them for the game; a running gateway
//! notices a sign-in or sign-out by itself.
//!
//! A sign-in belongs to the folder it was started for: it writes only there (never into another player's folder), and it
//! is shown only while that folder is the player's. A sign-in left by a profile switch is cancelled (`profile_switched`,
//! and at the latest at the next state read). A cancel stops the wait for the browser or phone; one that lands while the
//! approved sign-in is being fetched (`Phase::Finishing`, a single request) still writes it, into the folder it was for.
//!
//! Commands (also what an in-game trigger would call through the runtime API: begin, then read the state about once a
//! second until it is no longer "waiting"):
//! - `cloud_signin_state`: `{ state: off | signed_out | waiting | signed_in | expired, ... }` (see `state`)
//! - `cloud_signin_begin { method: "browser" | "phone" | null }`: starts a sign-in (null: this platform's default)
//! - `cloud_signin_cancel`: stops waiting ("Not now")
//! - `cloud_sign_out`: removes the sign-in from this device
//! - `cloud_account_page`: opens the account page (where devices are removed, which revokes them)

use crate::config::load_config;
use recompia_cloud_gateway::device;
use recompia_cloud_gateway::signin::{self, Flow, Method, Phase};
use serde_json::{json, Value};
use std::path::{Path, PathBuf};
use std::sync::Mutex;
use tauri::AppHandle;

/// Something that can be stopped: a sign-in [`Flow`] (a test's stand-in in the tests).
trait Stop {
    fn stop(&self);
}

impl Stop for Flow {
    fn stop(&self) {
        self.cancel();
    }
}

/// One item kept for one device folder: asked for another folder, it is stopped and dropped, so it never shows or acts
/// for another player.
struct PerFolder<T: Stop> {
    held: Option<(PathBuf, T)>,
}

impl<T: Stop> PerFolder<T> {
    const fn new() -> Self {
        PerFolder { held: None }
    }

    /// The item of `dir`; one held for another folder is stopped and dropped.
    fn of(&mut self, dir: &Path) -> Option<&T> {
        if self.held.as_ref().is_some_and(|(d, _)| d != dir) {
            self.stop();
        }
        self.held.as_ref().map(|(_, t)| t)
    }

    /// Stops and drops what is held, for any folder.
    fn stop(&mut self) {
        if let Some((_, t)) = self.held.take() {
            t.stop();
        }
    }

    /// Holds `t` for `dir`, stopping what was held before.
    fn set(&mut self, dir: &Path, t: T) {
        self.stop();
        self.held = Some((dir.to_path_buf(), t));
    }
}

/// The sign-in in progress (or the last one, until it is read as ended and cleared by the next begin or cancel), with the
/// device folder it writes to.
static FLOW: Mutex<PerFolder<Flow>> = Mutex::new(PerFolder::new());

fn flow() -> std::sync::MutexGuard<'static, PerFolder<Flow>> {
    FLOW.lock().unwrap_or_else(|e| e.into_inner())
}

/// The active profile has changed (profile_cmds: a pick, or removing the playing profile): a sign-in waiting for the
/// player who left is cancelled (see the header for the one late moment). Without the call, `state` cancels it at its next read.
pub fn profile_switched() {
    flow().stop();
}

struct Setup {
    portal: Option<Result<String, String>>,
    dir: std::path::PathBuf,
}

fn setup(app: &AppHandle) -> Setup {
    let cfg = load_config(app);
    let game_dir = crate::paths::game_dir_of(&cfg);
    let pkp = crate::settings::read_pkp(&game_dir);
    Setup {
        portal: crate::cloud_account::portal(cfg.cloud_islands, &pkp).map(|p| signin::check_portal(&p)),
        dir: crate::cloud_account::device_dir(&game_dir, &pkp),
    }
}

/// What the sign-in screen shows. Always: `state`, `default_method`, `device_name`. Signed in or expired: `account_name`
/// (falling back to the account id), `not_after` (Unix seconds); signed in: `needs_passkey` (cloud_passkey.rs). Waiting: `method` and the phase (`phase.phase` is
/// starting | browser | phone | finishing; phone has `url`, `user_code`, `qr_svg` (an SVG made here), `fingerprint`,
/// `expires_in`). After a failure: `error`. An unusable portal address: `portal_error`.
fn state(s: &Setup) -> Value {
    let base = |state: &str| json!({ "state": state, "default_method": signin::default_method().name(), "device_name": signin::device_name() });
    let portal = match &s.portal {
        None => return base("off"),
        Some(Err(e)) => {
            let mut v = base("off");
            v["portal_error"] = json!(e);
            return v;
        }
        Some(Ok(p)) => p,
    };
    let mut last_error = None;
    if let Some(f) = flow().of(&s.dir) {
        let phase = f.phase();
        match &phase {
            Phase::Failed(e) => last_error = Some(e.clone()),
            Phase::Done(_) | Phase::Cancelled => {}
            _ => {
                let mut v = base("waiting");
                v["method"] = json!(f.method.name());
                v["phase"] = phase.to_json();
                return v;
            }
        }
    }
    let mut v = match device::summary(&s.dir) {
        Ok(sum) => {
            let mut v = base(if signin::expired(sum.not_after) { "expired" } else { "signed_in" });
            v["account_name"] = json!(if sum.account_name.is_empty() { &sum.account } else { &sum.account_name });
            v["not_after"] = json!(sum.not_after);
            let other = !sum.portal.is_empty() && sum.portal.trim_end_matches('/') != portal;
            v["other_portal"] = json!(other);
            // its old passkeys died with the portal's old address: cloud_passkey.rs
            v["needs_passkey"] = json!(!signin::expired(sum.not_after) && crate::cloud_passkey::needed(&s.dir, portal, &sum.device, other));
            v
        }
        Err(_) => base("signed_out"),
    };
    if let Some(e) = last_error {
        v["error"] = json!(e);
    }
    v
}

/// The portal and the device folder, for a command that needs both: an error while Cloud Islands are off.
pub fn portal_and_dir(app: &AppHandle) -> Result<(String, std::path::PathBuf), String> {
    let s = setup(app);
    match s.portal {
        Some(Ok(p)) => Ok((p, s.dir)),
        Some(Err(e)) => Err(e),
        None => Err("Cloud Islands are switched off (Settings > Game > Online).".into()),
    }
}

#[tauri::command]
pub fn cloud_signin_state(app: AppHandle) -> Value {
    state(&setup(&app))
}

#[tauri::command]
pub fn cloud_signin_begin(app: AppHandle, method: Option<String>) -> Result<Value, String> {
    let s = setup(&app);
    let portal = match &s.portal {
        Some(Ok(p)) => p.clone(),
        Some(Err(e)) => return Err(e.clone()),
        None => return Err("Cloud Islands are switched off (Settings > Game > Online).".into()),
    };
    let method = match method.as_deref() {
        None | Some("") => signin::default_method(),
        Some(m) => Method::parse(m).ok_or_else(|| format!("unknown sign-in method {m}"))?,
    };
    let mut slot = flow();
    slot.stop();
    slot.set(&s.dir, Flow::start(&portal, s.dir.clone(), method, Box::new(|url: &str| crate::play::open_url(url)))?);
    drop(slot);
    Ok(state(&s))
}

#[tauri::command]
pub fn cloud_signin_cancel(app: AppHandle) -> Value {
    flow().stop();
    state(&setup(&app))
}

#[tauri::command]
pub fn cloud_sign_out(app: AppHandle) -> Result<Value, String> {
    flow().stop();
    // only the playing player's sign-in: the folder's own files, never another player's folder (cloud_account.rs)
    let s = setup(&app);
    device::remove(&s.dir)?;
    Ok(state(&s))
}

#[tauri::command]
pub fn cloud_account_page(app: AppHandle) -> Result<(), String> {
    match setup(&app).portal {
        Some(Ok(p)) => crate::play::open_url(&format!("{p}/")),
        Some(Err(e)) => Err(e),
        None => Err("Cloud Islands are switched off (Settings > Game > Online).".into()),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::sync::atomic::{AtomicBool, Ordering};
    use std::sync::Arc;

    struct Fake(Arc<AtomicBool>);

    impl Stop for Fake {
        fn stop(&self) {
            self.0.store(true, Ordering::Relaxed);
        }
    }

    fn fake() -> (Fake, Arc<AtomicBool>) {
        let stopped = Arc::new(AtomicBool::new(false));
        (Fake(stopped.clone()), stopped)
    }

    #[test]
    fn a_sign_in_is_seen_only_for_its_own_folder() {
        let (first, other) = (Path::new("base"), Path::new("base").join("profiles").join("p1a2b3c4d"));
        let mut slot = PerFolder::new();
        let (f, stopped) = fake();
        slot.set(first, f);
        assert!(slot.of(first).is_some());
        assert!(!stopped.load(Ordering::Relaxed));
        assert!(slot.of(&other).is_none(), "another player does not see the first player's sign-in");
        assert!(stopped.load(Ordering::Relaxed), "and it is cancelled");
        assert!(slot.of(first).is_none(), "gone for its own folder too");
    }

    #[test]
    fn a_new_sign_in_or_a_switch_stops_the_one_before() {
        let mut slot = PerFolder::new();
        let (a, a_stopped) = fake();
        let (b, b_stopped) = fake();
        slot.set(Path::new("a"), a);
        slot.set(Path::new("b"), b);
        assert!(a_stopped.load(Ordering::Relaxed));
        assert!(slot.of(Path::new("b")).is_some());
        slot.stop();
        assert!(b_stopped.load(Ordering::Relaxed));
        assert!(slot.of(Path::new("b")).is_none());
    }
}
