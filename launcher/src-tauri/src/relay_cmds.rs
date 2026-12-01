// SPDX-License-Identifier: GPL-3.0-or-later
//! The relay server the launcher can host, and the LAN and public address lookups.

use std::sync::Mutex;
use tauri::AppHandle;

use crate::states::{RelayArg, States};
use crate::{lan, public_ip, relay};

pub fn stop_relay(app: &AppHandle) {
    // take it out first: stopping joins threads, the lock is not held meanwhile
    let srv = app.relay().0.lock().unwrap().take();
    if let Some(mut srv) = srv {
        srv.stop();
    }
}

/// The relay server the launcher runs on a thread (Host button, phase 4). None: not running.
#[derive(Default)]
pub struct RelayState(Mutex<Option<relay::RelayServer>>);

/// Starts the relay on 0.0.0.0:`port` in `slot`, stopping the one there first.
fn start_in(slot: &mut Option<relay::RelayServer>, port: u16) -> Result<relay::Status, String> {
    if let Some(mut old) = slot.take() {
        old.stop();
    }
    let srv = relay::RelayServer::start(("0.0.0.0", port), relay::Config::default(), 0).map_err(|e| format!("Cannot open port {}: {}", port, e))?;
    let status = srv.status();
    *slot = Some(srv);
    Ok(status)
}

/// Starts the relay (the parent project's coop-relay protocol) on 0.0.0.0:port (0 or none: 47610). A running one is stopped first.
#[tauri::command]
pub fn relay_start(state: RelayArg, port: Option<u16>) -> Result<relay::Status, String> {
    start_in(&mut state.0.lock().unwrap(), port.filter(|p| *p != 0).unwrap_or(relay::DEFAULT_PORT))
}

/// A co-op save's relay `addr` (`IPv4[:port]`) that is this PC's own address runs here: started on its port unless it runs there
/// already (one on another port is moved), and kept running after the game, for the group's other players (#1071). Another PC's
/// address, or the public relay, is left alone: Ok(false).
pub fn ensure_own(app: &AppHandle, addr: &str) -> Result<bool, String> {
    let Some(std::net::SocketAddr::V4(at)) = relay::invite_client::addr(addr) else { return Ok(false) };
    if !lan::on_this_pc(*at.ip()) {
        return Ok(false);
    }
    let state = app.relay();
    let mut slot = state.0.lock().unwrap();
    let running = slot.as_ref().map(|s| s.status().addr);
    if running.as_deref().and_then(|a| a.rsplit(':').next()).and_then(|p| p.parse::<u16>().ok()) == Some(at.port()) {
        return Ok(true);
    }
    start_in(&mut slot, at.port())?;
    Ok(true)
}

/// Relay `addr` (`IPv4[:port]`) takes links: one opens within `timeout` and is closed at once (a relay drops a link that sends no
/// hello, engine.rs hello_ms).
pub fn answers(addr: &str, timeout: std::time::Duration) -> bool {
    relay::invite_client::addr(addr).is_some_and(|at| std::net::TcpStream::connect_timeout(&at, timeout).is_ok())
}

#[tauri::command]
pub fn relay_stop(app: AppHandle) {
    stop_relay(&app);
}

#[tauri::command]
pub fn relay_status(state: RelayArg) -> Option<relay::Status> {
    state.0.lock().unwrap().as_ref().map(|s| s.status())
}

/// LAN address to give visitors, other addresses, and the Windows Public-network warning (read only).
#[tauri::command]
pub fn lan_report() -> lan::LanReport {
    lan::report()
}

/// This PC's public IPv4 address for an internet host's visitors, or None when it cannot be found (offline, a service down).
#[tauri::command]
pub async fn public_ip() -> Option<String> {
    tauri::async_runtime::spawn_blocking(public_ip::lookup).await.ok().flatten()
}
