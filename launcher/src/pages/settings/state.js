// The Settings page's state: one object every module reads and writes (st), and env(st), the facts about the launcher the schema's
// rows ask for (which rows are on, what a button says). Modules never keep page state of their own; they go through st.
import { store } from '../../store.js';
import { t } from '../../i18n.js';
import { canUpdate, gamePhase, updatePlayable } from '../../action.js';
import { makeSource, sectionsIn } from '../../settings-schema.js';
import { gameOf } from '../../games.js';
import { backupDetail, backupText } from '../backups.js';
import { pickerChannel, pickerVersion } from '../version-picker.js';
import { pickerNote } from '../../version-model.js';
import { getPacks } from '../../themes.js';
import { chosenArt } from '../../look-art.js';

let lastSection = 'display';   // coming back to Settings lands where the player was

export const rememberSection = (id) => { lastSection = id; };

/** The section to open: the one asked for when it is drawn here, else the first (a section remembered from another game, or one a game
 *  hides, cannot be drawn). */
function openingSection(sections, wanted) {
  const ids = sections.map((s) => s.id);
  return ids.includes(wanted) ? wanted : ids[0];
}

/** sections: what this state draws; Settings' own (sectionsIn the game) when absent, a section of its own for a panel (panel.js). */
export function createState({ dump, cfg, dlss, overview, promptIcons, sections }, ctx) {
  const game = gameOf(ctx.game?.id).id;
  const shown = sections ?? sectionsIn(game);
  return {
    game,                 // games.js id: which sections, groups and rows are shown
    sections: shown,      // the sections sectionHtml draws from (st.section is one of them)
    src: makeSource(dump, cfg),
    dlss,
    overview,
    promptIcons,          // pack entry -> image URL for the Button icons preview (prompt-icons.js), null without an icon pack
    gameDir: dump.game_dir,
    sources: [],
    profiles: { active: 'default', profiles: [] },
    playTimes: {},        // profile id -> seconds played (play_time.rs), only the profiles that have one
    repairBackup: null,   // the last repair's backup (name, files), when Undo has something to put back
    backups: null,        // savebackup.rs Status: the settings, how many copies and the newest
    steamBusy: false,
    themeBusy: false,     // a theme pack is being added or removed (themes.js actions)
    steam: null,          // steam.rs Status: Steam found and running, and whether the game and the launcher shortcuts are in it
    section: openingSection(shown, store.state.dlss ? 'graphics' : ctx.section || lastSection),
    customOpen: new Set(),   // choice rows showing their number field although the value is a preset
    unsaved: [],             // edits in the queue, not on disk yet
    importing: false,
    importResult: null,
    checking: false,
    checked: false,
  };
}

export function env(st) {
  const s = store.state;
  const phase = gamePhase(s.game);
  const gameBusy = phase === 'starting' || phase === 'running' || phase === 'finishing';
  const update = s.news.update;
  return {
    gameDir: st.gameDir,
    defaultGameDir: st.overview?.default_game_dir ?? '',
    managed: !!st.overview?.managed,   // readiness.rs Overview: RecompLauncher keeps this install
    gameFiles: st.src.config.dump_dir || s.app?.dump?.path || '',
    version: s.app?.version ?? '',
    gameBusy,
    canSetUp: !!s.app?.dump && !gameBusy && !s.task && !s.starting,
    canPlay: s.app?.readiness?.kind === 'ready' && !gameBusy && (!s.task || updatePlayable(s)) && !s.starting,
    storage: s.storage,
    repack: s.repack,
    taskBusy: !!s.task || s.starting,
    saveSources: st.sources,
    profiles: st.profiles,
    playTimes: st.playTimes,
    repairBackup: st.repairBackup,
    backups: st.backups,
    backupLine: backupText(st.backups),
    steam: st.steam,
    steamBusy: st.steamBusy,
    themePacks: getPacks().filter((p) => !p.community),   // the player's own: the community packs come with the launcher
    themeBusy: st.themeBusy,
    lookArt: st.lookArt ?? { hasKey: false, heroes: [] },   // the background picker (settings/look-art.js)
    lookArtUrl: chosenArt(gameOf(st.game)?.look)?.url ?? '',
    backupDetail: backupDetail(st.backups),
    importing: st.importing,
    importResult: st.importResult,
    promptIcons: st.promptIcons,
    dlssCanFetch: !!st.dlss?.available,
    dlssPresent: !!st.dlss?.present,
    dlssBusy: !!s.dlss,
    canUpdate: canUpdate(s),
    channel: pickerChannel(),
    pickerNote: pickerNote(pickerChannel(), pickerVersion()),
    updating: !!s.update,
    checking: st.checking,
    updateText: st.checking ? t('Checking')
      : update ? t('Version {version} is available', { version: update.tag.replace(/^v/, '') })
      : !st.checked ? ''
      : s.news.releases.length ? t('You have the latest version')
      : t('Could not reach GitHub'),
  };
}
