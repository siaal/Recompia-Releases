// Tests for the pure part of the Mods page (src/mods-model.js). Run: node launcher/scripts/test-mods-model.mjs
import { allowQuestion, availableTags, badges, byLine, canMove, cardAction, cardSummary, detailsView, filterCardsByTag, hostsLine, installQuestion, isSlider, keptLine, lockAction, modScope, modsTabs, nativeLine, nextVote, openingTab, ratingState, runsCode, scopeBadge, settingValue, sizeText, tagLabel, unlockQuestion, updatedLine, warningLines } from '../src/mods-model.js';
import { FIELDS, NATIVE_MODS, gameplayKeys, schemaKey } from '../src/settings-schema.js';

let bad = 0;
const check = (ok, what) => { if (!ok) { console.log(`FAIL ${what}`); bad++; } };

const mod = { id: 'm', name: 'Mod', version: '1.0.0', authors: 'A, B', license: 'MIT', gameplay: true, network: 'x.example', needs_yes: true, state: 'off' };
const texts = (m) => badges(m).map((b) => b.text);
check(texts(mod).join() === 'Not allowed yet,Changes gameplay,Goes online', 'badges of a gameplay mod with new code that goes online');
check(texts({ ...mod, gameplay: false, network: '', needs_yes: false }).join() === 'Looks only', 'a plain look-only mod');
check(texts({ ...mod, scope: 'host', tags: ['time'], network: '', needs_yes: false }).join() === 'Host only', 'a host-only mod');
check(texts({ ...mod, scope: 'client', tags: ['audio'], network: '', needs_yes: false }).join() === 'Client only', 'a client-only non-visual mod');
check(modScope({ scope: 'host', gameplay: false }) === 'host' && modScope({ gameplay: true }) === 'all' && modScope({ gameplay: false }) === 'client', 'modScope resolves scope and legacy fallback');
check(scopeBadge({ scope: 'client', tags: ['camera'] }).text === 'Client only', 'camera tag is client-only');
check(tagLabel('time') === 'Time' && tagLabel('future_tag') === 'future_tag', 'tag labels translate known and preserve unknown');
check(texts({ ...mod, state: 'error' })[0] === 'Problem', 'a broken mod says so first');
check(texts({ ...mod, needs_yes: false, locked: true })[0] === 'Locked', 'a locked mod says so');

check(byLine(mod) === 'By A, B. Licence: MIT.', 'by line from the core');
check(byLine({ authors: ['A', 'B'], license: '' }) === 'By A, B. Licence: not stated.', 'by line from the catalog, licence missing');
check(byLine({ authors: [], license: 'MIT' }) === 'Licence: MIT.', 'no authors');

const card = { key: 'a__c', id: 'c', repo: 'a/c', name: 'Card', version: '1.1.0', description: '', authors: ['A'], license: 'MIT', gameplay: false, network: [], warnings: [], soon: false, available: true, installed: '', newer: false };
check(cardAction(card) === 'install', 'install');
check(cardAction({ ...card, available: false }) === 'soon', 'no download: coming soon');
check(cardAction({ ...card, soon: true, available: false }) === 'soon', 'no release: coming soon');
check(cardAction({ ...card, installed: '1.1.0' }) === 'installed', 'installed');
check(cardAction({ ...card, installed: '1.0.0', newer: true }) === 'update', 'a newer version');
check(cardSummary({ description: '\n  First line.\nSecond line.' }) === 'First line.' && cardSummary({}) === '', 'the summary is the first line');
check(cardSummary({ description: 'x'.repeat(300) }).length === 200, 'a long first line is cut');

const rv = { available: true, counts: { a__c: { up: 4, down: 1 } }, mine: { a__c: -1 } };
const rs = ratingState(card, rv);
check(rs && rs.up === 4 && rs.down === 1 && rs.mine === -1, 'a card\'s counts and own vote');
check(JSON.stringify(ratingState({ ...card, key: 'x__y' }, rv)) === '{"up":0,"down":0,"mine":0}', 'a mod nobody rated yet');
check(ratingState(card, { ...rv, available: false }) === null && ratingState(card, null) === null && ratingState({ ...card, key: '' }, rv) === null, 'no buttons without ratings or a key');
check(nextVote(0, 1) === 1 && nextVote(-1, 1) === 1 && nextVote(1, -1) === -1, 'a thumb gives its vote');
check(nextVote(1, 1) === 0 && nextVote(-1, -1) === 0, 'pressing the vote already given takes it back');

