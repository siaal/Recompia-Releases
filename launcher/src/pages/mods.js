// Mods: the player's Modtopia mods (Installed) and the community mod hub's list (Browse: listed without review, so every card's
// warnings and the review notice are shown, and installing asks with all of them). The core behind them, the trust rule and the
// hook plan are in Rust (mods.rs, mods_catalog.rs, mods_install.rs); what a row or a card says and the questions are ../mods-model.js.
// Every change answers with the new list, which is drawn whole; the plan it wrote may need Set up again, which the store's readiness
// says (kind 'mods') and this page offers with the same Set up as Home. A mod or setting the launcher keeps on (mods_lock.rs, Community
// Achievements and its sharing) shows locked, with Unlock behind its question and Lock to keep it on again. Browse opens first; an
// installed mod shows as one collapsed line (name, switch, chips) and opens to its description, settings and actions.
// In Recompia: Co-op (games.js `mods: 'coop'`) the page edits one co-op group's set only: no Browse, no install, order or remove (the
// mods folder is the install's, looked after from Recompia), and never the global defaults.
// Native mods (both games) are Recompia's own gameplay mods: Settings > Gameplay's rows, drawn and saved by the Settings page's own panel
// (settings/panel.js, settings-schema.js NATIVE_MODS) in a part of their own. They are the active player's keys, so the scope picker
// above the other mods never applies to them.
import './mods.css';
import { api } from '../api.js';
import { t } from '../i18n.js';
import { fromBackend } from '../backend-text.js';
import { confirm, errText, esc, field, icon, row, segmented, select, slider, toast, toggle } from '../ui.js';
import { store } from '../store.js';
import { gamePhase } from '../action.js';
import { modLine, modState, sharingText } from '../achievements-model.js';
import { allowQuestion, availableTags, badges, byLine, canMove, cardAction, cardSummary, detailsView, hostsLine, installQuestion, isSlider, keepScope, lockAction, modsTabs, nativeLine, nextVote, openingTab, ratingState, reviewNotice, runsCode, scopeArgs, scopeBadge, scopeOf, scopeOptions, settingValue, tagLabel, unlockQuestion } from '../mods-model.js';
import { NATIVE_MODS } from '../settings-schema.js';
import { mountPanel } from './settings/panel.js';

const gameActive = (s) => ['starting', 'running', 'finishing'].includes(gamePhase(s.game));

const chip = (b) => `<span class="chip ${b.kind}">${esc(b.text)}</span>`;
const linkButton = (url, label, ic = 'external-link') => (url ? `<button class="btn quiet sm" data-act="link" data-url="${esc(url)}">${icon(ic)}${esc(label)}</button>` : '');
const questionHtml = (q) => q.lines.map((l) => `<p>${esc(l)}</p>`).join('');

