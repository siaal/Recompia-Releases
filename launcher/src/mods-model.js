// The Mods page, the pure part: what a mod's row and a Browse card say, the questions asked before a mod's code first runs, and the
// value a setting's control sends back. No DOM and no Tauri, so `node scripts/test-mods-model.mjs` runs it. The page is pages/mods.js;
// the list and the catalog come from Rust (mods.rs ModView, mods_catalog.rs CardView).
import { t } from './i18n.js';

/** Link Play scope: 'all', 'host', or 'client' (falling back to legacy `gameplay` boolean). */
export const modScope = (m) => (m?.scope === 'all' || m?.scope === 'host' || m?.scope === 'client' ? m.scope : m?.gameplay ? 'all' : 'client');

/** Scope badge for an installed row or Browse card: { text, kind }. */
export function scopeBadge(m) {
  const sc = modScope(m);
  if (sc === 'all') return { text: t('Changes gameplay'), kind: 'warn' };
  if (sc === 'host') return { text: t('Host only'), kind: '' };
  const tags = Array.isArray(m?.tags) ? m.tags : [];
  const looksOnly = !tags.length || tags.every((x) => x === 'visual' || x === 'texture' || x === 'model');
  return { text: looksOnly ? t('Looks only') : t('Client only'), kind: '' };
}

const TAG_LABELS = {
  gameplay: () => t('Gameplay'),
  camera: () => t('Camera'),
  visual: () => t('Visual'),
  texture: () => t('Textures'),
  model: () => t('Models'),
  audio: () => t('Audio'),
  ui: () => t('UI'),
  hud: () => t('HUD'),
  time: () => t('Time'),
  weather: () => t('Weather'),
  inventory: () => t('Inventory'),
  economy: () => t('Economy'),
  map: () => t('Maps'),
  dialogue: () => t('Dialogue'),
  data: () => t('Data'),
  save: () => t('Saves'),
  progress: () => t('Progress'),
  net: () => t('Online'),
  integration: () => t('Integrations'),
};

/** Display label for a category tag (known tags are translated; unknown future tags fall back to their id). */
export const tagLabel = (tag) => (TAG_LABELS[tag] ? TAG_LABELS[tag]() : String(tag || ''));

/** Unique tags present in non-soon cards, ordered by `knownTags` first then alphabetically. */
export function availableTags(cards, knownTags = []) {
  const present = new Set();
  for (const c of cards || []) {
    if (c.soon || !Array.isArray(c.tags)) continue;
    for (const tag of c.tags) if (tag) present.add(tag);
  }
  const ordered = [];
  for (const tag of knownTags || []) {
    if (present.has(tag) && !ordered.includes(tag)) ordered.push(tag);
  }
  for (const tag of [...present].sort()) {
    if (!ordered.includes(tag)) ordered.push(tag);
  }
  return ordered;
}

/** Browse cards matching `tag` (or all cards when `tag` is empty). */
export const filterCardsByTag = (cards, tag) => (!tag ? cards || [] : (cards || []).filter((c) => !c.soon && Array.isArray(c.tags) && c.tags.includes(tag)));

/** The small labels on an installed mod's row: [{ text, kind: '' | 'ok' | 'warn' | 'danger' }]. */
export function badges(mod) {
  const out = [];
  if (mod.state === 'error') out.push({ text: t('Problem'), kind: 'danger' });
  if (mod.locked) out.push({ text: t('Locked'), kind: 'ok' });
  if (mod.needs_yes) out.push({ text: t('Not allowed yet'), kind: 'warn' });
  out.push(scopeBadge(mod));
  if (mod.network) out.push({ text: t('Goes online'), kind: '' });
  return out;
}

/** "By A, B. Licence: MIT." for a mod or a card (authors are a string from the core, a list from the catalog). */
export function byLine(m) {
  const authors = Array.isArray(m.authors) ? m.authors.join(', ') : m.authors;
  const licence = m.license || t('not stated');
  return authors ? t('By {authors}. Licence: {licence}.', { authors, licence }) : t('Licence: {licence}.', { licence });
}

