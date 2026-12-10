// The launcher's colours: its own three looks (theme.css) and the player's themes (src-tauri/src/themes.rs keeps and checks the packs; the
// style rule comes from themes-model.js). A player's theme is `<pack folder>/<id>`, saved in launcher.json `theme` (Rust needs it for the
// icon and the Steam pictures); one of the launcher's own looks is saved per PC in localStorage like before.
//
// The chosen theme is painted from a copy kept in localStorage (`userTheme`), so the window is right from its first frame; the list from
// Rust then confirms it, and a theme that is gone puts the launcher's own look back.
//
// The player's colours apply only in a game without a look of its own (games.js `look`): in one with a fixed look, <html> data-theme
// is that look whatever the player chose (so no token of a pack or of Sunrise leaks into it), and the choice waits for the next themed
// game. Every write of data-theme goes through showTheme, so a late paint (syncThemes, a pick still running) cannot undo it.
//
// A fixed look's art is a SteamGridDB hero (games.js LOOKS), never a file of the launcher: griddb.rs downloads it once into its cache,
// and paintLook puts it in a rule of that look's own, kept in localStorage (`lookArt`) so the next start shows it from the first frame.
// A theme or look that names no accent takes one from its picture (themes-model.js pictureAccent).
import { convertFileSrc } from '@tauri-apps/api/core';
import { api } from './api.js';
import { setBrandTheme, themeTargets } from './branding.js';
import { LOOKS } from './games.js';
import { chosenArt, setChosenArt } from './look-art.js';
import { t } from './i18n.js';
import { brandOf, nextTheme, packThemes, pictureAccent, syncAction, themeCss } from './themes-model.js';
import { errText, toast } from './ui.js';

// Launcher colours: 'meadow' (a bright daytime scene made for the project, the default), 'sunrise' (amber to red; reads well with red-green colour blindness) or 'dusk' (the old violet).
// A value no longer in BUILTIN (such as an older launcher's 'koi') shows the default.
export const BUILTIN = ['sunrise', 'dusk', 'meadow'];
// theme names are proper names: they stay in English in every language
const BUILTIN_NAME = { sunrise: 'Sunrise', dusk: 'Dusk', meadow: 'Meadow' };
const CACHE = 'userTheme';
const SOFT_WIDTH = 160;   // the soft copy of the background, as wide as the launcher's own (art/*-soft.webp)
const SOFT_SMALL = 40;    // drawn this small first: scaling it back up is the blur (no pixel loops; ctx.filter is missing in WebKit)

let packs = [];       // themes.rs ThemeList.packs
let userKey = '';     // the chosen theme of a pack, '' for one of the launcher's own looks
let userName = '';
let pending = Promise.resolve();   // chooseTheme runs one at a time
let fixedLook = null; // the shown game's own look (games.js `look`), null: the player's colours

function readBuiltin() {
  try { return BUILTIN.includes(localStorage.getItem('theme')) ? localStorage.getItem('theme') : 'meadow'; } catch { return 'meadow'; }
}

const readCache = () => { try { return JSON.parse(localStorage.getItem(CACHE)); } catch { return null; } };
const writeCache = (v) => { try { v ? localStorage.setItem(CACHE, JSON.stringify(v)) : localStorage.removeItem(CACHE); } catch { /* it is painted again at the next start */ } };

/** Where the window loads a pack's file from (the `theme-data` protocol); `version` makes a changed pack load again. */
function themeUrl(path, version) {
  let base;
  try { base = convertFileSrc(path, 'theme-data'); } catch { base = `theme-data://localhost/${encodeURIComponent(path)}`; }
  return `${base}?v=${version}`;
}

function findTheme(key) {
  for (const pack of packs) for (const theme of pack.themes) if (theme.key === key) return { pack, theme };
  return null;
}

/** What a theme of a pack is called on the Colours button and in the picker: a community pack's says so. */
function themeLabel(pack, theme) {
  const { name } = packThemes([pack]).find((th) => th.key === theme.key);
  return pack.community ? t('Community: {name}', { name }) : name;
}

/** What the window takes from a background: `soft`, the picture drawn small then up to SOFT_WIDTH with smoothing, as a data picture,
 *  and `accent`, the colour it gives (pictureAccent, from the small copy). Each null when the picture cannot be read. */
