// Zonith's What's New: its releases from GitHub (zonith_status `releases`), drawn by release-notes.js.
import { t } from '../i18n.js';
import { store } from '../store.js';
import { busy } from '../zonith-model.js';
import { renderReleaseNotes } from './release-notes.js';

export function render(el, ctx) {
  return renderReleaseNotes(el, ctx, {
    name: 'Zonith',
    status: (s) => s.zonith,
    busy,
    starting: (s) => s.zonithStarting,
    download: () => store.zonithDownload(),
    refresh: () => store.refreshZonith(true),
    notOut: t('Zonith is not out yet. Its patch notes show up here the day it is.'),
  });
}
