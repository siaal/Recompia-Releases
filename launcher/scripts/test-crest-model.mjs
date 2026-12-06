// Tests for Crest's Home button, rail badge, task pill and settings rows (src/crest-model.js). Run: node scripts/test-crest-model.mjs
// (exit 1 on a failure)
import { busy, crestBadge, crestTask, editsFor, fieldsOf, heroAction, optionsOf, playable, prepareEnded, same, selectedOption, shownValue, textOf, toggleOn, updateAction, waitsForGame } from '../src/crest-model.js';

let bad = 0;
const check = (ok, what) => { if (!ok) { console.log(`FAIL ${what}`); bad++; } };

const latest = { tag: 'v0.2.0', name: 'Crest 0.2.0', size: 170_200_480 };
const base = { supported: true, releases: [], latest, release_error: null, installed: null, update: false, dump: '', host: null, host_error: null, job: null, prepare: null, running: false };
const st = (patch) => ({ ...base, ...patch });
const installed = { tag: 'v0.2.0', path: 'C:/x/crest/game' };
const host = (state) => ({ format: 1, state, message: state === 'setup' ? 'Set up is needed' : 'x', paths: { exe: 'C:/x/Crest.exe' } });

// the Home's main button
check(heroAction(null).busy && heroAction(null).disabled, 'loading: off and spinning');
check(heroAction(st({ supported: false })).disabled, 'macOS: off');
check(heroAction(st({})).run === 'download' && heroAction(st({})).label === 'Install' && heroAction(st({})).hint === '162 MB download', 'not here: Install with its size');
check(heroAction(st({ latest: null, release_error: 'not_public' })).label === 'Coming soon', 'not public: Coming soon');
check(heroAction(st({ latest: null, release_error: 'offline' })).run === 'retry', 'offline: Try again');
check(heroAction(st({ latest: null })).disabled, 'no release this launcher can host: nothing to press');
check(heroAction(st({ installed })).run === 'dump', 'installed, no game files: choose them');
check(heroAction(st({ installed, dump: 'D:/d' })).busy, 'game files chosen, status not asked yet: checking');
check(heroAction(st({ installed, dump: 'D:/d', host_error: 'no answer' })).run === 'check', 'status failed: ask again');
check(heroAction(st({ installed, dump: 'D:/d', host: host('no_game') })).run === 'dump', 'unusable game files: choose again');
check(heroAction(st({ installed, dump: 'D:/d', host: host('setup') })).run === 'prepare' && heroAction(st({ installed, dump: 'D:/d', host: host('setup') })).label === 'Set up', 'Set up needed: Set up');
check(heroAction(st({ installed, dump: 'D:/d', host: host('setup'), update: true })).run === 'download', 'Set up needed with an update out: the update first');
const ready = st({ installed, dump: 'D:/d', host: host('ready') });
check(playable(ready) && heroAction(ready).run === 'play' && heroAction(ready).label === 'Play', 'ready: Play');
check(heroAction({ ...ready, update: true }).run === 'play' && updateAction({ ...ready, update: true })?.run === 'download', 'an update never takes Play away: it sits beside it');
check(updateAction(ready) === null, 'no update: nothing beside Play');
check(heroAction({ ...ready, running: true }).label === 'Running' && updateAction({ ...ready, running: true, update: true }) === null, 'running: nothing to press');
const dl = st({ job: { state: 'download', pct: 45.4 } });
check(busy(dl) && heroAction(dl).label === 'Downloading 45%' && heroAction(dl).disabled, 'downloading: its percent');
check(heroAction(st({ job: { state: 'unpack', pct: 90 } })).label === 'Unpacking 90%', 'unpacking');
const prep = st({ installed, dump: 'D:/d', host: host('setup'), prepare: { state: 'running', pct: 42, message: 'Translating the shaders' } });
check(busy(prep) && heroAction(prep).label === 'Setting up 42%' && heroAction(prep).hint === 'Translating the shaders', 'Set up runs: its percent and step');

