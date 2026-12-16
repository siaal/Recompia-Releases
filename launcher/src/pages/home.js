// Home: one button that does the next right thing, the channel and version beside it, what went wrong if anything did, and the newest
// releases.
import './home.css';
import { brandImg } from '../branding.js';
import { gameOf, gamesOf, hasPage } from '../games.js';
import { api } from '../api.js';
import { num, t } from '../i18n.js';
import { fromBackend } from '../backend-text.js';
import { errText, esc, icon, toast } from '../ui.js';
import { store } from '../store.js';
import { canCancelUpdate, canUpdate, gamePhase, primaryAction, updatePlayable } from '../action.js';
import { readIni, viewOf } from '../linkplay-model.js';
import { onlineOn, setOnline } from '../online.js';
import { chip as accountChipOf } from '../cloud-signin-model.js';
import { readAccount } from '../cloud-signin.js';
import { reloadThemes } from '../themes.js';
import { formatDate, highlights, parseReleaseName } from '../markdown.js';
import { playTimeLine } from '../play-time-model.js';
import { loadPicker, onPicker, onPickerChange, pickerHtml } from './version-picker.js';

const REPORT_LABEL = {
  'pkp_crash.txt': t('Crash report'),
  'pkp_freeze.txt': t('Freeze report'),
  'pkp_fatal.txt': t('Error report'),
  'pkp.log': t('Game log'),
};
const CARDS = 2;   // beside the co-op card; home.css shows fewer where they do not fit
const CARD_LINES = 1;   // one highlight, clamped: two half-cut bullets read as broken text

// Game status has no run id, so a dismissed crash is forgotten when the next run starts, on whatever page that happens.
let crashDismissed = false;
store.subscribe((s) => {
  if (s.game?.state !== 'exited') crashDismissed = false;
});

function releaseCard(r) {
  const { version, build } = parseReleaseName(r.name, r.tag);
  const date = formatDate(r.date);
  const lines = highlights(r.body, CARD_LINES);
  return `<button class="release glass hover" data-tag="${esc(r.tag)}">
    <span class="release-head">
      <span class="release-title clip"><strong>${esc(version)}</strong>${build ? ` ${esc(build)}` : ''}${r.prerelease ? ` <span class="note-mark">${esc(t('Experimental'))}</span>` : ''}</span>
      ${date ? `<time>${esc(date)}</time>` : ''}
    </span>
    ${lines.map((l) => `<span class="release-line">${esc(l)}</span>`).join('')}
  </button>`;
}

// A mod can be what stopped the game: one start without mods tells, and leaves the mods as they are.
const withoutModsButton = (s) =>
  `<button class="btn sm" data-act="play-without-mods" ${s.app?.readiness?.kind === 'ready' && !s.starting ? '' : 'disabled'} title="${esc(t('Starts the game once without mods. Your mods and their settings stay as they are.'))}">${icon('play')}${esc(t('Start without mods'))}</button>`;

function crashCard(game, s) {
  const files = (game.files ?? []).filter((f) => f.fresh || f.name === 'pkp.log');
  return `<div class="home-card glass strong" role="alert">
    <div class="home-card-head">
      ${icon('circle-alert')}<h2>${esc(t('The game stopped unexpectedly'))}</h2>
      <button class="btn quiet sm icon-only" data-act="dismiss" aria-label="${esc(t('Dismiss'))}" title="${esc(t('Dismiss'))}">${icon('x')}</button>
    </div>
    <p class="selectable">${esc(fromBackend(game.message))}</p>
    <div class="cluster">${files.map((f) => `<button class="btn sm" data-open="${esc(f.name)}" title="${esc(f.name)}">${icon('file-text')}${esc(REPORT_LABEL[f.name] ?? f.name)}</button>`).join('')}${withoutModsButton(s)}</div>
  </div>`;
}