function readPicture(url) {
  return new Promise((resolve) => {
    const none = { soft: null, accent: null };
    const img = new Image();
    img.crossOrigin = 'anonymous';   // the protocols answer with an open origin; without it the canvas could not be exported
    img.onerror = () => resolve(none);
    img.onload = () => {
      try {
        const ratio = img.naturalHeight / img.naturalWidth;
        const canvas = (w) => Object.assign(document.createElement('canvas'), { width: w, height: Math.max(1, Math.round(w * ratio)) });
        const draw = (c, from) => {
          const ctx = c.getContext('2d');
          ctx.imageSmoothingQuality = 'high';
          ctx.drawImage(from, 0, 0, c.width, c.height);
          return c;
        };
        const small = draw(canvas(SOFT_SMALL), img);
        const accent = pictureAccent(small.getContext('2d').getImageData(0, 0, small.width, small.height).data);
        resolve({ soft: draw(canvas(SOFT_WIDTH), small).toDataURL('image/jpeg', 0.8), accent });
      } catch { resolve(none); }
    };
    img.src = url;
  });
}

/** A theme's colours with the picture's accent added when they name none. */
const withAccent = (colors = {}, accent) => (accent && !colors.accent && !colors['color-accent'] ? { ...colors, accent } : colors);

// ---- the fixed looks' art (games.js LOOKS) -----------------------------------------------------------------------------------------

const LOOK_CACHE = 'lookArt';   // { [look]: { url, css } }: the rule painted last, per look
const readLookCache = () => { try { return JSON.parse(localStorage.getItem(LOOK_CACHE)) || {}; } catch { return {}; } };

function lookTag(look) {
  const id = `look-art-${look}`;
  let tag = document.getElementById(id);
  if (!tag) {
    tag = Object.assign(document.createElement('style'), { id });
    document.head.append(tag);
  }
  return tag;
}

/** Where the window loads a cached SteamGridDB picture from (the `griddb-data` protocol). */
function griddbUrl(file) {
  try { return convertFileSrc(file, 'griddb-data'); } catch { return `griddb-data://localhost/${file}`; }
}

const lookRuns = new Map();   // look -> its paint still running: a game shown twice in a row fetches once

/** Paints look `look`'s art: at once from the rule kept last time, then from the cache griddb.rs keeps (downloaded first when it is not
 *  there). Offline with nothing kept, the look shows no picture, only its colours. */
function paintLook(look) {
  const def = LOOKS[look];
  const art = chosenArt(look);
  if (!def || !art) return Promise.resolve();
  const kept = readLookCache()[look];
  if (kept?.url === art.url && typeof kept.css === 'string') lookTag(look).textContent = kept.css;
  const runKey = ` ${art.url}`;
  if (lookRuns.has(runKey)) return lookRuns.get(runKey);
  const run = (async () => {
    try {
      const sharp = griddbUrl(await api.griddbHero({ url: art.url }));
      const { soft, accent } = await readPicture(sharp);
      const css = themeCss({ colors: def.ownColours ? {} : withAccent({}, accent), art: { sharp, soft }, position: art.position }, look);
      if (chosenArt(look)?.url !== art.url) return;   // the player picked another while this one loaded
      lookTag(look).textContent = css;
      try { localStorage.setItem(LOOK_CACHE, JSON.stringify({ ...readLookCache(), [look]: { url: art.url, css } })); } catch { /* painted again next start */ }
    } catch (e) {
      console.warn('look art', look, e);   // the rule kept last time stays, or no picture
    } finally {
      lookRuns.delete(runKey);
    }
  })();
  lookRuns.set(runKey, run);
  return run;
}

/** Picks a hero ({ url, artist }, null: the look's own) for look `look` and paints it (Settings' background picker). */
export function chooseLookArt(look, hero) {
  setChosenArt(look, hero);
  return paintLook(look);
}

function styleTag() {
  let tag = document.getElementById('user-theme');
  if (!tag) {
    tag = document.createElement('style');
    tag.id = 'user-theme';
    document.head.append(tag);
  }
  return tag;
}

/** Puts the player's look `id` (one of BUILTIN, or 'user' for a pack's) on <html>, unless the shown game has a fixed look. */
function showTheme(id) {
  document.documentElement.dataset.theme = fixedLook ?? id;
}

/** The shown game's look (games.js `look`): a fixed look of theme.css, or null for the player's colours. main.js calls it per game. */
export function setGameLook(look) {
  fixedLook = look || null;
  showTheme(userKey ? 'user' : readBuiltin());
  if (fixedLook) paintLook(fixedLook);
}

function install(css, brand) {
  styleTag().textContent = css;
  showTheme('user');
  setBrandTheme(brand);
}

function uninstall() {
  document.getElementById('user-theme')?.remove();
  showTheme(readBuiltin());
  setBrandTheme(null);
  userKey = '';
  userName = '';
  writeCache(null);
}

