// What the launcher offers, in two levels. A product is one thing a player installs: Recompia (pkp.exe and its shader cache, set up by this
// launcher), Zonith (totk.exe, built by Zonith's own setup, which the launcher downloads and drives: src-tauri/src/zonith*.rs) or Crest (its
// release package, which the launcher downloads, sets up and starts through Crest's own launcher: src-tauri/src/crest*.rs). A game is
// one entry on the rail: a product's way to play, with its own Home, pages and Play button. Recompia has two: Recompia (solo) and
// Recompia: Co-op, which is the same install played together on a co-op save of its own, so it sits under Recompia on the rail and has a
// hero of its own on Recompia's Home. Zonith and Crest have one each.
//
// Product row: { id, name, games, signin }
//   signin   its online account (Cloud Islands, cloud-signin.js) is asked for on the first of its Homes a launcher start shows
//
// Game row: { id, product, name, tab, icon, home, pages, mods, install, look, settings, feature }
//   product  the PRODUCTS id it belongs to (which install, readiness and update it uses)
//   name     the full name, for screen readers and messages ('Recompia' and 'Zonith' are names and stay in English)
//   tab      the short word on its rail entry
//   icon     the rail entry's icon (ui.js icon name), shown when the product has no mark of its own for that game
//   home     the page the game opens on (and the pad's B goes back to)
//   pages    the page ids of main.js PAGES it offers besides the launcher's own, in no particular order (the top bar keeps PAGES' order)
//   mods     whose mod set the Mods page edits: 'profiles' (the global defaults or a singleplayer profile), 'coop' (one co-op group) or
//            null (the game has no Mods page)
//   install  the game that looks after its product's install (Set up, Update, Repair, Builds); another game of the product leads there
//   look     null: the player's colours (theme.css's own looks and theme packs, themes.js), with the Colours button and the theme picker;
//            else the game's own fixed look, theme.css `:root[data-theme="<look>"]` (its art and colours), and no colour choice at all
//   settings the game has game settings in the launcher (settings-schema.js sections, groups and rows not marked `launcher`)
//   feature  { title, text }: a card on the Home of its product's install game that leads to it (Co-op on Recompia's Home); absent: none
//
// The launcher's own pages (LAUNCHER_PAGES) are offered in every game: Settings always holds the launcher-wide sections (language, the
// launcher's options and updates, About), and the shown game's own sections when it has game settings. A section, group or row
// may also name `games: [...]` to be shown in those games only (shownIn). Zonith has no game settings: they live in its own in-game
// menu and totk.ini.
//
// LOOKS: what the launcher knows of each fixed look besides its CSS: its name, and its art: up to four distinct SteamGridDB heroes, the
// first the default (the launcher carries no game art, only these links; griddb.rs downloads one once and keeps it), each with its
// artist (credited in Settings > About) and where the figure sits. Settings > Background offers them to every player, no key needed.
// griddbGame: the game's SteamGridDB id, for the background picker (Settings). ownColours: the look's theme.css block names its colours; without it the accent is taken from the picture (themes-model.js pictureAccent).
// A look that no game uses yet is kept ready here and in theme.css.
// Pure: no DOM and no Tauri, so node scripts/test-games.mjs runs it.
import { t } from './i18n.js';

export const PRODUCTS = [
  { id: 'recompia', name: 'Recompia', games: ['recompia', 'coop'], signin: true },
  { id: 'zonith', name: 'Zonith', games: ['zonith'], signin: false },
  // the release fork has no Crest (FORK.md): its releases are neither immutable nor attested; crest.rs SUPPORTED is false too
];

/** Pages every game offers: the launcher's own. */
export const LAUNCHER_PAGES = ['settings'];

/** A SteamGridDB hero by its CDN name (a .png, its preview a .jpg): a link the launcher fetches on the player's PC, never a file it ships. */
const hero = (id, artist, position) => ({ url: `https://cdn2.steamgriddb.com/hero/${id}.png`, thumb: `https://cdn2.steamgriddb.com/hero_thumb/${id}.jpg`, artist, position });

export const LOOKS = {
  zonith: {
    name: 'Zonith', ownColours: true, griddbGame: 5303117,
    arts: [
      // SteamGridDB heroes 97946 (the figure at about 38% across, its face at about 30% down), 107241, 111594, 130208
      hero('419133b57ea628b183f73a28c5ad7a8c', 'Aquillo', '12% 30%'),
      hero('6d6c5b7c73b3a57198402741c1e92df5', 'bignutty', '70% 40%'),
      hero('892a01fa3246d61bc3cd6d16f01b9d22', 'ABH20', '50% 30%'),
      hero('accd7ab206391c34b874fcb07760f5b7', 'ABH20', '50% 30%'),
    ],
  },
  crest: {
    name: 'Crest', griddbGame: 5501959,
    arts: [
      // SteamGridDB heroes 170097 (the blue-haired lead's face at about 30% across stays in view) and 194244 (the emblem)
      hero('2ae92c49c7bf7541caa804e8c47b28a8', 'Graywolf The 45th', '50% 35%'),
      hero('c383308bc76d43cd3b3209ad751ecb7b', 'Moosecarpone', '50% 50%'),
    ],
  },
};

