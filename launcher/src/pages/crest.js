// Crest's Home: its logo, one button that does the next right thing (Install, Choose game files, Set up, Update, Play:
// crest-model.js heroAction), the game files it is set up from, and its newest releases. Everything runs in this launcher: Set up is
// Crest's own `--prepare` without its window, Play starts Crest.exe. Opening the page asks Crest's launcher again whether the game is
// set up (its answer is kept in between, crest_cmds.rs).
import './home.css';
import { api } from '../api.js';
import { t } from '../i18n.js';
import { brandImg } from '../branding.js';
import { errText, esc, icon, toast } from '../ui.js';
import { store } from '../store.js';
import { crestStore } from '../crest-store.js';
import { busy, heroAction, updateAction } from '../crest-model.js';
import { notesOf, versionOf } from '../release-model.js';
import { releaseCard } from './release-notes.js';

const CARDS = 3;

export function render(el, ctx) {
  const iconBtn = (act, name, label) => `<button class="btn big on-art icon-only" data-act="${act}" hidden aria-label="${esc(label)}" title="${esc(label)}">${icon(name)}</button>`;
  el.innerHTML = `<div class="page crest-home hero-page">
    <section class="hero">
      <h1 class="hero-title">${brandImg('logo', 'class="hero-logo crest-logo" alt="Crest"', 'crest')}</h1>
      <div class="hero-actions">
        <button class="btn primary play" id="primary" data-hero-play></button>
        <button class="btn big on-art" id="package" data-act="package" hidden>${icon('file-archive')}${esc(t('Choose .nup file'))}</button>
        <button class="btn big on-art" id="update" data-act="update" hidden></button>
        <button class="btn big on-art" id="cancel" data-act="cancel" hidden>${icon('x')}${esc(t('Cancel'))}</button>
        ${iconBtn('folder-dump', 'folder', t('Choose game folder'))}
        ${iconBtn('package-dump', 'file-archive', t('Choose .nup file'))}
        ${iconBtn('prepare', 'wrench', t('Set up again'))}
        ${iconBtn('folder', 'folder-open', t('Open folder'))}
      </div>
      <div class="hero-progress" id="progress" hidden><span class="hero-progress-fill" id="fill"></span></div>
      <p class="hero-sub" id="sub"></p>
      <p class="hero-sub path clip" id="dump"></p>
    </section>
    <section class="home-feature"><div class="home-news" id="news" aria-label="${esc(t('Newest releases'))}"></div></section>
  </div>`;

  const part = (id) => el.querySelector(`#${id}`);
  const act = (name) => el.querySelector(`[data-act="${name}"]`);
  const patch = (node, html) => {
    if (node.dataset.html !== html) {
      node.innerHTML = html;
      node.dataset.html = html;
    }
  };

  function draw(s) {
    const c = s.crest;
    const a = heroAction(c);
    const starting = s.crestStarting;
    const button = part('primary');
    // the game files are a folder by default; the .nup choice sits beside it
    const label = a.run === 'dump' ? t('Choose game folder') : a.label;
    patch(button, `${icon(a.icon, a.busy ? 'spin' : '')}${esc(label)}`);
    button.disabled = a.disabled || starting;
    button.dataset.run = a.run ?? '';
    button.setAttribute('aria-busy', String(a.busy));
    part('package').hidden = a.run !== 'dump';
    part('package').disabled = starting;

    const u = updateAction(c);
    part('update').hidden = !u;
    part('update').disabled = starting;
    if (u) patch(part('update'), `${icon(u.icon)}${esc(u.label)}`);
    part('cancel').hidden = !busy(c);
    const idle = !!c?.installed && !busy(c) && !c.running;
    // the ways back once the main button has moved on: other game files, Set up again, the install folder
    act('folder-dump').hidden = !idle || a.run === 'dump' || !c.dump;
    act('package-dump').hidden = act('folder-dump').hidden;
    act('prepare').hidden = !idle || a.run !== 'play';
    act('folder').hidden = !idle;
    for (const b of el.querySelectorAll('.hero-actions [data-act]')) if (b.id !== 'cancel') b.disabled = starting;

    const job = c?.job && busy(c) ? c.job : c?.prepare?.state === 'running' ? c.prepare : null;
    part('progress').hidden = !job;
    if (job) part('fill').style.width = `${Math.max(2, Math.min(100, job.pct ?? 0))}%`;
    const from = c?.installed ? versionOf(c.installed.tag) : '';
    const next = u?.run ?? a.run;
    part('sub').textContent = a.hint && a.run !== 'play' ? a.hint
      : next === 'download' && from && c.latest ? `${from}  →  ${versionOf(c.latest.tag)}`
      : from ? t('Version {version}', { version: from }) : '';
    const dump = c?.installed && c.dump ? t('Game files: {path}', { path: c.dump }) : '';
    part('dump').textContent = dump;
    part('dump').title = c?.dump ?? '';
    part('dump').hidden = !dump;

    patch(part('news'), c ? notesOf(c).slice(0, CARDS).map((r) => releaseCard(r, c, 'Crest')).join('') : '');
  }

  el.addEventListener('click', (e) => {
    const b = e.target.closest('button');
    if (!b || b.disabled) return;
    if (b.id === 'primary') {
      const run = b.dataset.run;
      if (run === 'play') return crestStore.play();
      if (run === 'prepare') return crestStore.prepare();
      if (run === 'dump') return crestStore.chooseDump('folder');
      if (run === 'download') return crestStore.download();
      if (run === 'check') return crestStore.refresh({ check: true });
      if (run === 'retry') return crestStore.refresh({ refresh: true });
    }
    if (b.dataset.tag) return ctx.go('crest-news', { tag: b.dataset.tag });
    const what = b.dataset.act;
    if (what === 'update') return crestStore.download();
    if (what === 'cancel') return crestStore.cancel();
    if (what === 'package' || what === 'package-dump') return crestStore.chooseDump('package');
    if (what === 'folder-dump') return crestStore.chooseDump('folder');
    if (what === 'prepare') return crestStore.prepare();
    if (what === 'folder') api.crestOpenDir().catch((err) => toast(errText(err), 'error'));
  });

  ctx.on(draw);
  draw(store.state);
  if (store.state.crest?.installed && !busy(store.state.crest)) crestStore.refresh({ check: true });
}