/** The one line that tells the player which mods were updated by themselves: [{ name, from, to }] from the launcher. */
export function updatedLine(done) {
  return t('Updated by itself: {list}', { list: done.map((u) => `${u.name} ${u.from} → ${u.to}`).join(', ') });
}

/** What a Browse card's button is: 'install', 'update' (a newer version than the installed one), 'installed' or 'soon' (listed with
 *  no release yet, or no download the launcher takes). */
export function cardAction(card) {
  if (card.soon || !card.available) return 'soon';
  if (card.installed && !card.newer) return 'installed';
  return card.installed ? 'update' : 'install';
}

/** The card's short text: the first line of the package's description, cut at `max` characters. */
export function cardSummary(card, max = 200) {
  const first = String(card.description || '').split('\n').map((l) => l.trim()).find(Boolean) || '';
  return first.length > max ? `${first.slice(0, max - 1).trimEnd()}…` : first;
}

/** What the hub's warning codes (mods_catalog.rs CardView.warnings, the hub's contract) mean, one sentence each, in the order shown.
 *  `network` is said with the mod's hosts (hostsLine); a code this launcher does not know is not shown. */
const WARNINGS = {
  native_code: () => t('It carries program code that runs on your PC with your rights and can do anything a program can.'),
  replaces_functions: () => t('It replaces or takes over functions of the game.'),
  patches_game_files: () => t('It changes game files or adds files to the game.'),
  no_source: () => t('Its repository has no source code next to the release.'),
  no_license: () => t('It names no licence.'),
  new_repo: () => t('Its repository or its owner\'s account is less than 30 days old.'),
};

/** "It goes online (a.example, b.example)." for a mod that talks to the internet; '' for one that does not. `network`: a list of hosts
 *  (the hub), a string (the core) or true. */
export function hostsLine(m) {
  const hosts = Array.isArray(m.network) ? m.network.join(', ') : typeof m.network === 'string' ? m.network : '';
  if (hosts) return t('It goes online ({hosts}).', { hosts });
  return m.network === true || m.warnings?.includes('network') ? t('It goes online.') : '';
}

/** The sentences for a card's warnings, without the network one (hostsLine says it). */
export const warningLines = (card) => Object.keys(WARNINGS).filter((code) => card.warnings?.includes(code)).map((code) => WARNINGS[code]());

/** The notice every community mod gets. */
export const reviewNotice = () => t('Community mods are not reviewed by anyone. Install only what you trust.');

/** The card has code that runs on the PC (the hub's `native_code`). */
export const runsCode = (card) => !!card.warnings?.includes('native_code');

// --- ratings (ratings.rs): thumbs up and down, by the hub's ratings key (CardView.key)

/** A card's rating as the page draws it: { up, down, mine } (mine 1, -1 or 0) from mods_ratings' view; null where the card cannot be
 *  rated (no key, or a build without ratings). */
export function ratingState(card, ratings) {
  if (!card.key || !ratings?.available) return null;
  const c = ratings.counts?.[card.key] || { up: 0, down: 0 };
  return { up: c.up || 0, down: c.down || 0, mine: ratings.mine?.[card.key] || 0 };
}

/** The vote a press of `button` (1 up, -1 down) sends: the other vote, or 0 when it is the vote already given (takes it back). */
export const nextVote = (mine, button) => (mine === button ? 0 : button);

/** A package size for a person: "75 KB", "1.2 MB". */
export const sizeText = (bytes) => (bytes >= 1048576 ? `${(bytes / 1048576).toFixed(1)} MB` : bytes >= 1024 ? `${Math.round(bytes / 1024)} KB` : `${bytes} B`);