const updateErrorCard = (s) => `<div class="home-card glass strong" role="alert">
    <div class="home-card-head">${icon('circle-alert')}<h2>${esc(t('The update did not finish'))}</h2></div>
    <p class="selectable">${esc(s.updateError)}</p>
    <div class="cluster"><button class="btn sm" data-act="update" ${canUpdate(s) ? '' : 'disabled'}>${icon('refresh-cw')}${esc(t('Try again'))}</button></div>
  </div>`;

const repackMessage = (r) => {
  const what = r.kind === 'expand' ? t('Unpacking shader files') : t('Packing shader files');
  return r.total ? t('{what}: {done} of {total}', { what, done: num(r.done), total: num(r.total) }) : `${what}...`;
};

const QUIET = new Set(['ready', 'no_files', 'setup', 'resume']);
const LINK_PLAY_LABEL = { off: t('Off'), lan: t('Same network'), internet: t('Internet') };
const DISCORD_URL = 'https://discord.gg/VyRcUUQNKH';

export function render(el, ctx) {
  el.innerHTML = `<div class="page home hero-page">
    <section class="hero">
      <h1 class="hero-title">${brandImg('logo', 'class="hero-logo" alt="Recompia"')}</h1>
      <div class="hero-actions">
        <button class="btn primary play" id="primary" data-hero-play></button>
        <button class="btn big on-art" id="update" data-act="update" hidden>${icon('download')}${esc(t('Update'))}</button>
        <div class="hero-version" id="version" role="group" aria-label="${esc(t('Update channel'))}"></div>
      </div>
      <p class="home-detail" id="detail" hidden></p>
      <div class="home-task glass strong" id="task" hidden>
        <span class="msg clip" id="task-msg"></span>
        <span class="pct num" id="task-pct"></span>
        <progress max="100" id="task-bar"></progress>
        <button class="btn sm" id="task-stop"></button>
        <p class="note" id="task-note" hidden></p>
      </div>
      <div class="hero-chips" id="link"></div>
      <div class="home-notices" id="notices"></div>
    </section>
    <section class="home-feature" aria-label="${esc(t('More to play'))}">
      ${gamesOf(ctx.game.product).filter((g) => g.feature && g.id !== ctx.game.id).map((g) => `<button class="feature-card ${g.id}-card" data-act="feature" data-game="${g.id}" aria-label="${esc(g.name)}">
        <span class="feature-art" aria-hidden="true"></span>
        ${brandImg('logo', 'class="feature-logo" alt=""', g.id)}
        <span class="feature-text"><strong>${esc(g.feature.title)}</strong><span>${esc(g.feature.text)}</span></span>
        <span class="feature-go">${icon('chevron-right')}</span>
      </button>`).join('')}
      <div class="home-news" id="news" aria-label="${esc(t('Newest releases'))}"></div>
    </section>
  </div>`;

  const part = (id) => el.querySelector(`#${id}`);
  // events arrive many times a second: a part is rewritten only when it changed, so focus and hover stay
  const patch = (node, html) => {
    if (node.dataset.html !== html) {
      node.innerHTML = html;
      node.dataset.html = html;
    }
  };

  function drawTask(s) {
    const box = part('task');
    const kind = s.task?.kind;
    box.hidden = !['update', 'setup', 'repack'].includes(kind);
    if (box.hidden) return;
    const update = kind === 'update';
    const msg = update ? s.task.label
      : kind === 'repack' ? repackMessage(s.repack)
      : fromBackend(s.setup.progress.message) || s.task.label;
    const stop = part('task-stop');
    part('task-msg').textContent = msg;
    part('task-msg').title = msg;
    part('task-pct').textContent = s.task.pct === null ? '' : `${s.task.pct}%`;
    if (s.task.pct === null) part('task-bar').removeAttribute('value');
    else part('task-bar').value = s.task.pct;
    stop.dataset.act = update ? 'cancel' : kind === 'repack' ? 'stop-repack' : 'pause';
    patch(stop, update ? `${icon('x')}${esc(t('Cancel'))}` : kind === 'repack' ? `${icon('square')}${esc(t('Stop'))}` : `${icon('pause')}${esc(t('Pause'))}`);
    stop.hidden = update && !canCancelUpdate(s);
    // the update prepares the game code beside the installed one (update.rs): say Play still works and when the swap comes
    const note = part('task-note');
    note.textContent = update && updatePlayable(s) ? t('You can play while the update is prepared. It is installed once the game is closed.') : '';
    note.hidden = !note.textContent;
  }

  function draw(s) {
    const a = primaryAction(s);
    const button = part('primary');
    patch(button, `${icon(a.icon, a.busy ? 'spin' : '')}${esc(a.label)}`);
    button.disabled = a.disabled;
    button.dataset.heroPlay = a.run ?? '';   // the pad's Start presses it only when it plays (main.js)
    button.setAttribute('aria-busy', a.busy);

    const update = part('update');
    update.hidden = !canUpdate(s);
    update.title = s.news.update ? t('Update to {version}', { version: parseReleaseName(s.news.update.name, s.news.update.tag).version }) : '';

    const ready = s.app?.readiness;
    // the button already says what no_files/setup/resume need; the detail only explains a problem
    const showDetail = ready && !QUIET.has(ready.kind) && !a.busy && gamePhase(s.game) !== 'running';
    const detail = part('detail');
    detail.textContent = showDetail ? fromBackend(ready.detail) : s.app ? '' : s.loadError ?? '';
    detail.title = detail.textContent;
    detail.hidden = !detail.textContent;

    patch(part('version'), pickerHtml('on-art'));   // the channel and version dropdowns (version-picker.js)

    drawTask(s);

    const crashed = s.game?.state === 'exited' && s.game.crashed && !crashDismissed;
    patch(part('notices'), (s.updateError ? updateErrorCard(s) : '') + (crashed ? crashCard(s.game, s) : ''));
    el.firstElementChild.classList.toggle('noticed', !!(crashed || s.updateError));

    patch(part('news'), s.news.releases.slice(0, CARDS).map(releaseCard).join(''));
  }

  el.addEventListener('click', (e) => {
    const t = e.target.closest('button');
    if (!t || t.disabled) return;
    if (t.id === 'primary') store.perform(primaryAction(store.state).run, ctx.go);
    if (t.id === 'link-chip') ctx.go('linkplay');
    if (t.id === 'discord-chip') api.openLink({ url: DISCORD_URL }).catch((err) => toast(errText(err), 'error'));
    if (t.id === 'online-chip') toggleOnline();
    if (t.id === 'account-chip') ctx.go('welcome', { from: 'chip' });   // the sign-in screen the launcher starts on (pages/welcome.js)
    if (t.dataset.tag) ctx.go('news', { tag: t.dataset.tag });
    if (t.dataset.open) api.openGameFile({ name: t.dataset.open }).catch((err) => toast(errText(err), 'error'));
    switch (t.dataset.act) {
      case 'update': return store.installUpdate();
      case 'feature': return ctx.chooseGame(gameOf(t.dataset.game).id);   // another game of the product (games.js `feature`): the rail switches with it
      case 'cancel': return store.cancelUpdate();
      case 'pause': return store.pauseSetup();
      case 'stop-repack': return store.cancelRepack();
      case 'play-without-mods': return store.play({ withoutMods: true });
      case 'dismiss':
        crashDismissed = true;
        return draw(store.state);
    }
  });

  // a settings file that cannot be read just leaves the chip out
  let linkChip = '';
  let profileChip = '';
  let timeChip = '';
  let onlineChip = '';
  let accountChip = '';
  const discordChip = `<button class="chip on-art" id="discord-chip">${icon('globe')}Discord</button>`;
  const drawChips = () => { part('link').innerHTML = onlineChip + accountChip + profileChip + timeChip + linkChip + discordChip; };
  // online presence (online.js): first among the chips so it is seen; one click switches it, the same key as Settings > Game and the
  // game's own Settings (Online tab), so a change made in the game shows here the next time Home is drawn
  const drawOnline = (on) => {
    onlineChip = `<button class="chip on-art ${on ? 'ok' : ''}" id="online-chip" aria-pressed="${on}" title="${esc(t('Share that I am online'))}">${
      icon(on ? 'user-check' : 'eye-off')}${esc(on ? t('Online: shown') : t('Online: hidden'))}</button>`;
    drawChips();
  };
  let online = false;
  async function toggleOnline() {
    try {
      await setOnline(!online);
      online = !online;
      drawOnline(online);
      toast(online ? t('You will show as online while you play') : t('You no longer show as online'), 'ok');
    } catch (err) {
      toast(errText(err), 'error');
    }
  }
  // the online account (cloud-signin.js): shown only while Cloud Islands are switched on (Settings > Game > Online); it opens the sign-in
  // screen. It is the playing profile's: read again after a pick below (Settings' Profiles list draws Home anew on the way back)
  const drawAccount = (st) => { accountChip = accountChipOf(st, icon); drawChips(); };
  drawChips();
  readAccount().then(drawAccount);
  api.readSettings().then((data) => {
    if (hasPage(ctx.game, 'linkplay')) linkChip = `<button class="chip on-art" id="link-chip">${icon('link')}${esc(t('Link Play: {mode}', { mode: LINK_PLAY_LABEL[viewOf(readIni(data.pkp))] }))}</button>`;
    online = onlineOn(data.pkp);
    drawOnline(online);
  }).catch((e) => console.warn('read_settings', e));
  // with more than one profile the player picks who plays here; the choice is the Settings > Saves list
  const profileSelect = (list, busy) => `<select class="chip on-art" id="profile-pick" aria-label="${esc(t('Profile'))}" ${busy ? 'disabled' : ''}>${
    list.profiles.map((p) => `<option value="${esc(p.id)}" ${p.id === list.active ? 'selected' : ''}>${esc(t('Profile: {name}', { name: p.name }))}</option>`).join('')}</select>`;
  // the play time is the active profile's save's, as the game counted it; a save not played since that count began shows none
  const loadProfiles = () => Promise.all([api.profilesList(), api.profilesPlayTime().catch(() => ({}))]).then(([list, times]) => {
    profileChip = list.profiles.length > 1 ? profileSelect(list, ['starting', 'running', 'finishing'].includes(gamePhase(store.state.game))) : '';
    const played = playTimeLine(times, list.active);
    timeChip = played ? `<span class="chip on-art">${icon('clock')}${esc(played)}</span>` : '';
    drawChips();
  }).catch((e) => console.warn('profiles_list', e));
  loadProfiles();
  // the game writes its play time while it runs: read it again once the game has ended (the profile pick is enabled again then too)
  let lastPhase = gamePhase(store.state.game);
  ctx.on((s) => {
    const phase = gamePhase(s.game);
    if (phase === lastPhase) return;
    if (lastPhase === 'running' || lastPhase === 'finishing') loadProfiles();
    lastPhase = phase;
  });
  el.addEventListener('change', async (e) => {
    if (onPickerChange(e.target)) return;
    if (e.target.id !== 'profile-pick') return;
    try {
      await api.profileSelect({ id: e.target.value });
      await reloadThemes();   // the theme is the player's (config.rs PLAYER_FIELDS)
    } catch (err) {
      toast(errText(err), 'error');
    }
    loadProfiles();
    readAccount().then(drawAccount);   // each player has their own sign-in (cloud_account.rs device_dir)
  });

  ctx.on(draw);
  draw(store.state);
  const offPicker = onPicker(() => draw(store.state));
  loadPicker();
  return offPicker;
}