// the rail and the pill
check(crestBadge(st({})).text === 'New' && crestBadge(st({ supported: false })) === null, 'badge: New until installed');
check(crestBadge({ ...ready, update: true }).text === 'Update' && crestBadge(ready) === null, 'badge: Update');
check(crestBadge(prep).text === '42%' && crestBadge(prep).busy, 'badge: Set up percent');
check(crestTask(dl).label === 'Downloading Crest' && crestTask(dl).pct === 45 && crestTask(prep).label === 'Setting up Crest' && crestTask(ready) === null, 'task pill');
check(prepareEnded({ state: 'done' }).kind === 'ok' && prepareEnded({ state: 'cancelled' }) === null, 'Set up ended: done says so, a cancel says nothing');
check(prepareEnded({ state: 'error', kind: 'input', message: 'No exefs' }).text.includes('No exefs') && prepareEnded({ state: 'error', kind: 'cpu' }).kind === 'error', 'Set up failed: why');

// settings: how values compare (HOSTING.md)
check(same('0.50', '0.5') && same('ON', '1') && same('Yes', 'true') && same('Auto', 'auto') && !same('0', '1') && !same('', '0'), 'values compare case-, number- and switch-wise');
check(textOf({ en: 'Picture', zh: '画面' }, 'zh-CN') === '画面' && textOf({ en: 'Picture', zh: '画面' }, 'de') === 'Picture' && textOf('x') === 'x', 'texts: Chinese for zh, else English');

const fps = { id: 'fps_target', type: 'select', defaults: { 'fefw.fps60': '0', 'fefw.fps120': '0', 'fefw.fps240': '0' }, options: [
  { value: '30', set: { 'fefw.fps60': '0', 'fefw.fps120': '0', 'fefw.fps240': '0' } },
  { value: '60', set: { 'fefw.fps60': '1', 'fefw.fps120': '0', 'fefw.fps240': '0' } },
  { value: '120', set: { 'fefw.fps60': '0', 'fefw.fps120': '1', 'fefw.fps240': '0' } }] };