/** The credit line of a look's art (look-art.js chosenArt) in Settings > About. */
export const lookCredit = (art) => t('Hero art: {artist} on SteamGridDB', { artist: art.artist || '?' });

export const GAMES = [
  {
    id: 'recompia', product: 'recompia', name: 'Recompia', tab: t('Solo'), icon: 'user', home: 'home', mods: 'profiles', install: true,
    look: null, settings: true,
    pages: ['home', 'linkplay', 'mods', 'achievements', 'saveedit', 'news', 'setup'],
  },
  {
    // co-op worlds are hosted and joined from here (worldserver.js); the install itself is Recompia's
    id: 'coop', product: 'recompia', name: t('Recompia: Co-op'), tab: t('Co-op'), icon: 'users', home: 'coop', mods: 'coop', install: false,
    look: null, settings: true,
    feature: { title: t('Play the story together'), text: t('Up to 4 players on a shared persistent world') },
    pages: ['coop', 'mods', 'news'],
  },
  {
    // downloaded, built and started through Zonith's own setup (zonith.rs); nothing of Recompia's install, mods or saves applies
    id: 'zonith', product: 'zonith', name: 'Zonith', tab: 'Zonith', icon: 'gamepad-2', home: 'zonith', mods: null, install: true,
    look: 'zonith', settings: false,
    pages: ['zonith', 'zonith-news'],
  },
];

export const DEFAULT_GAME = GAMES[0].id;

// A stable release (release.yml sets VITE_RECOMPIA_STABLE on a plain v<x.y.z> publish) hides co-op: Recompia: Co-op on the rail and the
// Link Play page, because co-op on game update 3.0.0 is not ready for every player yet. Only the pages go; the code and the install stay.
// launcher.json `show_coop` (config.rs) shows them again for testers. Tester, prerelease and dev builds always show them.
const STABLE_BUILD = import.meta.env?.VITE_RECOMPIA_STABLE === '1';   // ?.: the node tests load this file without Vite
const COOP_GAMES = ['coop'];
const COOP_PAGES = ['linkplay'];

/** At start, before the rail is drawn: takes co-op out of GAMES and PRODUCTS unless this build or launcher.json shows it. */
export function applyCoopShown(showCoop) {
  if (!STABLE_BUILD || showCoop) return;
  for (let i = GAMES.length - 1; i >= 0; i--) if (COOP_GAMES.includes(GAMES[i].id)) GAMES.splice(i, 1);
  for (const g of GAMES) g.pages = g.pages.filter((p) => !COOP_PAGES.includes(p));
  for (const p of PRODUCTS) p.games = p.games.filter((id) => !COOP_GAMES.includes(id));
}

/** The row of a saved choice; anything unknown (an older launcher.json has none) is Recompia. */
export const gameOf = (id) => GAMES.find((g) => g.id === id) ?? GAMES.find((g) => g.id === DEFAULT_GAME);

/** The product row of a game (or of a product id). */
export const productOf = (game) => PRODUCTS.find((p) => p.id === (typeof game === 'string' ? game : game.product));

/** The games of a product, in rail order. */
export const gamesOf = (product) => GAMES.filter((g) => g.product === (typeof product === 'string' ? product : product.id));

/** The game of `game`'s product that looks after its install (Set up, Update): the one to go to for them. */
export const installGameOf = (game) => gamesOf(game.product).find((g) => g.install);

/** The game's product is set up on this launcher's Set up page (Recompia): its first run, its start questions and its update's
 *  finishing are the launcher's to ask. Another product (Zonith) has a setup of its own. */
export const setsUp = (game) => gamesOf(game.product).some((g) => g.pages.includes('setup'));

/** The game offers page `page`: one of its own, or one of the launcher's. */
export const hasPage = (game, page) => game.pages.includes(page) || LAUNCHER_PAGES.includes(page);

/** The player's colour themes apply in the game (it has no fixed look of its own). */
export const themed = (game) => !game.look;

/** The ids of the games `pred` holds for, in rail order (settings-schema.js names its `games` lists with it). */
export const gameIds = (pred) => GAMES.filter(pred).map((g) => g.id);

/** The game a page is shown in: `game` itself when it has the page, else the first game of the same product that does, else any game
 *  that does (null: none). Settings is every game's own: it never moves to another game. */
export const gameForPage = (game, page) => {
  if (hasPage(game, page)) return game;
  return GAMES.find((g) => g.product === game.product && hasPage(g, page)) ?? GAMES.find((g) => hasPage(g, page)) ?? null;
};

/** The next game on the rail from `id`, wrapping (step +1 or -1): the pad's LT and RT. */
export const stepGame = (id, step) => {
  const i = GAMES.findIndex((g) => g.id === id);
  return GAMES[((i < 0 ? 0 : i) + step + GAMES.length) % GAMES.length];
};

/** A settings section, group or row is shown in game `game` (a row or an id): it names no games or names this one, and it is
 *  launcher-wide (`launcher`, itself or `inLauncher` from the section or group around it) or the game has game settings. */
export const shownIn = (item, game, inLauncher = false) => {
  const g = typeof game === 'string' ? gameOf(game) : game;
  return (!item.games || item.games.includes(g.id)) && (inLauncher || !!item.launcher || g.settings);
};
