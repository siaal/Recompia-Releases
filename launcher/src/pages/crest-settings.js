// Crest's game settings: the rows of Crest.ini and controls.ini that Crest's own launcher describes (`--describe-settings`, read by
// crest_settings), one pill per tab of its description. A change is written at once, only the keys it names (crest_write_settings,
// crest.rs apply_edits). The texts are Crest's own (English, or Chinese for a Chinese launcher: the description carries those two); how a
// row reads and writes its keys is crest-model.js.
import './settings.css';
import { api } from '../api.js';
import { language, t } from '../i18n.js';
import { errText, esc, field, group, icon, row, segmented, select, slider, toggle, toast } from '../ui.js';
import { store } from '../store.js';
import { editsFor, fieldsOf, optionsOf, shownValue, textOf, waitsForGame } from '../crest-model.js';

const ID = 'cs-';

const numberInput = (id, value, min, max, disabled) =>
  field(id, value, '', { type: 'number', disabled }).replace('class="input', `min="${min}" max="${max}" step="1" class="input set-num`);

function control(f, v, off, native) {
  const id = ID + f.id;
  switch (f.type) {
    case 'select': return select(id, [...optionsOf(f, language, { native }), ...(v === 'custom' ? [{ value: 'custom', label: t('Custom') }] : [])], v, { disabled: off });
    case 'toggle': return `${toggle(id, v, { disabled: off })}<span class="set-value">${esc(textOf(v ? f.on_label : f.off_label, language))}</span>`;
    case 'size': return `${numberInput(`${id}--w`, v[0], f.min, f.max, off)}<span class="set-unit">x</span>${numberInput(`${id}--h`, v[1], f.min, f.max, off)}`;
    case 'autonum': return `${toggle(`${id}--auto`, v.auto, { disabled: off })}<span class="set-value">${esc(textOf(f.auto_label, language))}</span>
      ${v.auto ? '' : `${numberInput(`${id}--n`, v.n, f.min, f.max, off)}<span class="set-unit">${esc(textOf(f.unit, language))}</span>`}`;
    case 'range': return slider(id, Math.round((f.min ?? 0) * 100), Math.round((f.max ?? 1) * 100), v, { step: 5, suffix: textOf(f.unit, language), disabled: off });
    case 'number': return numberInput(id, v, f.min, f.max, off);
    case 'path': return field(id, v, textOf(f.placeholder, language), { mono: true, disabled: off }).replace('class="input', 'class="input set-path');
    default: return field(id, v, '', { disabled: off });
  }
}

export async function render(el, ctx) {
  el.innerHTML = `<div class="page set">
    <div class="set-head"><h1>${esc(t('Game settings'))}</h1><span class="set-saved" id="set-saved" role="status"></span></div>
    <div class="set-pills" id="pills"></div>
    <div class="set-body" id="body"></div>
  </div>`;
  const body = el.querySelector('#body');
  let data = null;      // crest_settings
  let error = null;
  let tab = null;
  let writing = Promise.resolve();

  const native = () => {
    const exe = store.state.crest?.host?.paths?.exe ?? '';
    return !!exe && !/\.exe$/i.test(exe);
  };
  const sections = () => data?.description?.sections ?? [];
  const tabs = () => [...new Map(sections().map((s) => [textOf(s.tab ?? s.title, language), s.id])).entries()];
  const fieldById = (id) => {
    for (const s of sections()) for (const f of fieldsOf(s, { native: native() })) if (f.id === id) return { f, file: s.file };
    return null;
  };

  function draw() {
    if (error || !data) {
      el.querySelector('#pills').innerHTML = '';
      body.innerHTML = error
        ? `<div class="banner danger">${icon('circle-x')}<div>${esc(error)}</div></div><button class="btn" id="retry">${icon('refresh-cw')}${esc(t('Try again'))}</button>`
        : `<div class="banner info">${icon('loader-circle', 'spin')}<div>${esc(t('Loading'))}</div></div>`;
      return;
    }
    const list = tabs();
    if (!list.some(([label]) => label === tab)) tab = list[0]?.[0] ?? null;
    el.querySelector('#pills').innerHTML = segmented('crest-tab', list.map(([label]) => ({ value: label, label })), tab, { label: t('Settings section') });
    const busy = data.busy || store.state.crest?.running;
    const banners = [];
    if (busy) banners.push(t('Changes apply next time the game starts'));
    const groups = sections().filter((s) => textOf(s.tab ?? s.title, language) === tab).map((s) => {
      const file = data.files[s.file] ?? { exists: false, values: {} };
      const waits = waitsForGame(data.description, s.file, file.exists);
      if (waits) banners.push(t('Available after the first start of the game'));
      const rows = fieldsOf(s, { native: native() }).map((f) => {
        const label = textOf(f.label, language);
        const help = textOf(f.help, language);
        return row(label, control(f, shownValue(f, file.values), busy || waits, native()))
          .replace('class="row-item"', `class="row-item" data-row="${esc(f.id)}"${help ? ` title="${esc(help)}"` : ''}`);
      });
      return group(textOf(s.title, language), rows);
    });
    const banner = [...new Set(banners)].map((b) => `<div class="banner info">${icon('info')}<div>${esc(b)}</div></div>`).join('');
    body.innerHTML = banner + groups.join('');
  }

  async function load() {
    try {
      data = await api.crestSettings();
      error = null;
    } catch (e) {
      error = errText(e);
    }
    draw();
  }

  function saved() {
    const tick = el.querySelector('#set-saved');
    tick.innerHTML = `${icon('check')}${esc(t('Saved'))}`;
    tick.classList.add('show');
    setTimeout(() => tick.classList.remove('show'), 1400);
  }

  /** The value the control of field `f` holds now, in the form crest-model.js shownValue gives. */
  function readControl(f) {
    const get = (suffix = '') => el.querySelector(`#${CSS.escape(ID + f.id + suffix)}`);
    if (f.type === 'toggle') return get().checked;
    if (f.type === 'size') return [get('--w').value, get('--h').value];
    if (f.type === 'autonum') return { auto: get('--auto').checked, n: get('--n')?.value ?? f.number_default ?? 0 };
    return get().value;
  }

  el.addEventListener('change', (e) => {
    const target = e.target;
    if (target.name === 'crest-tab') { tab = target.value; draw(); return; }
    const id = target.id?.startsWith(ID) ? target.id.slice(ID.length).replace(/--(w|h|auto|n)$/, '') : null;
    const hit = id && fieldById(id);
    if (!hit) return;
    const edits = editsFor(hit.f, readControl(hit.f));
    if (!edits.length) return draw();
    writing = writing.then(async () => {
      try {
        data = await api.crestWriteSettings({ file: hit.file, edits });
        saved();
      } catch (err) {
        toast(errText(err), 'error');
        await load();
        return;
      }
      draw();
    });
  });
  el.addEventListener('click', (e) => { if (e.target.closest('#retry')) { error = null; draw(); load(); } });

  draw();
  await load();
  let wasRunning = !!store.state.crest?.running;
  ctx.on((s, why) => {
    if (why !== 'crest') return;
    const running = !!s.crest?.running;
    if (wasRunning && !running) load();   // the game writes its settings as it leaves
    wasRunning = running;
  });
}