/** What a card's Details dialog says, all plain text: { title, by, description, warnings: [line], facts: [line], links: [{ label, url }] }. */
export function detailsView(card) {
  const facts = [];
  if (card.size > 0) facts.push(t('Download size: {size}', { size: sizeText(card.size) }));
  if (!card.soon) {
    const sc = modScope(card);
    if (sc === 'all') facts.push(t('It changes gameplay: everyone in a Link Play session needs it too.'));
    else if (sc === 'host') facts.push(t('In Link Play, only the host needs this mod; guests follow the host.'));
    if (Array.isArray(card.tags) && card.tags.length) facts.push(t('Tags: {tags}', { tags: card.tags.map(tagLabel).join(', ') }));
  }
  const online = hostsLine(card);
  const links = [];
  if (card.page) links.push({ label: t('Mod page'), url: card.page });
  if (card.source) links.push({ label: t('Source'), url: card.source });
  return {
    title: card.version ? `${card.name} ${card.version}` : card.name,
    by: card.soon ? card.repo : byLine(card),
    description: card.description || '',
    warnings: [...warningLines(card), ...(online ? [online] : []), reviewNotice()],
    facts,
    links,
  };
}

/** The lines of the Mods page's two questions about what a mod does, in the order shown. */
function whatItDoes(m, codeLine) {
  const lines = [byLine(m), codeLine];
  const sc = modScope(m);
  if (sc === 'all') lines.push(t('It changes gameplay: everyone in a Link Play session needs it too.'));
  else if (sc === 'host') lines.push(t('In Link Play, only the host needs this mod; guests follow the host.'));
  const online = hostsLine(m);
  if (online) lines.push(online);
  return lines;
}

/** Install (or update) from the hub: { title, lines, ok }. It is the yes to the mod's code too (mods_install.rs records it), so for a
 *  mod with code its first line after the author says what code can do, and every warning the hub gave follows. */
export function installQuestion(card) {
  const update = !!card.installed;
  const code = runsCode(card) ? WARNINGS.native_code() : t('A mod with code runs that code on this PC with your rights, like any program you install.');
  const rest = warningLines(card).filter((l) => l !== code);
  return {
    title: update ? t('Update {name} to {version}?', { name: card.name, version: card.version }) : t('Install {name} {version}?', { name: card.name, version: card.version }),
    lines: [...whatItDoes(card, code), ...rest, reviewNotice()],
    ok: update ? t('Update') : t('Install'),
  };
}

/** Switching on a mod whose code the player has not allowed (put into the mods folder by hand, or changed since): { title, lines, ok }. */
export function allowQuestion(mod) {
  return {
    title: t('Allow {name} {version} to run?', { name: mod.name || mod.id, version: mod.version }),
    lines: [...whatItDoes(mod, t('Its code is new on this PC, or changed since you last allowed it. It runs with your rights, like any program you install.')),
      t('It did not come through the launcher: only allow it if you trust where you got it.')],
    ok: t('Allow and switch on'),
  };
}

/** The value a setting's control sends to mods_set_setting: { number } for on/off, numbers and choices (by index), { text } for the rest. */
export function settingValue(s, control) {
  if (s.kind === 'bool') return { number: control.checked ? 1 : 0 };
  if (s.kind === 'number' || s.kind === 'choice') return { number: Number(control.value) };
  return { text: String(control.value) };
}

/** A number setting draws as a slider when it has a range, else as a field. */
export const isSlider = (s) => s.kind === 'number' && s.max > s.min;

/** Whether the mod at index i of the list can go up (-1) or down (+1). */
export const canMove = (list, i, delta) => i + delta >= 0 && i + delta < list.length;

// --- the locks (mods_lock.rs): the launcher keeps Community Achievements installed and on, and its sharing on, until the player unlocks

/** The lock button a mod or a setting row offers: 'unlock', 'lock' or '' (nothing the launcher locks). */
export const lockAction = (x) => (!x?.lockable ? '' : x.locked ? 'unlock' : 'lock');

