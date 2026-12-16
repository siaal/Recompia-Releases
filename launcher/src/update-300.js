// The one-time question for a player whose saved game files are the 2.0.1a build: the 3.0.0 update is the main version now, so
// they are asked for its .nup (or folder). Picking and checking go through the commands Set up uses (pick_package, import_package,
// validate_dump, save_dump); a good 3.0.0 choice is saved and Set up offered again (the game is rebuilt from the new files).
// "Keep 2.0.1a" is remembered per launcher install and launcher version (localStorage), so it comes back once per launcher version.
import { api } from './api.js';
import { t } from './i18n.js';
import { confirm, errCode, errText, toast } from './ui.js';

const KEY = 'update300Notice';
const OLD_BUILD = '201';   // game-build/release_b/dump_hashes.json ids
const NEW_BUILD = '300';
const UNPACK_CANCELLED = 'unpack_cancelled';   // error.rs: the player stopped it, not a failure

/** Asked only for a saved 2.0.1a dump (never none, 3.0.0 or unknown) and not yet answered "keep" under this launcher version. */
export const noticeOwed = (build, answeredVersion, launcherVersion) => build === OLD_BUILD && answeredVersion !== launcherVersion;

const remembered = () => { try { return localStorage.getItem(KEY) || ''; } catch { return ''; } };
const remember = (version) => { try { localStorage.setItem(KEY, version); } catch { /* asked again at the next start */ } };

/** Picks, checks and saves the 3.0.0 files, then offers Set up. False: nothing was saved (cancelled or not usable), so the question stays. */
async function selectNew(store) {
  const path = (await api.pickPackage({ start: null }))?.trim();
  if (!path) return false;
  const s = store.state;
  if (s.setup?.progress?.state === 'running') return toast(t('Setup is running. Pause it first.'), 'error'), false;
  let dir = path;
  if (/\.(nup|nx)$/i.test(path)) {
    try {
      dir = await store.importPackage(path);
    } catch (e) {
      if (errCode(e) !== UNPACK_CANCELLED) toast(errText(e), 'error');
      return false;
    }
  }
  const report = await api.validateDump({ path: dir });
  if (!report.chosen) return toast(report.errors.map((m) => errText(m)).join(' ') || t('Those game files are not usable.'), 'error'), false;
  if (report.build !== NEW_BUILD) return toast(t('These are not the 3.0.0 files.'), 'error'), false;
  await api.saveDump({ path: report.path });
  await store.refresh();
  const again = await confirm({
    title: t('3.0.0 files saved'),
    body: t('The game has to be set up again from them. Your saves and shaders are kept.'),
    ok: t('Set up again'),
    cancel: t('Later'),
  });
  if (again) store.startSetup();
  return true;
}

/** Shows the question when it is owed. Call once the shown game is Recompia (store questionsFree). */
export async function offer300(store) {
  try {
    const version = store.state.app?.version ?? '';
    if (!noticeOwed(await api.savedGameBuild(), remembered(), version)) return;
    for (;;) {
      const select = await confirm({
        title: t('The 3.0.0 update is supported'),
        body: t('The 3.0.0 update is now supported and is the main version. If you have it as a .nup file, select it and the game is set up from it. Otherwise you can keep playing your 2.0.1a files, but future updates expect 3.0.0 and may not install cleanly on a 2.0.1a copy.'),
        ok: t('Select the 3.0.0 file'),
        cancel: t('Keep 2.0.1a'),
      });
      if (!select) return remember(version);
      try {
        if (await selectNew(store)) return;
      } catch (e) {
        toast(errText(e), 'error');
      }
    }
  } catch (e) {
    console.warn('3.0.0 notice', e);
  }
}