const iq = installQuestion({ ...card, gameplay: true, network: ['a.example'] });
check(iq.title === 'Install Card 1.1.0?' && iq.ok === 'Install', 'install title');
check(iq.lines[0] === 'By A. Licence: MIT.' && /rights/.test(iq.lines[1]) && /Link Play/.test(iq.lines[2]) && iq.lines[3] === 'It goes online (a.example).', 'install lines: who, code, gameplay, online');
check(/not reviewed/.test(iq.lines.at(-1)), 'every install question ends with the review notice');
check(installQuestion({ ...card, installed: '1.0.0' }).ok === 'Update', 'update question');
const nq = installQuestion({ ...card, warnings: ['native_code', 'patches_game_files', 'new_repo', 'network', 'unknown_code'] });
check(/program code/.test(nq.lines[1]) && nq.lines.filter((l) => /program code/.test(l)).length === 1, 'a mod with code says what code can do, once, right after the author');
check(nq.lines.some((l) => /game files/.test(l)) && nq.lines.some((l) => /30 days/.test(l)) && nq.lines.includes('It goes online.'), 'the other warnings follow');
check(nq.lines.length === 6, 'an unknown warning code is not shown');
check(runsCode({ warnings: ['native_code'] }) && !runsCode({ warnings: [] }) && !runsCode({}), 'runs code only with native_code');
check(warningLines({ warnings: ['no_license', 'no_source', 'replaces_functions'] }).length === 3 && warningLines({}).length === 0, 'one sentence a known code');
check(hostsLine({ network: ['a', 'b'] }) === 'It goes online (a, b).' && hostsLine({ network: 'x' }) === 'It goes online (x).' && hostsLine({ network: [] }) === '' && hostsLine({ network: false }) === '', 'hosts');
const aq = allowQuestion(mod);
check(aq.title === 'Allow Mod 1.0.0 to run?' && aq.lines.some((l) => l === 'It goes online (x.example).'), 'allow question names the hosts');

check(settingValue({ kind: 'bool' }, { checked: true }).number === 1 && settingValue({ kind: 'bool' }, { checked: false }).number === 0, 'bool');
check(settingValue({ kind: 'choice' }, { value: '2' }).number === 2, 'choice by index');
check(settingValue({ kind: 'number' }, { value: '1.25' }).number === 1.25, 'number');
check(settingValue({ kind: 'key' }, { value: 'F2' }).text === 'F2', 'key as text');
check(isSlider({ kind: 'number', min: 0.5, max: 1.6 }) && !isSlider({ kind: 'number', min: 0, max: 0 }), 'slider only with a range');
check(!canMove([1, 2], 0, -1) && canMove([1, 2], 0, 1) && !canMove([1, 2], 1, 1), 'move at the ends');

check(updatedLine([{ name: 'A', from: '1.0.0', to: '1.1.0' }, { name: 'B', from: '0.1.0', to: '0.2.0' }]) === 'Updated by itself: A 1.0.0 → 1.1.0, B 0.1.0 → 0.2.0', 'the update line names each mod and its versions');

// Browse: Details
check(sizeText(512) === '512 B' && sizeText(77330) === '76 KB' && sizeText(3 * 1048576) === '3.0 MB', 'sizes');

const rich = { ...card, description: 'Short. And more.', size: 77330, gameplay: true, network: ['h.example'], warnings: ['native_code', 'network'], page: 'https://github.com/a/c/releases/latest', source: 'https://github.com/a/c' };
const d = detailsView(rich);
check(d.title === 'Card 1.1.0' && d.by === 'By A. Licence: MIT.' && d.description === 'Short. And more.', 'details: name, who, whole text');
check(/program code/.test(d.warnings[0]) && d.warnings[1] === 'It goes online (h.example).' && /not reviewed/.test(d.warnings[2]) && d.warnings.length === 3, 'details: warnings, hosts, the review notice');
check(d.facts[0] === 'Download size: 76 KB' && /Link Play/.test(d.facts[1]) && d.facts.length === 2, 'details: size, gameplay');
check(d.links.map((l) => l.label).join() === 'Mod page,Source', 'details: links');
const soon = detailsView({ ...card, soon: true, available: false, id: '', version: '', name: 'c', size: 0, gameplay: true, page: '', source: '' });
check(soon.title === 'c' && soon.by === 'a/c' && soon.facts.length === 0 && soon.links.length === 0 && soon.warnings.length === 1, 'details of a mod with no release: its repo and the notice only');