check(selectedOption(fps, {}) === '30', 'frame rate: missing keys take the defaults');
check(selectedOption(fps, { 'fefw.fps60': 'true' }) === '60', 'frame rate: 60');
check(selectedOption(fps, { 'fefw.fps60': '1', 'fefw.fps120': '1' }) === '120', 'frame rate: 120 wins when both are on');
check(editsFor(fps, '120').map((e) => `${e.key}=${e.value}`).join() === 'fefw.fps60=0,fefw.fps120=1,fefw.fps240=0', 'a select writes every key of its option');
const ratio = { id: 'render_ratio', type: 'select', key: 'fefw.render_ratio', defaults: { 'fefw.render_ratio': '0' }, options: [{ value: '0', set: { 'fefw.render_ratio': '0' } }, { value: '0.67', set: { 'fefw.render_ratio': '0.67' } }] };
const tier = { ...ratio, id: 'sr_tier', hidden_with_native_runner: true };
check(shownValue(ratio, { 'fefw.render_ratio': '0.670' }) === '0.67' && shownValue(tier, { 'fefw.render_ratio': '0.670' }) === '0.67', 'one key shown two ways agrees');
check(shownValue(ratio, { 'fefw.render_ratio': '0.8' }) === '0.8', "a value no option has shows as it is");
const preset = { id: 'preset', type: 'select', stored: false, defaults: { 'fefw.shadow_size': '0' }, options: [{ value: 'low', set: { 'fefw.shadow_size': '1024' } }, { value: 'medium', set: { 'fefw.shadow_size': '0' } }] };
check(shownValue(preset, {}) === 'medium' && shownValue(preset, { 'fefw.shadow_size': '1024' }) === 'low' && shownValue(preset, { 'fefw.shadow_size': '2048' }) === 'custom', 'the preset shows which option its fields hold, else Custom');
const uw = { id: 'ultrawide', type: 'toggle', key: 'fefw.ultrawide', defaults: { 'fefw.ultrawide': 'auto' }, on: 'auto', off: 'off' };
check(toggleOn(uw, {}) && !toggleOn(uw, { 'fefw.ultrawide': 'OFF' }) && !toggleOn(uw, { 'fefw.ultrawide': '0' }) && toggleOn(uw, { 'fefw.ultrawide': 'whatever' }), 'a toggle with its own off word');
const vs = { id: 'vsync', type: 'toggle', key: 'display.vsync', defaults: { 'display.vsync': '1' }, on: '1', off: '0' };
check(toggleOn(vs, {}) && toggleOn(vs, { 'display.vsync': 'yes' }) && !toggleOn(vs, { 'display.vsync': 'maybe' }), 'a 1/0 toggle is on only for the on words');
check(editsFor(uw, false)[0].value === 'off' && editsFor(vs, true)[0].value === '1', 'a toggle writes its own words');
const vol = { id: 'volume', type: 'range', key: 'audio.volume', defaults: { 'audio.volume': '1.0' }, min: 0, max: 2 };
check(shownValue(vol, {}) === 100 && editsFor(vol, 85)[0].value === '0.85' && editsFor(vol, 500)[0].value === '2.00', 'a range is percent on screen, a two-decimal fraction in the file, within its bounds');
const size = { id: 'size', type: 'size', keys: ['display.width', 'display.height'], defaults: { 'display.width': '1280', 'display.height': '720' }, min: 320, max: 16384 };
check(shownValue(size, { 'display.width': '1920' }).join() === '1920,720' && editsFor(size, ['100', '2160']).map((e) => e.value).join() === '320,2160', 'a size within its bounds');
const cap = { id: 'fps_limit', type: 'autonum', key: 'display.fps_limit', defaults: { 'display.fps_limit': 'auto' }, auto: 'auto', min: 0, max: 1000, number_default: 60 };
check(shownValue(cap, {}).auto && shownValue(cap, {}).n === 60 && shownValue(cap, { 'display.fps_limit': '144' }).n === 144, 'Auto or a number, Auto off offers its default');
check(editsFor(cap, { auto: true, n: 9 })[0].value === 'auto' && editsFor(cap, { auto: false, n: '2000' })[0].value === '1000', 'autonum writes auto or a bounded number');
check(editsFor({ type: 'path', key: 'fs.save_dir' }, ' D:\\Saves\\Crest ')[0].value === 'D:/Saves/Crest', 'a path is written with forward slashes');
check(editsFor({ type: 'number', key: 'pad.haptic_strength', min: -1, max: 100 }, 'x').length === 0, 'a number that is none writes nothing');

const section = { fields: [ratio, tier] };
check(fieldsOf(section).length === 2 && fieldsOf(section, { native: true }).map((f) => f.id).join() === 'render_ratio', 'the native runner hides the Windows-only rows');
const up = { id: 'upscaler', type: 'select', native_runner_options: ['taau'], options: [{ value: 'taau', label: { en: 'TAAU' } }, { value: 'dlss', label: { en: 'DLSS' } }] };
check(optionsOf(up, 'en').length === 2 && optionsOf(up, 'en', { native: true }).map((o) => o.value).join() === 'taau', "and limits the upscaler's options");
const desc = { files: { game: { name: 'Crest.ini' }, controls: { name: 'controls.ini', created_by_game: true } } };
check(waitsForGame(desc, 'controls', false) && !waitsForGame(desc, 'controls', true) && !waitsForGame(desc, 'game', false), 'controls.ini waits for the game; Crest.ini does not');

if (bad) { console.log(`${bad} failed`); process.exit(1); }
console.log('crest model tests passed');
