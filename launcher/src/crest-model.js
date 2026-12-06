// Crest, the pure part: what its Home's buttons do and what its rail tile says (from crest_status, src-tauri/src/crest_cmds.rs), and how
// its settings rows read and write Crest.ini and controls.ini (from the document Crest's own launcher gives, `--describe-settings`, Crest
// docs/HOSTING.md "Settings"). No DOM and no Tauri here, so node scripts/test-crest-model.mjs runs it.
//
// status: { supported, releases, latest: { tag, name, date, url, asset, size } | null, release_error: 'not_public' | 'offline' | null,
//           installed: { tag, path } | null, update, dump ('' until chosen),
//           host: { state: 'ready' | 'setup' | 'no_game', message, version, steps, paths } | null (Crest's own --status), host_error,
//           job: download progress | null, prepare: { state: 'running' | 'done' | 'error' | 'cancelled', pct, message, kind } | null,
//           running }
import { t } from './i18n.js';
import { sizeLine } from './release-model.js';

const pctOf = (p) => (p?.pct == null ? null : Math.max(0, Math.min(100, Math.round(p.pct))));

/** A download or unpack is under way. */
export const downloading = (c) => !!c?.job && ['download', 'unpack'].includes(c.job.state);
/** Set up is under way. */
export const preparing = (c) => c?.prepare?.state === 'running';
/** Either of Crest's jobs runs (one at a time). */
export const busy = (c) => downloading(c) || preparing(c);

/** Set up says the game is ready: Play starts it. */
export const playable = (c) => !!c?.installed && c?.host?.state === 'ready';

/** What the button beside Play offers: the newer release, or null. Play is never taken away by an update on offer. */
export function updateAction(c) {
  if (!playable(c) || busy(c) || c.running || !c.update || !c.latest) return null;
  return { run: 'download', label: t('Update'), icon: 'download' };
}

const button = (label, icon, run, hint = '', extra = {}) => ({ label, icon, run, disabled: run === null, busy: false, hint, ...extra });
const working = (label) => ({ label, icon: 'loader-circle', run: null, disabled: true, busy: true, hint: '' });

/**
 * The Home's main button: { label, icon, run, disabled, busy, hint }. run: 'play' | 'prepare' (Set up) | 'dump' (choose the game files) |
 * 'download' (Install, Update) | 'check' (ask Crest's launcher again) | 'retry' (ask GitHub again) | null. `hint`: one short line under it.
 */
export function heroAction(c) {
  if (!c) return working(t('Loading'));
  if (!c.supported) return button(t('Not available'), 'circle-x', null, t('Crest runs on Windows and Linux.'));
  if (downloading(c)) {
    const pct = pctOf(c.job);
    const what = c.job.state === 'unpack' ? t('Unpacking') : t('Downloading');
    return working(pct == null ? what : `${what} ${pct}%`);
  }
  if (preparing(c)) {
    const pct = pctOf(c.prepare);
    return { ...working(pct == null ? t('Setting up') : `${t('Setting up')} ${pct}%`), hint: c.prepare.message ?? '' };
  }
  if (c.running) return working(t('Running'));
  if (!c.installed) {
    if (c.latest) return button(t('Install'), 'download', 'download', sizeLine(c.latest.size));
    if (c.release_error === 'not_public') return button(t('Coming soon'), 'clock', null, t('Crest is not out yet. It shows up here the day it is.'));
    if (c.release_error) return button(t('Try again'), 'refresh-cw', 'retry', t('Could not reach GitHub to find Crest.'));
    return button(t('Not available yet'), 'clock', null, t('No Crest release this launcher can install is out yet.'));
  }
  if (!c.dump) return button(t('Choose game files'), 'folder-open', 'dump', t('Crest is set up from your own game files: a .nup or a dump folder.'));
  if (!c.host) {
    if (c.host_error) return button(t('Try again'), 'refresh-cw', 'check', c.host_error);
    return working(t('Checking'));
  }
  if (c.host.state === 'ready') return button(t('Play'), 'play', 'play');
  if (c.host.state === 'no_game') return button(t('Choose game files'), 'folder-open', 'dump', c.host.message);
  // set up first with the newest release: it would ask for Set up again after the update anyway
  if (c.update && c.latest) return button(t('Update'), 'download', 'download', sizeLine(c.latest.size));
  return button(t('Set up'), 'wrench', 'prepare', c.host.message);
}

