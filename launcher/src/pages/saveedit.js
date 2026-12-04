// Save Editor: PokoHex (GPL-3.0, github.com/berichan/PokoHex), a save editor that runs in the page, shown in a frame. It is built into
// the launcher by scripts/build-pokohex.sh (with pokohex/launcher.patch: its host mode, and a build without the game's data); a
// launcher built without it says so. Host mode: PokoHex looks for window.pokohexHost on this window and offers "Load Game save" and
// "Write to Game", which go to the save editor commands (saveedit.rs): the active profile's save in, the edited save back with a
// before-edit backup first. The names and pictures it shows are made once from the player's own game files (saveedit_data.rs) and
// reach it through the pokohex-data protocol, host.gameData.
// A co-op save is picked above the editor (saveedit_coop.rs): only the PC that hosts its next session may edit it, every player's bag
// is offered on the Items tab (host.bags), and the visitors get the changes when they join.
import './saveedit.css';
import { convertFileSrc } from '@tauri-apps/api/core';
import frameCss from './saveedit-frame.css?inline';
import fontCss from '@fontsource-variable/inter/opsz.css?url';
import { api } from '../api.js';
import { t } from '../i18n.js';
import { errText, esc, icon, toast } from '../ui.js';

const FRAME = 'pokohex/index.html';
/** The launcher tokens the frame's stylesheet uses, copied onto the frame's root (a frame does not inherit custom properties). */
const TOKENS = [...new Set([...frameCss.matchAll(/var\((--[\w-]+)/g)].map((m) => m[1]))];

/** Gives the editor in the frame the launcher's look: its stylesheet, its font and the current theme's tokens. */
function dress(frame) {
  const doc = frame.contentDocument;
  if (!doc?.head) return;
  if (!doc.getElementById('launcher-look')) {
    const font = doc.createElement('link');
    font.rel = 'stylesheet';
    font.href = new URL(fontCss, location.href).href;
    const style = doc.createElement('style');
    style.id = 'launcher-look';
    style.textContent = frameCss;
    doc.head.append(font, style);
  }
  const from = getComputedStyle(document.documentElement);
  for (const name of TOKENS) doc.documentElement.style.setProperty(name, from.getPropertyValue(name));
}

/** PokoHex shows a rejected promise's message in its own error bar, so the launcher's words go in an Error. */
const asError = (e) => new Error(errText(e));

/** Where the editor loads the game data from: the pokohex-data protocol (http://pokohex-data.localhost/ on Windows). */
function gameDataUrl() {
  try {
    return convertFileSrc('', 'pokohex-data');
  } catch {
    return 'pokohex-data://localhost/';
  }
}

const host = {
  name: 'Game',
  gameData: null,
  coop: null,   // the co-op save picked above the editor (its id), or null for the active profile's own save
  loaded: null, // the save last read (host.coop then): a write goes there, whatever the picker says by now
  opened: [],   // the bag records of the save last read: [{ path, name }]
  bags() {
    return host.opened;
  },
  async read() {
    try {
      const coop = host.coop;
      const r = await api.saveEditRead({ coop });
      host.loaded = coop;
      host.opened = r.bags;
      return r.files;
    } catch (e) {
      throw asError(e);
    }
  },
  async write(files) {
    try {
      await api.saveEditWrite({ files, coop: host.loaded });
    } catch (e) {
      throw asError(e);
    }
    if (host.loaded) {
      toast(t('The co-op save is written. The other players get the changes when they join its next session.'), 'ok');
      return t('Written. The save as it was is in the edit-backups folder of the co-op save.');
    }
    toast(t('The edited save is written. The save as it was is kept in Settings > Saves > Backups.'), 'ok');
    return t('Written to the game. A backup was made first.');
  },
};

/** The save picker above the editor: the active profile's own save, then each co-op save (only the ones this PC hosts can be picked).
 *  Empty when there is no co-op save: the editor then edits the profile's save as before. */
function pickerHtml(targets) {
  if (!targets.length) return '';
  const opts = [`<option value="">${esc(t('Your own save'))}</option>`].concat(
    targets.map((c) => `<option value="${esc(c.id)}" ${c.host ? '' : 'disabled'} ${c.id === host.coop ? 'selected' : ''}>${esc(
      c.host ? t('Co-op: {name}', { name: c.name }) : t('Co-op: {name} (only {host} can edit it)', { name: c.name, host: c.host_name }),
    )}</option>`),
  );
  return `<div class="saveedit-pick">
    <label for="saveedit-target">${esc(t('Save to edit'))}</label>
    <span class="select"><select id="saveedit-target">${opts.join('')}</select>${icon('chevron-down')}</span>
    <span class="hint">${esc(t('Pick the save, then press Load Game save in the editor. Only the host edits a co-op save, and the others get the changes when they join.'))}</span>
  </div>`;
}

export async function render(el, ctx) {
  const bundled = await fetch(FRAME, { method: 'HEAD' }).then((r) => r.ok).catch(() => false);
  if (!bundled) {
    el.innerHTML = `<div class="page">
      <h1>${esc(t('Save Editor'))}</h1>
      <div class="banner">${icon('info')}<div>${esc(t('This launcher was built without the save editor. Build it with scripts/build-pokohex.sh, then build the launcher again.'))}</div></div>
    </div>`;
    return undefined;
  }
  let gone = false;
  let themes = null;

  const showEditor = async () => {
    host.gameData = gameDataUrl();
    host.coop = host.loaded = null;
    host.opened = [];
    window.pokohexHost = host;
    const targets = await api.saveEditCoopTargets().catch(() => []);
    if (gone) return;
    // a pad moves through the editor as through the page (gamepad-nav.js, data-pad-frame)
    el.innerHTML = `<div class="page saveedit-page">
      ${pickerHtml(targets)}
      <div class="saveedit-sheet glass"><iframe class="saveedit-frame" data-pad-frame src="${FRAME}" title="${esc(t('Save Editor'))}"></iframe></div>
    </div>`;
    el.querySelector('#saveedit-target')?.addEventListener('change', (e) => {
      host.coop = e.target.value || null;
    });
    const frame = el.querySelector('iframe');
    frame.addEventListener('load', () => dress(frame));
    // the colours button changes data-theme on the launcher's root: the frame follows
    themes = new MutationObserver(() => dress(frame));
    themes.observe(document.documentElement, { attributes: true, attributeFilter: ['data-theme'] });
  };

  ctx.on((s, why) => {
    const bar = el.querySelector('#saveedit-bar');
    if (bar && why === 'saveedit' && s.saveEditData?.total) bar.value = (100 * s.saveEditData.done) / s.saveEditData.total;
  });

  // The names and pictures are made from the game files the first time (a few seconds), and again after the game files change.
  const prepare = async () => {
    el.innerHTML = `<div class="page saveedit-page">
      <h1>${esc(t('Save Editor'))}</h1>
      <div class="banner">${icon('info')}<div>
        <p>${esc(t("Making the editor's names and pictures from your game files. This happens once."))}</p>
        <progress max="100" id="saveedit-bar"></progress>
      </div></div>
    </div>`;
    try {
      await api.saveEditPrepare();
    } catch (e) {
      if (gone) return;
      el.innerHTML = `<div class="page saveedit-page">
        <h1>${esc(t('Save Editor'))}</h1>
        <div class="banner danger">${icon('circle-x')}<div>${esc(errText(e))}</div></div>
        <button class="btn" id="saveedit-retry">${esc(t('Try again'))}</button>
      </div>`;
      el.querySelector('#saveedit-retry').addEventListener('click', prepare);
      return;
    }
    if (!gone) showEditor();
  };

  if (await api.saveEditDataReady()) showEditor();
  else prepare();
  return () => {
    gone = true;
    themes?.disconnect();
    if (window.pokohexHost === host) delete window.pokohexHost;
  };
}