/** The question before an unlock: { title, lines, ok }. `what`: 'mod' (switch off or remove it) or 'sharing' (switch sharing off). */
export function unlockQuestion(what) {
  if (what === 'sharing') {
    return {
      title: t('Unlock sharing?'),
      lines: [t('Switching sharing off stops your achievements from being counted in the community stats. They are still recorded on this PC.'),
        t('Lock it again at any time to switch sharing back on.')],
      ok: t('Unlock'),
    };
  }
  return {
    title: t('Unlock Community Achievements?'),
    lines: [t('Turning the Community Achievements mod off or removing it means your achievements and stats are no longer recorded.'),
      t('Lock it again at any time: the launcher switches it back on, and installs it again if it was removed.')],
    ok: t('Unlock'),
  };
}

/** The one line after the launcher kept the locks at its start (mods_keep_locked: ['install' | 'switch_on' | 'share_on']); '' for none. */
export function keptLine(done) {
  if (!done?.length) return '';
  if (done.includes('install')) return t('Community Achievements was installed and switched on. It is locked: unlock it on the Mods page to switch it off.');
  if (done.includes('switch_on')) return t('Community Achievements was switched on again. It is locked: unlock it on the Mods page to switch it off.');
  return t('Sharing of Community Achievements was switched on again. It is locked: unlock it on the Mods page to switch it off.');
}
/**
 * Whose mods the Installed tab edits (games.js `mods`). 'profiles' (Recompia): the global defaults ('') or a singleplayer profile;
 * 'coop' (Recompia: Co-op): one co-op group, never the global defaults, so a change there stays in the group (mods_scope.rs).
 * `list`: [{ id, name }], the profiles or the groups.
 */
export function scopeOptions(kind, list) {
  const own = list.map((x) => [x.id, x.name]);
  return kind === 'coop' ? own : [['', t('Global defaults')], ...own];
}

/** The scope `wanted` when it is still one of `list`, else what the page opens: the global defaults (null) or the first co-op group. */
export function keepScope(kind, list, wanted) {
  if (wanted && list.some((x) => x.id === wanted)) return wanted;
  return kind === 'coop' ? list[0]?.id ?? null : null;
}

/** The arguments that name scope `id` to the mods commands ({} for the global defaults). */
export const scopeArgs = (kind, id) => (!id ? {} : kind === 'coop' ? { coop: id } : { profile: id });

/** The scope a list from Rust (mods.rs ModsView) was made for. */
export const scopeOf = (kind, view) => (kind === 'coop' ? view.coop : view.profile) ?? null;

// ---- the page's tabs and Native mods

/** The tabs of the Mods page: [id, label]. Co-op has no Browse (installing is Recompia's); both have Native mods, Recompia's own gameplay
 *  mods (settings-schema.js NATIVE_MODS). */
export const modsTabs = (kind) => [...(kind === 'coop' ? [] : [['browse', t('Browse')]]), ['installed', t('Installed')], ['native', t('Native mods')]];

/** The tab the page opens on: the one asked for when the page has it, else Browse (Installed in co-op). */
export function openingTab(kind, wanted) {
  const ids = modsTabs(kind).map(([id]) => id);
  return ids.includes(wanted) ? wanted : ids[0];
}

/** What Native mods are and whose they are. Their keys are the active player's (player_settings.rs), so they follow the profile Play
 *  uses, in Solo and Co-op alike, not the profile or co-op save picked for the other mods. `profiles`: profiles_list, or null. */
export function nativeLine(profiles) {
  const name = profiles?.profiles?.find((p) => p.id === profiles.active)?.name;
  return name
    ? t('Built into Recompia, so there is nothing to install. They belong to the profile you play with ({name}), in Solo and in Co-op.', { name })
    : t('Built into Recompia, so there is nothing to install. They belong to the profile you play with, in Solo and in Co-op.');
}