/** Paints theme `key` from the list and keeps a copy for the next start. False when the list has no such theme. */
async function paint(key) {
  const found = findTheme(key);
  if (!found) return false;
  const { pack, theme } = found;
  userKey = key;   // at once: the Settings page may draw while the picture is still being made
  userName = themeLabel(pack, theme);
  const url = (file) => themeUrl(file, pack.version);
  const sharp = theme.background ? url(theme.background) : null;
  const { soft, accent } = sharp ? await readPicture(sharp) : { soft: null, accent: null };
  const css = themeCss({ colors: withAccent(theme.colors, accent), art: { sharp, soft }, position: theme.background_position });
  const brand = brandOf(theme, url, themeTargets());
  install(css, brand);
  writeCache({ key, name: userName, version: pack.version, css, brand });
  return true;
}

function labelButton() {
  const b = document.getElementById('theme-btn');
  if (!b) return;
  const say = t('Colours: {name}', { name: userKey ? userName : BUILTIN_NAME[readBuiltin()] });
  b.querySelector('.nav-tip').textContent = say;
  b.setAttribute('aria-label', say);
}

/** At once, with no wait for Rust: the chosen look from what this PC kept. Call again after the rail is drawn (its button is new). */
export function applyTheme() {
  const cached = readCache();
  if (cached && typeof cached.css === 'string') {
    install(cached.css, cached.brand ?? null);
    userKey = cached.key;
    userName = cached.name ?? '';
  } else {
    showTheme(readBuiltin());
  }
  labelButton();
}

/** Asks Rust for the packs and the chosen theme, and makes the window match (a changed pack is painted again, a gone theme drops). */
export async function syncThemes() {
  try {
    const [list, cfg] = await Promise.all([api.listThemes(), api.getConfig()]);
    packs = list.packs;
    const key = cfg.theme || '';
    const found = key ? findTheme(key) : null;
    const cached = readCache();
    const act = syncAction(key, found ? found.pack.version : null, cached, !!userKey);
    if (act === 'keep') { userKey = key; userName = themeLabel(found.pack, found.theme); }
    else if (act === 'paint') await paint(key);
    else if (act === 'drop') uninstall();   // its pack is not there (now): the saved choice stays, so adding the pack again brings it back
  } catch (e) {
    console.warn('themes', e);   // the launcher's own look stays
  }
  labelButton();
}

/** After a pack was added or removed: the list again, and the chosen theme checked against it. */
export const reloadThemes = syncThemes;

export const getPacks = () => packs;
export const currentTheme = () => userKey || readBuiltin();

/** Every look the player can pick, as select options (ui.js): the launcher's own, then the community themes the launcher carries, then
 *  the player's, each kind in a group of its own. */
export function themeOptions() {
  const own = BUILTIN.map((id) => ({ value: id, label: BUILTIN_NAME[id] }));
  const group = { community: t('Community'), player: t('Your theme packs') };
  const label = { community: (name) => t('Community: {name}', { name }), player: (name) => name };
  const theirs = packThemes(packs).map((th) => ({ value: th.key, label: label[th.kind](th.name), group: group[th.kind] }));
  return [...own, ...theirs];
}

/** Picks a look by its value (one of BUILTIN, or a theme key) and puts it everywhere: the window now, the icon and Steam pictures through Rust. */
export function chooseTheme(value) {
  const run = pending.then(() => choose(value));
  pending = run.catch(() => {});   // one pick at a time: a quick second click never writes an older choice over a newer
  return run;
}

async function choose(value) {
  if (BUILTIN.includes(value)) {
    try { localStorage.setItem('theme', value); } catch { /* the choice lasts until the launcher closes */ }
    uninstall();
    showTheme(value);
    await api.setTheme({ theme: '' });
  } else {
    if (!(await paint(value))) return false;
    await api.setTheme({ theme: value });
  }
  labelButton();
  try {
    await api.applyBranding();   // the window icon, the exes and the Steam pictures follow the theme
  } catch (e) {
    toast(t('The new icon is not everywhere yet: {error}', { error: errText(e) }), 'error');
  }
  return true;
}

/** The Colours button: the next look (the launcher's own, then the player's themes). A game with a fixed look has no button. */
export function cycleTheme() {
  if (fixedLook) return Promise.resolve();
  const next = nextTheme(BUILTIN, packs.flatMap((p) => p.themes.map((th) => th.key)), currentTheme());
  return chooseTheme(next).catch((e) => console.warn('theme', e));
}
