// Crest's part of the app state: store.state.crest (crest_status with the last crest-progress as `job` and crest-prepare as `prepare`,
// crest-model.js) and store.state.crestStarting (a Crest click is on its way to Rust). It listens to Crest's events itself and changes
// the state through store.patch, so pages read and subscribe as they do for the rest (ctx.on). Started once by main.js.
import { listen } from '@tauri-apps/api/event';
import { api } from './api.js';
import { t } from './i18n.js';
import { errText, toast } from './ui.js';
import { store } from './store.js';
import { prepareEnded } from './crest-model.js';

const set = (patch) => store.patch(patch, 'crest');
const crest = () => store.state.crest ?? {};

async function onProgress(p) {
  set({ crest: { ...crest(), job: p } });
  if (['download', 'unpack'].includes(p.state)) return;
  if (p.state === 'error') toast(p.message || t('The Crest download did not finish'), 'error');
  // a new release may need Set up again: Crest's own launcher says so
  await crestStore.refresh({ check: true });
}

async function onPrepare(p) {
  set({ crest: { ...crest(), prepare: p } });
  if (p.state === 'running') return;
  const say = prepareEnded(p);
  if (say) toast(say.text, say.kind);
  await crestStore.refresh({ check: true });
}

function onGame(p) {
  set({ crest: { ...crest(), running: p.state === 'running' } });
  if (p.state !== 'exited') return;
  if (p.setup) toast(t('Crest needs Set up again for this processor.'), 'error');
  else if (p.message) toast(p.message, 'error');
  if (p.setup) crestStore.refresh({ check: true });
}

/** Runs `fn` as one click: no second one while it is on its way, its error as a toast. */
async function click(fn) {
  if (store.state.crestStarting) return;
  set({ crestStarting: true });
  try {
    await fn();
  } catch (e) {
    toast(errText(e), 'error');
  } finally {
    set({ crestStarting: false });
  }
}

export const crestStore = {
  /** Attaches Crest's listeners, then loads its status (the cached release list first, then GitHub's). */
  async start() {
    store.state.crest = null;
    store.state.crestStarting = false;
    const on = (event, fn) => listen(event, (ev) => fn(ev.payload)).catch((e) => console.error(event, e));
    await Promise.all([on('crest-progress', onProgress), on('crest-prepare', onPrepare), on('crest-game', onGame)]);
    await crestStore.refresh();
    await crestStore.refresh({ refresh: true });
  },

  /** crest_status. refresh: ask GitHub; check: ask Crest's own launcher whether the game is set up. A failure keeps the last status. */
  async refresh({ refresh = false, check = false } = {}) {
    try {
      const c = await api.crestStatus({ refresh, check });
      // an event newer than the answer keeps its progress
      const job = c.job ?? (['download', 'unpack'].includes(crest().job?.state) ? crest().job : null);
      const prepare = c.prepare ?? (crest().prepare?.state === 'running' ? crest().prepare : null);
      set({ crest: { ...c, job, prepare } });
    } catch (e) {
      console.warn('crest_status', e);
    }
  },

  download: () => click(() => api.crestDownload()),
  cancel: () => api.crestCancel().catch((e) => toast(errText(e), 'error')),
  prepare: () => click(() => api.crestPrepare()),
  play: () => click(() => api.crestPlay().catch((e) => {
    crestStore.refresh({ check: true });   // the game's files changed since the last look
    throw e;
  })),

  /** Asks for the game files (`kind`: 'folder' or 'package'), records them and asks Crest's launcher about them. */
  chooseDump: (kind) => click(async () => {
    const start = crest().dump || undefined;
    const path = kind === 'folder' ? await api.pickFolder({ title: t('Choose your game dump folder'), start }) : await api.pickPackage({ start });
    if (!path) return;
    await api.crestSetDump({ path });
    await crestStore.refresh({ check: true });
  }),
};
