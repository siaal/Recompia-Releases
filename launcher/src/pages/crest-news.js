// Crest's What's New: its releases from GitHub (crest_status `releases`), drawn by release-notes.js.
import { t } from '../i18n.js';
import { crestStore } from '../crest-store.js';
import { busy } from '../crest-model.js';
import { renderReleaseNotes } from './release-notes.js';

export function render(el, ctx) {
  return renderReleaseNotes(el, ctx, {
    name: 'Crest',
    status: (s) => s.crest,
    busy,
    starting: (s) => s.crestStarting,
    download: () => crestStore.download(),
    refresh: () => crestStore.refresh({ refresh: true }),
    notOut: t('Crest is not out yet. Its patch notes show up here the day it is.'),
  });
}