const hostCard = { ...card, scope: 'host', gameplay: false, tags: ['time', 'weather'], size: 0 };
const hd = detailsView(hostCard);
check(hd.facts.some((f) => /only the host/.test(f)) && hd.facts.includes('Tags: Time, Weather'), 'host card details show host-only fact and tag labels');
const hq = installQuestion(hostCard);
check(hq.lines.some((l) => /only the host/.test(l)), 'host install question explains host-only Link Play');
const cardsList = [
  { ...card, id: 'a', tags: ['weather', 'future_z'] },
  { ...card, id: 'b', tags: ['time', 'weather'] },
  { ...card, id: 's', soon: true, tags: ['audio'] },
];
check(availableTags(cardsList, ['time', 'weather', 'audio']).join() === 'time,weather,future_z', 'availableTags orders known first and excludes soon');
check(filterCardsByTag(cardsList, 'time').map((x) => x.id).join() === 'b', 'filterCardsByTag');
check(filterCardsByTag(cardsList, '').length === 3, 'filterCardsByTag empty shows all');

// locks (mods_lock.rs marks the list)
check(lockAction({ lockable: true, locked: true }) === 'unlock' && lockAction({ lockable: true, locked: false }) === 'lock', 'a lockable row offers unlock or lock');
check(lockAction({ lockable: false, locked: false }) === '' && lockAction(null) === '', 'any other row offers nothing');
const um = unlockQuestion('mod');
check(um.ok === 'Unlock' && /no longer recorded/.test(um.lines[0]) && /installs it again/.test(um.lines[1]), 'unlocking the mod warns that nothing is recorded');
const us = unlockQuestion('sharing');
check(us.title === 'Unlock sharing?' && /community stats/.test(us.lines[0]) && /still recorded on this PC/.test(us.lines[0]), 'unlocking sharing warns about the stats');
check(keptLine([]) === '' && keptLine(undefined) === '', 'nothing kept: no line');
check(/installed and switched on/.test(keptLine(['install'])), 'install line');
check(/switched on again/.test(keptLine(['switch_on', 'share_on'])) && /^Sharing/.test(keptLine(['share_on'])), 'switch and sharing lines');

// the tabs: co-op has no Browse; both have Native mods, and an unknown or missing wish opens the first tab
const ids = (kind) => modsTabs(kind).map(([id]) => id).join();
check(ids('profiles') === 'browse,installed,native' && ids('coop') === 'installed,native', 'tabs per kind');
check(openingTab('profiles') === 'browse' && openingTab('coop') === 'installed', 'opening tab without a wish');
check(openingTab('coop', 'native') === 'native' && openingTab('coop', 'browse') === 'installed', 'co-op opens Native mods, never Browse');
// Native mods say whose they are: the active profile by name, or plainly when the profiles could not be read
const named = nativeLine({ active: 'p2', profiles: [{ id: 'p1', name: 'Ash' }, { id: 'p2', name: 'Misty' }] });
check(named.includes('(Misty)') && !named.includes('Ash'), 'native line names the active profile');
check(!/[()]/.test(nativeLine(null)) && !/[()]/.test(nativeLine({ active: 'gone', profiles: [] })), 'native line without a profile name');

// Native mods' rows (settings-schema.js NATIVE_MODS): the same row objects as Settings > Gameplay, each shown gameplay key once, in the
// runtime's order (a setting right after its switch or a sibling setting), no hidden one, and nothing that is not a gameplay key
const native = NATIVE_MODS.groups.flatMap((g) => g.rows).filter((r) => r.at);
const shownMods = gameplayKeys().filter((key) => !schemaKey({ file: 'pkp', section: 'pkp', key }).hidden);
check(shownMods.length > 0, 'no shown gameplay mods in the [pkp] schema');
check(native.map((r) => r.id).join() === shownMods.join(), `Native mods rows ${native.map((r) => r.id).join()}, the shown gameplay keys ${shownMods.join()}`);
for (const r of native) check(FIELDS[r.id] === r, `Native mods row ${r.id} is not the Settings > Gameplay row`);
check(!native.some((r) => r.id === 'title_quit'), 'title_quit is hidden but has a Native mods row');

console.log(bad ? `TEST FAILED (${bad})` : 'mods model tests passed');
process.exit(bad ? 1 : 0);