/** The rail tile's badge: { text, busy } or null. */
export function crestBadge(c) {
  if (!c?.supported) return null;
  if (busy(c)) { const pct = pctOf(downloading(c) ? c.job : c.prepare); return { text: pct == null ? '...' : `${pct}%`, busy: true }; }
  if (c.installed && c.update) return { text: t('Update') };
  if (!c.installed && c.latest) return { text: t('New') };
  return null;
}

/** The task pill: { kind: 'crest', label, pct } while a job runs, else null. */
export function crestTask(c) {
  if (downloading(c)) return { kind: 'crest', label: c.job.state === 'unpack' ? t('Unpacking Crest') : t('Downloading Crest'), pct: pctOf(c.job) };
  if (preparing(c)) return { kind: 'crest', label: t('Setting up Crest'), pct: pctOf(c.prepare) };
  return null;
}

/** What an ended Set up tells the player: { text, kind: 'ok' | 'error' } or null (cancelled says nothing). */
export function prepareEnded(p) {
  if (p?.state === 'done') return { text: t('Crest is ready to play'), kind: 'ok' };
  if (p?.state !== 'error') return null;
  const lead = { input: t('Crest could not use your game files.'), cpu: t("This processor can't run Crest.") }[p.kind] ?? t('Crest\'s Set up stopped. setup.log in its folder has the details.');
  return { text: p.message ? `${lead}\n${p.message}` : lead, kind: 'error' };
}

// ---- Settings (HOSTING.md "Settings": the description's sections, fields and rules) ----

/** A description text ({ en, zh, key } or a plain string) in the launcher's language: Chinese for zh-*, else English (the description
 *  carries those two). */
export const textOf = (x, lang = 'en') => (x == null ? '' : typeof x === 'string' ? x : (lang.startsWith('zh') && x.zh) || x.en || '');

const TRUE = new Set(['1', 'true', 'yes', 'on']);
const FALSE = new Set(['0', 'false', 'no', 'off']);
const norm = (v) => String(v ?? '').trim().toLowerCase();

/** Two ini values are the same setting: case-insensitive, numbers as numbers (0.50 is 0.5), 1/true/yes/on alike. */
export function same(a, b) {
  const x = norm(a), y = norm(b);
  if (x === y) return true;
  if (x !== '' && y !== '' && !Number.isNaN(Number(x)) && !Number.isNaN(Number(y))) return Number(x) === Number(y);
  return (TRUE.has(x) && TRUE.has(y)) || (FALSE.has(x) && FALSE.has(y));
}

/** The value of `key` for a field: the file's, else the field's default. */
export const valueOf = (field, values, key) => values[key] ?? field.defaults?.[key] ?? '';

/** The option a select shows: the first whose `set` matches the file (missing keys take the defaults); else the highest option whose
 *  switches (keys it sets on) are all on, so the frame rate shows 120 when both fps60 and fps120 are on; else null (Custom). */
export function selectedOption(field, values) {
  const opts = field.options ?? [];
  const hit = opts.find((o) => Object.entries(o.set ?? {}).every(([k, v]) => same(valueOf(field, values, k), v)));
  if (hit) return hit.value;
  const on = opts.filter((o) => {
    const keys = Object.entries(o.set ?? {}).filter(([, v]) => TRUE.has(norm(v)));
    return keys.length && keys.every(([k]) => TRUE.has(norm(valueOf(field, values, k))));
  });
  return on.length ? on[on.length - 1].value : null;
}

/** A toggle is on. With its own off word (Ultrawide: off) it is off for that word, 0, false or no and on for anything else; with 1 and 0
 *  it is on only for 1, true, yes or on. */
