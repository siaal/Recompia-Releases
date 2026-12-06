// Zonith, the pure part: what its Home's main button does and what its rail tile says, from zonith_status (src-tauri/src/zonith.rs) and
// the last zonith-progress. The launcher fetches Zonith's newest release (its setup app) and keeps it up to date. The setup window builds
// the game from the player's files; once it has, Play starts the game itself. No DOM and no Tauri here, so node
// scripts/test-zonith-model.mjs runs it.
//
// status: { supported, releases: [{ tag, name, date, body, url, prerelease }], latest: { tag, name, date, url, asset, size } | null,
//           release_error: 'not_public' | 'offline' | null, installed: { tag, path } | null (the setup app),
//           game: { path, release, ready, stale } | null (what the setup built: ready = playable, stale = built by an older setup),
//           update, job: progress | null, running }
// progress: { state: 'download' | 'unpack' | 'done' | 'error' | 'cancelled', done, total, pct, message }
import { t } from './i18n.js';
import { sizeLine } from './release-model.js';

export { notesOf, sizeLine, versionOf } from './release-model.js';

/** A download or unpack is under way. */
export const busy = (z) => !!z?.job && ['download', 'unpack'].includes(z.job.state);

/** The status to keep from a zonith_status reply, or null to drop it. `sent`: the number of the reply's request; `newest`: the number of
 *  the newest request made; `event`: the last zonith-progress as { job, at } (at: the number of the newest request when it came), or
 *  null. A reply older than the newest request is dropped: one taken mid-download that lands after the download ended would show
 *  "Downloading 90%" for good. The server's job is trusted (a finished download leaves none), unless a progress event came after the
 *  request was sent, which is newer. */
export function fromReply(reply, { sent, newest, event }) {
  if (sent < newest) return null;
  return { ...reply, job: event && event.at >= sent ? event.job : reply.job };
}

const pctOf = (job) => (job?.pct == null ? null : Math.max(0, Math.min(100, Math.round(job.pct))));

/** A built game is on this PC: Play starts it. Only the game's own files decide (zonith_play needs nothing else): a newer setup release,
 *  a setup that ran on it from an older release, or a setup folder that is gone never take Play away; they are offered beside it
 *  (updateAction). Before, any of them replaced Play with Update / Finish update / Install, so after a release the game looked unset. */
export const playable = (z) => !!z?.game?.ready;

/** What the second button beside Play offers, or null: { run: 'download' | 'setup', label, icon }. A newer setup to download first,
 *  then the downloaded setup to run once more on the game an older one built. */
export function updateAction(z) {
  if (!playable(z) || busy(z) || z.running) return null;
  if (z.installed && z.update && z.latest) return { run: 'download', label: t('Update'), icon: 'download' };
  if (z.installed && z.game.stale) return { run: 'setup', label: t('Finish update'), icon: 'wrench' };
  return null;
}

/**
 * The Home's main button: { label, icon, run: 'play' | 'setup' | 'download' | 'retry' | null, disabled, busy, hint }. `hint`: one short line
 * under it (the size of a download, why it is off), or ''. A built game always plays (updateAction offers any update beside it); else
 * with the setup app here, Set up (`setup` opens Zonith's setup window); else the download.
 */
export function heroAction(z) {
  if (!z) return { label: t('Loading'), icon: 'loader-circle', run: null, disabled: true, busy: true, hint: '' };
  if (!z.supported) return { label: t('Not available'), icon: 'circle-x', run: null, disabled: true, busy: false, hint: t('Zonith runs on Windows and Linux.') };
  if (busy(z)) {
    const pct = pctOf(z.job);
    const what = z.job.state === 'unpack' ? t('Unpacking') : t('Downloading');
    return { label: pct == null ? what : `${what} ${pct}%`, icon: 'loader-circle', run: null, disabled: true, busy: true, hint: '' };
  }
  if (z.running) return { label: t('Running'), icon: 'loader-circle', run: null, disabled: true, busy: true, hint: '' };
  if (playable(z)) return { label: t('Play'), icon: 'play', run: 'play', disabled: false, busy: false, hint: '' };
  if (z.installed && z.update && z.latest) {
    return { label: t('Update'), icon: 'download', run: 'download', disabled: false, busy: false, hint: sizeLine(z.latest.size) };
  }
  if (z.installed) return { label: t('Set up'), icon: 'wrench', run: 'setup', disabled: false, busy: false, hint: '' };
  if (z.latest) return { label: t('Install'), icon: 'download', run: 'download', disabled: false, busy: false, hint: sizeLine(z.latest.size) };
  if (z.release_error === 'not_public') return { label: t('Coming soon'), icon: 'clock', run: null, disabled: true, busy: false, hint: t('Zonith is not out yet. It shows up here the day it is.') };
  return { label: t('Try again'), icon: 'refresh-cw', run: 'retry', disabled: false, busy: false, hint: t('Could not reach GitHub to find Zonith.') };
}

/** The rail tile's badge: { text, busy } or null. */
export function zonithBadge(z) {
  if (!z || !z.supported) return null;
  if (busy(z)) { const pct = pctOf(z.job); return { text: pct == null ? '...' : `${pct}%`, busy: true }; }
  if (z.installed && (z.update || (z.game?.ready && z.game.stale))) return { text: t('Update') };
  if (!z.installed && z.latest) return { text: t('New') };
  return null;
}
