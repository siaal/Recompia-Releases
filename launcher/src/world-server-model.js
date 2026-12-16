// Pure model and validation helpers for the World Server (co-op v3) launcher screens.
// No DOM and no Tauri, so node scripts can import and test it directly.
import { PUBLIC_RELAY } from './linkplay-model.js';

export const DEFAULT_PORT = 47620;
export const DEFAULT_RELAY_PORT = 47621;
// The public world relay runs on the same VM as the co-op relay, on its own port.
export const PUBLIC_WORLD_RELAY = `${PUBLIC_RELAY.split(':')[0]}:${DEFAULT_RELAY_PORT}`;

/** The relay to use: the player's own address when set, else the public world relay. */
export function relayOrPublic(addr) {
  return String(addr ?? '').trim() || PUBLIC_WORLD_RELAY;
}

/** A fresh random server id (`world-` + 8 hex), for hosts who did not pick one. */
export function newServerId() {
  const b = new Uint8Array(4);
  globalThis.crypto.getRandomValues(b);
  return `world-${[...b].map((x) => x.toString(16).padStart(2, '0')).join('')}`;
}

/** True when a join-list entry goes through a relay: explicit mode 'relay', an own relay address, or a Server ID with no direct address. */
export function entryUsesRelay(entry) {
  if (!entry) return false;
  if (entry.mode === 'direct') return false;
  if (entry.mode === 'relay') return true;
  if (String(entry.relay ?? '').trim()) return true;
  return Boolean(String(entry.server_id ?? '').trim()) && !String(entry.address ?? '').trim();
}
export const MIN_PLAYERS = 1;
export const MAX_PLAYERS = 4;
export const READY_MARKER = 'bodies: stage up';

/** True when `id` is a valid relay server id (1..32 ASCII letters, digits, '-' or '_'). */
export function isValidServerId(id) {
  const s = String(id ?? '').trim();
  return s.length >= 1 && s.length <= 32 && /^[A-Za-z0-9_-]+$/.test(s);
}

/** True when the server log tail contains the ready marker (`bodies: stage up`). */
export function isServerReady(lines) {
  if (!Array.isArray(lines)) return false;
  return lines.some((l) => typeof l === 'string' && l.includes(READY_MARKER));
}

/** Parses a port string/number; returns an integer in 1..65535 or null when invalid. */
export function parsePort(value, fallback = DEFAULT_PORT) {
  const raw = String(value ?? '').trim();
  if (!raw) return fallback;
  if (!/^\d+$/.test(raw)) return null;
  const n = Number(raw);
  return Number.isInteger(n) && n >= 1 && n <= 65535 ? n : null;
}

/** Parses max players (1..4); returns integer or null when invalid. */
export function parseMaxPlayers(value, fallback = MAX_PLAYERS) {
  const raw = String(value ?? '').trim();
  if (!raw) return fallback;
  if (!/^\d+$/.test(raw)) return null;
  const n = Number(raw);
  return Number.isInteger(n) && n >= MIN_PLAYERS && n <= MAX_PLAYERS ? n : null;
}

/** Formats host + port into `host:port` (keeps an explicit `:port` if already present). */
export function formatConnectAddress(address, port = DEFAULT_PORT) {
  const host = String(address ?? '').trim();
  if (!host) return '';
  return host.includes(':') ? host : `${host}:${port}`;
}

/** Validates host settings before starting a world server. Returns an error code or null when valid. */
export function validateHostSettings(host) {
  if (!host || !String(host.world_dir ?? '').trim()) return 'no_world';
  if (parsePort(host.port, null) === null) return 'bad_port';
  if (parseMaxPlayers(host.max_players, null) === null) return 'bad_max_players';
  if ((host.mode || 'relay') !== 'direct') {
    if (!isValidServerId(host.server_id)) return 'bad_server_id';
  }
  return null;
}

/** Validates a join-list server entry. Returns an error code or null when valid. */
export function validateServerEntry(entry) {
  if (!entry || !String(entry.name ?? '').trim()) return 'no_name';
  if (entryUsesRelay(entry)) {
    if (!isValidServerId(entry.server_id)) return 'bad_server_id';
    return null;
  }
  if (!String(entry.address ?? '').trim()) return 'no_address';
  if (parsePort(entry.port, null) === null) return 'bad_port';
  return null;
}

/** Normalizes a new world name; returns trimmed string or '' when empty. */
export function normalizeWorldName(name) {
  return String(name ?? '').trim();
}