export function toggleOn(field, values) {
  const v = norm(valueOf(field, values, field.key));
  const off = norm(field.off ?? '0');
  if (off !== '0') return !(v === off || ['0', 'false', 'no'].includes(v));
  return TRUE.has(v);
}

/** The rows a section shows: hidden_with_native_runner fields go when Crest runs as its native Linux build. */
export const fieldsOf = (section, { native = false } = {}) => (section.fields ?? []).filter((f) => !(native && f.hidden_with_native_runner));

/** A select's options as ui.js select() takes them (native runner: only native_runner_options). */
export function optionsOf(field, lang, { native = false } = {}) {
  const allowed = native && field.native_runner_options ? new Set(field.native_runner_options) : null;
  return (field.options ?? []).filter((o) => !allowed || allowed.has(o.value)).map((o) => ({ value: o.value, label: textOf(o.label, lang), group: o.group ? textOf(o.group, lang) : undefined }));
}

const clampInt = (v, min, max) => {
  const n = Math.round(Number(v));
  if (!Number.isFinite(n)) return null;
  return Math.min(max ?? n, Math.max(min ?? n, n));
};

/** What a field shows: select → option value (or the file's own value, or 'custom'), toggle → bool, size → [w, h], autonum →
 *  { auto, n }, range → percent, number → int, path/text → string. */
export function shownValue(field, values) {
  switch (field.type) {
    case 'select': {
      const picked = selectedOption(field, values);
      if (picked != null) return picked;
      return field.key && field.stored !== false ? valueOf(field, values, field.key) : 'custom';
    }
    case 'toggle': return toggleOn(field, values);
    case 'size': return field.keys.map((k) => valueOf(field, values, k));
    case 'autonum': {
      const v = valueOf(field, values, field.key);
      const auto = norm(v) === norm(field.auto ?? 'auto');
      return { auto, n: auto ? field.number_default ?? field.min ?? 0 : clampInt(v, field.min, field.max) ?? field.number_default ?? 0 };
    }
    case 'range': return Math.round(Number(valueOf(field, values, field.key) || 0) * 100);
    case 'number': return clampInt(valueOf(field, values, field.key), field.min, field.max) ?? 0;
    default: return valueOf(field, values, field.key);
  }
}

/** The edits [{ key, value }] that give `field` the shown value `v` (the form shownValue gives), or [] when there is nothing to write.
 *  A select writes every key of its option's set; a range writes a fraction with two decimals; a path forward slashes. */
export function editsFor(field, v) {
  switch (field.type) {
    case 'select': {
      const o = (field.options ?? []).find((x) => String(x.value) === String(v));
      return o ? Object.entries(o.set ?? {}).map(([key, value]) => ({ key, value: String(value) })) : [];
    }
    case 'toggle': return [{ key: field.key, value: String(v ? field.on ?? '1' : field.off ?? '0') }];
    case 'size': {
      const [w, h] = v.map((x) => clampInt(x, field.min, field.max));
      return w == null || h == null ? [] : [{ key: field.keys[0], value: String(w) }, { key: field.keys[1], value: String(h) }];
    }
    case 'autonum': {
      if (v.auto) return [{ key: field.key, value: String(field.auto ?? 'auto') }];
      const n = clampInt(v.n, field.min, field.max);
      return n == null ? [] : [{ key: field.key, value: String(n) }];
    }
    case 'range': {
      const f = Math.min(field.max ?? Infinity, Math.max(field.min ?? -Infinity, Number(v) / 100));
      return Number.isFinite(f) ? [{ key: field.key, value: f.toFixed(2) }] : [];
    }
    case 'number': {
      const n = clampInt(v, field.min, field.max);
      return n == null ? [] : [{ key: field.key, value: String(n) }];
    }
    case 'path': return [{ key: field.key, value: String(v).trim().replaceAll('\\', '/') }];
    case 'text': return [{ key: field.key, value: String(v) }];
    default: return [];
  }
}

/** The fields of a file that wait for the file: controls.ini is made by the game at its first start (`created_by_game`). */
export const waitsForGame = (desc, file, exists) => !exists && !!desc?.files?.[file]?.created_by_game;