export async function render(el, ctx) {
  const kind = ctx.game?.mods ?? 'profiles';   // whose sets the scope picks from: 'profiles' or 'coop'
  const coop = kind === 'coop';
  let tab = openingTab(kind, ctx.tab);
  let native = null;      // the Native mods panel (settings/panel.js), made the first time its tab opens
  let nativeLoading = false;
  let nativeError = '';
  let left = false;       // the page was left: a panel still on its way is put away at once
  const open = new Set(); // ids of the installed mods shown opened (kept across redraws)
  let view = null;        // mods_list
  let scopes = null;      // [{ id, name }]: the singleplayer profiles, or the co-op groups
  let scope = ctx.scope ?? null;   // editor scope: a profile or group id (the co-op Home opens a save's); null = global defaults. Never changes the profile used by Play
  const inherit = coop ? t('Same as Solo') : t('Use global');   // a co-op save's unchanged mods follow the Solo set
  let listError = '';
  let catalog = null;     // mods_catalog
  let catalogError = '';
  let activeTag = '';       // Browse category filter ('' = All)
  let ratings = null;     // mods_ratings: { available, counts, mine, offline }; null until read (or when it could not be)
  let rating = false;     // a vote is on its way
  let busy = false;      // a change or an install is on its way: every control waits
  const profileBusy = (s) => busy || gameActive(s) || s.starting || !!s.task;
  let autoUpdate = false; // launcher.json mods_auto_update (the switch for the hub's updates)

  el.innerHTML = `<div class="page mods">
    <div class="mods-head">
      <h1>${esc(t('Mods'))}</h1>
      ${segmented('mods-tab', modsTabs(kind), tab, { label: t('Mods') })}
    </div>
    <div class="mods-part" id="mods-banners"></div>
    <div class="mods-part" id="mods-prefs"></div>
    <div class="mods-part" id="mods-body"></div>
    <div class="mods-part set mods-native" id="mods-native" hidden>
      <div class="cluster mods-native-head"><p class="faint mods-note grow" id="mods-native-note">${esc(nativeLine(null))}</p><span class="set-saved" id="set-saved" role="status"></span></div>
      <div class="set-body" id="set-body"></div>
    </div>
  </div>`;
  const part = (id) => el.querySelector(`#${id}`);

  // --- what is on the page

  function bannersHtml() {
    const s = store.state;
    const out = [];
    if (s.app?.readiness?.kind === 'mods') {
      out.push(`<div class="banner warn">${icon('triangle-alert')}<div class="grow">${esc(fromBackend(s.app.readiness.detail))}</div>
        <button class="btn sm" data-act="setup" ${s.task || s.starting ? 'disabled' : ''}>${icon('wrench')}${esc(t('Set up again'))}</button></div>`);
    }
    if (gameActive(s) && tab !== 'native') out.push(`<div class="banner info">${icon('info')}<div class="grow">${esc(t('Close the game to change your mods.'))}</div></div>`);
    return out.join('');
  }

  /** The launcher's own preference for the hub's mods (the update itself runs at launcher start, mods_update.rs). */
  function prefsHtml() {
    if (tab !== 'installed') return '';
    if (coop && !scopes?.length) return '';
    const pick = scopes ? row(coop ? t('Mods for') : t('Settings for'), select('mods-scope', scopeOptions(kind, scopes),
      scope ?? '', { label: coop ? t('Mods for') : t('Settings for'), disabled: profileBusy(store.state) })) : '';
    const note = coop ? `<p class="faint mods-note">${esc(t('Every player in a co-op save needs the same gameplay mods on, or they cannot join each other. Mods you leave on Same as Solo follow your Solo mods. Install and remove mods under Solo.'))}</p>` : '';
    return `<div class="mods-pref glass">${pick}${note}${!scope && !coop ? `${row(t('Update mods by themselves'), toggle('mods-auto-update', autoUpdate, { label: t('Update mods by themselves') }))}
      <p class="faint mods-note">${esc(t('Once each time the launcher starts, from the mod hub. Mods you switched off stay off.'))}</p>` : ''}</div>`;
  }

  /** Unlock or Lock for a row the launcher locks (what: 'mod' or 'sharing'); '' for any other. */
  function lockButton(x, what) {
    const act = lockAction(x);
    if (!act) return '';
    const text = act === 'unlock' ? t('Unlock') : t('Lock');
    return `<button class="btn quiet sm" data-act="${act}" data-id="${what}" ${busy ? 'disabled' : ''}>${icon(act === 'unlock' ? 'lock-open' : 'lock')}${esc(text)}</button>`;
  }

  function settingControl(m, s, i, mi) {
    const id = `mod-${mi}-set-${i}`;
    const attrs = `data-mod="${esc(m.id)}" data-key="${esc(s.key)}"`;
    const opts = { label: s.label, disabled: busy || s.locked };
    let html;
    if (s.kind === 'bool') html = toggle(id, s.number !== 0, opts);
    else if (s.kind === 'choice') html = select(id, s.choices.map((c, k) => [String(k), c]), String(s.number), opts);
    else if (isSlider(s)) html = slider(id, s.min, s.max, s.number, { ...opts, step: s.step > 0 ? s.step : 'any' });
    else html = field(id, s.text, '', { ...opts, mono: s.kind === 'key' });
    // the data attributes go on the control itself, so a change event names its mod and setting
    html = html.replace(`id="${id}"`, `id="${id}" ${attrs}`) + lockButton(s, 'sharing');
    if (scope) html += `<button class="btn quiet sm" data-act="setting-inheritance" data-id="${esc(m.id)}" data-key="${esc(s.key)}" ${busy || s.locked ? 'disabled' : ''}>${esc(s.overridden ? inherit : t('Override'))}</button>`;
    let label = s.restart ? `${s.label} ${t('(after a restart of the game)')}` : s.label;
    if (scope) label += ` · ${s.overridden ? t('Override') : t('Inherited')}`;
    return row(label, html);
  }

  /** For the Community Achievements mod: what its state means for the Achievements page, and what sharing sends. */
  function achievementsHtml(m) {
    if (m.id !== view.achievements_mod) return '';
    return `<p class="mod-desc">${esc(modLine(modState(view, m.id)))}</p><p class="faint mods-note">${esc(sharingText())}</p>`;
  }

  function modHtml(m, mi, list) {
    const opened = open.has(m.id);
    // the core's word on a mod that is simply switched off ("switched off") repeats its switch: shown only for a broken mod or one meant to load
    const msg = m.message && (m.state === 'error' || m.enabled) ? `<div class="banner ${m.state === 'error' ? 'danger' : 'warn'} mod-msg">${icon(m.state === 'error' ? 'circle-x' : 'circle-alert')}<div class="grow selectable">${esc(m.message)}</div></div>` : '';
    const sets = m.settings.length ? `<div class="mod-settings">${m.settings.map((s, i) => settingControl(m, s, i, mi)).join('')}</div>` : '';
    const enabled = scope ? select(`mod-on-${mi}`, [['inherit', `${inherit} (${m.global_enabled ? t('On') : t('Off')})`], ['on', t('On')], ['off', t('Off')]],
      m.enabled_override == null ? 'inherit' : m.enabled_override ? 'on' : 'off', { label: t('{name} on', { name: m.name || m.id }), disabled: busy || m.locked })
      .replace('<select ', `<select data-enabled="${esc(m.id)}" `)
      : toggle(`mod-on-${mi}`, m.enabled, { label: t('{name} on', { name: m.name || m.id }), disabled: busy || (m.locked && m.enabled) }).replace(`id="mod-on-${mi}"`, `id="mod-on-${mi}" data-on="${esc(m.id)}"`);
    const lock = m.locked ? `<p class="faint mods-note">${esc(t('Locked: the launcher keeps it on, so your achievements and stats are recorded. Unlock it to switch it off or remove it.'))}</p>` : '';
    const name = m.name || m.id;
    return `<section class="mod glass ${opened ? 'open' : ''}" data-id="${esc(m.id)}">
      <div class="mod-head">
        <button class="mod-fold grow" data-act="fold" data-id="${esc(m.id)}" aria-expanded="${opened}" aria-label="${esc(opened ? t('Hide {name}', { name }) : t('Show {name}', { name }))}">
          ${icon(opened ? 'chevron-down' : 'chevron-right')}
          <span class="grow">
            <span class="mod-name"><span class="clip">${esc(name)}</span> <span class="faint num">${esc(m.version)}</span></span>
            <span class="mod-by">${esc(byLine(m))}</span>
          </span>
        </button>
        ${enabled}
      </div>
      <div class="cluster">${badges(m).map(chip).join('')}${(m.tags || []).map((tag) => chip({ text: tagLabel(tag), kind: '' })).join('')}</div>
      ${msg}
      ${opened ? `${m.description ? `<p class="mod-desc">${esc(m.description)}</p>` : ''}
      ${achievementsHtml(m)}
      ${lock}
      ${sets}
      <div class="cluster mod-actions">
        ${!scope ? `<button class="btn quiet sm" data-act="up" data-id="${esc(m.id)}" aria-label="${esc(t('Load {name} earlier', { name: m.name || m.id }))}" ${canMove(list, mi, -1) && !busy ? '' : 'disabled'}>${icon('arrow-up')}${esc(t('Earlier'))}</button>
        <button class="btn quiet sm" data-act="down" data-id="${esc(m.id)}" aria-label="${esc(t('Load {name} later', { name: m.name || m.id }))}" ${canMove(list, mi, 1) && !busy ? '' : 'disabled'}>${icon('arrow-down')}${esc(t('Later'))}</button>` : ''}
        <span class="grow"></span>
        ${lockButton(m, 'mod')}
        ${!scope ? `<button class="btn quiet sm" data-act="remove" data-id="${esc(m.id)}" ${busy || m.locked ? 'disabled' : ''}>${icon('trash-2')}${esc(t('Remove'))}</button>` : ''}
      </div>` : ''}
    </section>`;
  }

  function installedHtml() {
    const folder = `<div class="cluster"><button class="btn sm" data-act="folder">${icon('folder-open')}${esc(t('Open mods folder'))}</button></div>`;
    if (listError) return `<div class="banner danger">${icon('circle-x')}<div class="grow selectable">${esc(listError)}</div><button class="btn sm" data-act="reload">${esc(t('Try again'))}</button></div>${folder}`;
    if (coop && scopes && !scopes.length) {
      return `<div class="empty glass">${icon('users')}<strong>${esc(t('No co-op saves yet'))}</strong>
        <span>${esc(t('Make a co-op save on Home: each one has its own mods.'))}</span></div>`;
    }
    if (!view) return `<div class="empty">${icon('loader-circle', 'spin')}</div>`;
    if (!view.mods.length) {
      return `<div class="empty glass">${icon('puzzle')}<strong>${esc(t('No mods yet'))}</strong>
        <span>${esc(t('Find mods under Browse, or put them into the mods folder.'))}</span></div>${folder}`;
    }
    const order = view.mods.length > 1 ? `<p class="faint mods-note">${esc(t('Mods load from the top down: on the same game file, the one further down wins.'))}</p>` : '';
    return `${order}${view.mods.map((m, i) => modHtml(m, i, view.mods)).join('')}${folder}`;
  }

  /** One card of Browse; `i` is its place in the list (a mod with no release yet has no id, and one repo may list several mods). */
  function cardHtml(c, i) {
    const act = cardAction(c);
    const dis = busy ? 'disabled' : '';
    const button = {
      install: `<button class="btn primary sm" data-act="install" data-id="${i}" ${dis}>${icon('download')}${esc(t('Install'))}</button>`,
      update: `<button class="btn primary sm" data-act="install" data-id="${i}" ${dis}>${icon('download')}${esc(t('Update to {version}', { version: c.version }))}</button>`,
      installed: `<span class="chip ok">${icon('check')}${esc(t('Installed'))}</span>`,
      soon: `<span class="chip">${esc(t('Coming soon'))}</span>`,
    }[act];
    const chips = c.soon ? [] : [scopeBadge(c)];
    if (runsCode(c)) chips.push({ text: t('Runs code on your PC'), kind: 'warn' });
    if (c.network.length || c.warnings.includes('network')) chips.push({ text: t('Goes online'), kind: '' });
    const tagButtons = c.soon ? '' : (c.tags || []).map((tag) => `<button class="btn quiet sm mod-tag ${activeTag === tag ? 'on' : ''}" data-act="tag" data-tag="${esc(tag)}">${esc(tagLabel(tag))}</button>`).join('');
    const summary = cardSummary(c);
    const r = ratingState(c, ratings);
    const thumb = (vote, ic, n, label) => `<button class="btn quiet sm mod-vote ${r.mine === vote ? 'on' : ''}" data-act="rate" data-id="${i}" data-vote="${vote}"
        aria-pressed="${r.mine === vote}" title="${esc(label)}" aria-label="${esc(label)}" ${rating ? 'disabled' : ''}>${icon(ic)}<span class="num">${n}</span></button>`;
    const votes = r ? thumb(1, 'thumbs-up', r.up, t('Thumbs up')) + thumb(-1, 'thumbs-down', r.down, t('Thumbs down')) : '';
    return `<section class="mod glass card-mod">
      <div class="mod-head">
        <div class="grow">
          <h2 class="mod-name"><span class="clip">${esc(c.name)}</span> <span class="faint num">${esc(c.version)}</span></h2>
          <p class="mod-by">${esc(c.soon ? c.repo : byLine(c))}</p>
        </div>
      </div>
      ${summary ? `<p class="mod-desc">${esc(summary)}</p>` : ''}
      <div class="cluster">${chips.map(chip).join('')}${tagButtons}${c.installed && c.newer ? `<span class="chip">${esc(t('{version} installed', { version: c.installed }))}</span>` : ''}</div>
      <div class="cluster mod-actions"><button class="btn quiet sm" data-act="details" data-id="${i}">${icon('info')}${esc(t('Details'))}</button>${linkButton(c.page || c.source, t('Mod page'))}${votes}<span class="grow"></span>${button}</div>
    </section>`;
  }

  function browseHtml() {
    if (catalogError) return `<div class="banner danger">${icon('circle-x')}<div class="grow">${esc(catalogError)}</div><button class="btn sm" data-act="refresh">${esc(t('Try again'))}</button></div>`;
    if (!catalog) return `<div class="empty">${icon('loader-circle', 'spin')}</div>`;
    const links = `<div class="cluster mods-links">${linkButton(catalog.hub, t('Mod hub'))}${linkButton(catalog.hub, t('Submit a mod'))}
        <button class="btn quiet sm" data-act="refresh" ${busy ? 'disabled' : ''}>${icon('refresh-cw')}${esc(t('Refresh'))}</button></div>`;
    const offline = catalog.offline ? `<div class="banner warn">${icon('triangle-alert')}<div class="grow">${esc(t('The mod hub cannot be reached: this is the last list the launcher saw. Installing needs the hub.'))}</div></div>` : '';
    const notice = `<div class="banner info">${icon('info')}<div class="grow">${esc(reviewNotice())}</div></div>`;
    const rated = !ratings ? '' : ratings.available ? t('Rate a mod with thumbs up or down; you do not need to install it. Counts update within a few minutes.')
      : t('Ratings are not available in this build.');
    const ratingNote = rated ? `<p class="faint mods-rating-note">${esc(rated)}</p>` : '';
    const tags = availableTags(catalog.mods, catalog.tags);
    if (activeTag && !tags.includes(activeTag)) activeTag = '';
    const filterBar = tags.length
      ? `<div class="cluster mods-tags"><button class="btn sm ${activeTag === '' ? 'primary' : 'quiet'}" data-act="tag" data-tag="">${esc(t('All'))}</button>${tags
          .map((tag) => `<button class="btn sm ${activeTag === tag ? 'primary' : 'quiet'}" data-act="tag" data-tag="${esc(tag)}">${esc(tagLabel(tag))}</button>`)
          .join('')}</div>`
      : '';
    const shown = catalog.mods.map((c, i) => ({ c, i })).filter(({ c }) => !activeTag || (!c.soon && Array.isArray(c.tags) && c.tags.includes(activeTag)));
    const cards = !catalog.mods.length
      ? `<div class="empty glass">${icon('puzzle')}<strong>${esc(t('No mods for this game version yet'))}</strong></div>`
      : shown.length
        ? shown.map(({ c, i }) => cardHtml(c, i)).join('')
        : `<div class="empty glass">${icon('puzzle')}<strong>${esc(t('No mods match this tag'))}</strong></div>`;
    return offline + notice + ratingNote + filterBar + cards + links;
  }

  // a redraw keeps the focus on the same control (the pad and the keyboard must not lose their place)
  function focusKey() {
    const a = document.activeElement;
    if (!el.contains(a)) return null;
    if (a.id) return `#${CSS.escape(a.id)}`;
    if (a.dataset.act) return `[data-act="${a.dataset.act}"]${a.dataset.id ? `[data-id="${CSS.escape(a.dataset.id)}"]` : ''}${a.dataset.vote ? `[data-vote="${a.dataset.vote}"]` : ''}${a.dataset.tag !== undefined ? `[data-tag="${CSS.escape(a.dataset.tag)}"]` : ''}`;
    return a.name ? `input[name="${a.name}"]:checked` : null;
  }

  function draw(key = focusKey()) {
    part('mods-banners').innerHTML = bannersHtml();
    part('mods-prefs').innerHTML = prefsHtml();
    part('mods-body').innerHTML = tab === 'installed' ? installedHtml() : tab === 'browse' ? browseHtml() : nativeErrorHtml();
    part('mods-native').hidden = tab !== 'native' || !native;
    if (key) el.querySelector(key)?.focus({ preventScroll: true });
  }

  function nativeErrorHtml() {
    if (nativeError) return `<div class="banner danger">${icon('circle-x')}<div class="grow selectable">${esc(nativeError)}</div><button class="btn sm" data-act="native-reload">${esc(t('Try again'))}</button></div>`;
    return native ? '' : `<div class="empty">${icon('loader-circle', 'spin')}</div>`;
  }

  // --- the calls

  /** The Native mods panel, the first time its tab opens (or after a failed read). Whose mods they are comes from the profiles. */
  async function loadNative() {
    if (native || nativeLoading) return;
    nativeLoading = true;
    nativeError = '';
    draw();
    try {
      native = await mountPanel(part('mods-native'), ctx, NATIVE_MODS);
      if (left) return native.dispose();
    } catch (e) {
      nativeError = errText(e);
    } finally {
      nativeLoading = false;
    }
    draw();
    try {
      el.querySelector('#mods-native-note').textContent = nativeLine(await api.profilesList());
    } catch (e) {
      console.warn('profiles_list', e);
    }
  }

  async function loadList() {
    try {
      scopes = coop ? (await api.coopList()).map((v) => v.profile) : (await api.profilesList()).profiles;
      scope = keepScope(kind, scopes, scope);
      view = coop && !scope ? null : await api.modsList(scopeArgs(kind, scope));
      listError = '';
    } catch (e) {
      listError = errText(e);
    }
    draw();
  }

  async function loadCatalog(refresh = false) {
    if (refresh) { catalog = null; catalogError = ''; draw(); }
    try {
      catalog = await api.modsCatalog({ refresh });
      catalogError = '';
    } catch (e) {
      catalogError = errText(e);
    }
    draw();
    loadRatings(refresh);
  }

  /** The counts are an extra on the cards: a failure leaves them out, never the list. */
  async function loadRatings(refresh = false) {
    try {
      ratings = await api.modsRatings({ refresh });
    } catch (e) {
      console.warn('mods_ratings', e);
    }
    draw();
  }

  /** A thumb on card `i`: its vote, or 0 when it is the vote already given. */
  async function rate(i, button) {
    const c = catalog?.mods[Number(i)];
    const r = c && ratingState(c, ratings);
    if (!r || rating) return;
    const key = focusKey();
    rating = true;
    draw(key);
    try {
      ratings = await api.modsRate(c.key, nextVote(r.mine, button));
      toast(t('Thanks. Counts update within a few minutes.'), 'ok');
    } catch (e) {
      toast(errText(e), 'error');
    } finally {
      rating = false;
      draw(key);
    }
  }

  /** Runs one change; its answer is the new list. The Home button and this page's banner follow the plan it wrote. */
  async function apply(call, done) {
    if (busy) return false;
    const key = focusKey();   // the controls are disabled while it runs, which takes the focus away
    busy = true;
    draw(key);
    try {
      view = await call();
      if (scopeOf(kind, view) !== scope) view = await api.modsList(scopeArgs(kind, scope));
      if (done) toast(done, 'ok');
      return true;
    } catch (e) {
      toast(errText(e), 'error');
      return false;
    } finally {
      busy = false;
      draw(key);
      store.refresh();
    }
  }

  async function saveAutoUpdate(on) {
    autoUpdate = on;
    try {
      await api.saveConfig({ config: { ...(await api.getConfig()), mods_auto_update: on } });
    } catch (e) {
      autoUpdate = !on;
      toast(errText(e), 'error');
    }
    draw();
  }

  async function switchMod(input) {
    const m = view?.mods.find((x) => x.id === (input.dataset.on || input.dataset.enabled));
    if (!m) return;
    const inherit = !!input.dataset.enabled && input.value === 'inherit';
    const on = input.dataset.enabled ? inherit ? m.global_enabled : input.value === 'on' : input.checked;
    let allow = false;
    if (on && m.needs_yes) {
      const q = allowQuestion(m);
      allow = await confirm({ title: q.title, html: questionHtml(q), ok: q.ok });
      if (!allow) { draw(); return; }
    }
    await apply(() => api.modsSetEnabled({ id: m.id, on, allow, ...scopeArgs(kind, scope), inherit }));
  }

  /** `i`: the card's place in the list (cardHtml). */
  async function install(i) {
    const c = catalog?.mods[Number(i)];
    if (!c || cardAction(c) === 'soon') return;
    const q = installQuestion(c);
    if (!await confirm({ title: q.title, html: questionHtml(q), ok: q.ok })) return;
    const ok = await apply(() => api.modsInstall({ id: c.id }), t('{name} is installed', { name: c.name }));
    if (ok) await loadCatalog();
  }

  /** The whole description, the hub's warnings, size and links. Plain text only. */
  async function details(i) {
    const c = catalog?.mods[Number(i)];
    if (!c) return;
    const d = detailsView(c);
    const html = `<p class="mod-by">${esc(d.by)}</p>
      ${d.description ? `<p class="mod-long selectable">${esc(d.description)}</p>` : ''}
      <h3 class="mod-sub">${esc(t('Good to know'))}</h3><ul class="mod-set-list">${d.warnings.map((s) => `<li class="selectable">${esc(s)}</li>`).join('')}</ul>
      ${d.facts.map((f) => `<p>${esc(f)}</p>`).join('')}
      ${d.links.length ? `<div class="cluster">${d.links.map((l) => linkButton(l.url, l.label)).join('')}</div>` : ''}`;
    await confirm({ title: d.title, html, ok: t('Close'), alert: true, onAct: (b) => api.openLink({ url: b.dataset.url }).catch((err) => toast(errText(err), 'error')) });
  }

  async function remove(id) {
    const m = view?.mods.find((x) => x.id === id);
    if (!m) return;
    const yes = await confirm({
      title: t('Remove {name}?', { name: m.name || m.id }),
      body: t('{file} is deleted from the mods folder. Its settings are kept, in case you install it again.', { file: m.source }),
      ok: t('Remove'),
      danger: true,
    });
    if (yes) await apply(() => api.modsRemove({ id }), t('{name} was removed', { name: m.name || m.id }));
  }

  /** Unlock asks first (what turning it off costs the player); Lock keeps it at once (mods_set_lock installs or switches it back on). */
  async function setLock(what, locked) {
    if (!locked) {
      const q = unlockQuestion(what);
      if (!await confirm({ title: q.title, html: questionHtml(q), ok: q.ok, danger: true })) return;
    }
    await apply(() => api.modsSetLock({ what, locked }), locked ? t('Locked again') : t('Unlocked'));
  }

  // --- events

  el.addEventListener('change', (e) => {
    const c = e.target;
    if (c.name === 'mods-tab') {
      tab = c.value;
      draw();
      if (tab === 'browse' && !catalog && !catalogError) loadCatalog();
      if (tab === 'native') loadNative();
      return;
    }
    if (c.closest('#mods-native')) return;   // the panel's own rows: settings/panel.js saves them
    if (c.id === 'mods-auto-update') return saveAutoUpdate(c.checked);
    if (c.id === 'mods-scope') {
      if (busy) return;
      scope = c.value || null;
      return apply(async () => {
      view = null;
      try { const next = await api.modsList(scopeArgs(kind, scope)); listError = ''; return next; }
      catch (e) { listError = errText(e); throw e; }
      });
    }
    if (c.dataset.on || c.dataset.enabled) return switchMod(c);
    if (c.dataset.key) {
      const m = view?.mods.find((x) => x.id === c.dataset.mod);
      const s = m?.settings.find((x) => x.key === c.dataset.key);
      if (s) apply(() => api.modsSetSetting({ id: m.id, key: s.key, ...settingValue(s, c), ...scopeArgs(kind, scope) }));
    }
  });
  el.addEventListener('click', (e) => {
    const b = e.target.closest('[data-act]');
    if (!b || b.disabled) return;
    const id = b.dataset.id;
    switch (b.dataset.act) {
      case 'setting-inheritance': {
        const m = view?.mods.find((m) => m.id === id), s = m?.settings.find((s) => s.key === b.dataset.key);
        if (!s || !scope) return;
        const value = settingValue(s, { checked: s.number !== 0, value: s.kind === 'choice' ? s.number : s.text });
        return apply(() => api.modsSetSetting({ id, key: s.key, ...value, ...scopeArgs(kind, scope), inherit: !!s.overridden }));
      }
      case 'up': return apply(() => api.modsMove({ id, delta: -1 }));
      case 'down': return apply(() => api.modsMove({ id, delta: 1 }));
      case 'fold': if (!open.delete(id)) open.add(id); return draw();
      case 'remove': return remove(id);
      case 'unlock': return setLock(id, false);
      case 'lock': return setLock(id, true);
      case 'install': return install(id);
      case 'details': return details(id);
      case 'rate': return rate(id, Number(b.dataset.vote));
      case 'tag': activeTag = activeTag === b.dataset.tag ? '' : (b.dataset.tag || ''); return draw();
      case 'folder': return api.openModsDir().catch((err) => toast(errText(err), 'error'));
      case 'link': return api.openLink({ url: b.dataset.url }).catch((err) => toast(errText(err), 'error'));
      case 'refresh': return loadCatalog(true);
      case 'reload': return loadList();
      case 'native-reload': return loadNative();
      case 'setup': return store.perform('setup', ctx.go);
    }
  });

  ctx.on((_s, why) => {
    if (['app', 'game', 'task', 'setup'].includes(why)) part('mods-banners').innerHTML = bannersHtml();
    const pick = el.querySelector('#mods-scope');
    if (pick) pick.disabled = profileBusy(_s);
  });

  api.getConfig().then((c) => { autoUpdate = !!c?.mods_auto_update; draw(); }).catch((e) => console.warn('get_config', e));
  draw();
  if (tab === 'browse') loadCatalog();
  if (tab === 'native') loadNative();
  await loadList();
  return () => { left = true; native?.dispose(); };
}
