// Smoke-renders every launcher page in src/pages/ against the dev mock, runs its cleanup, and fails on any throw or
// unhandled rejection. Catches runtime bugs like calling a nonexistent ctx helper (e.g. ctx.onLeave) before shipping.
// Run: node scripts/test-pages-render.mjs   (from launcher/)
import { register } from 'node:module';
import { readdirSync, readFileSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { webcrypto } from 'node:crypto';

const root = join(dirname(fileURLToPath(import.meta.url)), '..');

// Stub Vite-only static asset imports (.css, images, fonts) so page modules import cleanly in plain Node.
const LOADER_SRC = `
export async function load(url, context, nextLoad) {
  if (/\\.(css|png|webp|svg|jpe?g|gif|ico|woff2?)(\\?.*)?$/i.test(url)) {
    return { format: 'module', shortCircuit: true, source: 'export default "";' };
  }
  return nextLoad(url, context);
}
`;
register(`data:text/javascript,${encodeURIComponent(LOADER_SRC)}`);

// ---- Lightweight DOM shim (supports innerHTML parsing, querySelector/All, closest, classList, dataset, events) ----

const VOID_TAGS = new Set(['area', 'base', 'br', 'col', 'embed', 'hr', 'img', 'input', 'link', 'meta', 'param', 'source', 'track', 'wbr']);

function decodeHtml(s) {
  return s
    .replace(/&lt;/g, '<')
    .replace(/&gt;/g, '>')
    .replace(/&quot;/g, '"')
    .replace(/&#39;/g, "'")
    .replace(/&nbsp;/g, ' ')
    .replace(/&amp;/g, '&');
}

function splitTopLevel(str, sep) {
  const out = [];
  let depth = 0, quote = '', start = 0;
  for (let i = 0; i < str.length; i++) {
    const c = str[i];
    if (quote) { if (c === quote) quote = ''; continue; }
    if (c === '"' || c === "'") { quote = c; continue; }
    if (c === '[' || c === '(') depth++;
    else if (c === ']' || c === ')') depth--;
    else if (depth === 0 && c === sep) { out.push(str.slice(start, i)); start = i + 1; }
  }
  out.push(str.slice(start));
  return out;
}

function matchSimple(el, sel) {
  if (!el || el.nodeType !== 1) return false;
  let s = sel.trim();
  if (!s || s === '*') return true;
  // Strip :not(...)
  const notRe = /:not\(([^)]+)\)/g;
  for (const m of s.matchAll(notRe)) {
    if (matchSimple(el, m[1])) return false;
  }
  s = s.replace(notRe, '');
  // Pseudo-classes
  if (s.includes(':checked')) { if (!el.checked) return false; s = s.replace(/:checked/g, ''); }
  if (s.includes(':disabled')) { if (!el.disabled) return false; s = s.replace(/:disabled/g, ''); }
  if (s.includes(':enabled')) { if (el.disabled) return false; s = s.replace(/:enabled/g, ''); }
  if (s.includes(':focus')) { if (globalThis.document?.activeElement !== el) return false; s = s.replace(/:focus/g, ''); }
  s = s.replace(/:(first|last|nth)-child(\([^)]*\))?/g, '').replace(/:(hover|active|visible|empty|root)/g, '');
  // Attribute selectors
  const attrRe = /\[\s*([^\s=~|^$*\]]+)(?:\s*([~|^$*]?=)\s*(?:"([^"]*)"|'([^']*)'|([^\]]*)))?\s*\]/g;
  for (const m of s.matchAll(attrRe)) {
    const [, name, op, dq, sq, bare] = m;
    const val = dq ?? sq ?? bare ?? '';
    const has = el.hasAttribute(name);
    if (!op) { if (!has) return false; continue; }
    if (!has) return false;
    const got = el.getAttribute(name) ?? '';
    if (op === '=' && got !== val) return false;
    if (op === '^=' && !got.startsWith(val)) return false;
    if (op === '$=' && !got.endsWith(val)) return false;
    if (op === '*=' && !got.includes(val)) return false;
    if (op === '~=' && !got.split(/\s+/).includes(val)) return false;
    if (op === '|=' && got !== val && !got.startsWith(`${val}-`)) return false;
  }
  s = s.replace(attrRe, '');
  // Tag, #id, .class
  const parts = s.match(/^[a-zA-Z0-9_-]+|[#.][a-zA-Z0-9_-]+/g) || [];
  for (const p of parts) {
    if (p[0] === '#') { if (el.id !== p.slice(1)) return false; }
    else if (p[0] === '.') { if (!el.classList.contains(p.slice(1))) return false; }
    else if (el.tagName.toLowerCase() !== p.toLowerCase()) return false;
  }
  return true;
}

function matchSelector(el, selector) {
  for (const raw of splitTopLevel(selector, ',')) {
    const s = raw.trim();
    if (!s) continue;
    // Tokenize combinators (space and '>') outside brackets
    const tokens = [];
    let buf = '', depth = 0, quote = '';
    for (let i = 0; i < s.length; i++) {
      const c = s[i];
      if (quote) { buf += c; if (c === quote) quote = ''; continue; }
      if (c === '"' || c === "'") { quote = c; buf += c; continue; }
      if (c === '[' || c === '(') { depth++; buf += c; continue; }
      if (c === ']' || c === ')') { depth--; buf += c; continue; }
      if (depth === 0 && (c === '>' || /\s/.test(c))) {
        if (buf) { tokens.push(buf); buf = ''; }
        if (c === '>') tokens.push('>');
      } else {
        buf += c;
      }
    }
    if (buf) tokens.push(buf);
    if (!tokens.length) continue;

    let idx = tokens.length - 1;
    if (!matchSimple(el, tokens[idx])) continue;
    idx--;
    let cur = el;
    let ok = true;
    while (idx >= 0) {
      let direct = false;
      if (tokens[idx] === '>') { direct = true; idx--; }
      const target = tokens[idx--];
      if (direct) {
        cur = cur.parentNode;
        if (!cur || !matchSimple(cur, target)) { ok = false; break; }
      } else {
        let p = cur.parentNode;
        while (p && !matchSimple(p, target)) p = p.parentNode;
        if (!p) { ok = false; break; }
        cur = p;
      }
    }
    if (ok) return true;
  }
  return false;
}

class FakeNode {
  constructor(nodeType) {
    this.nodeType = nodeType;
    this.parentNode = null;
    this.childNodes = [];
    this._listeners = new Map();
  }
  get parentElement() { return this.parentNode?.nodeType === 1 ? this.parentNode : null; }
  get firstChild() { return this.childNodes[0] ?? null; }
  get lastChild() { return this.childNodes[this.childNodes.length - 1] ?? null; }
  get nextSibling() {
    if (!this.parentNode) return null;
    const i = this.parentNode.childNodes.indexOf(this);
    return i >= 0 ? this.parentNode.childNodes[i + 1] ?? null : null;
  }
  get previousSibling() {
    if (!this.parentNode) return null;
    const i = this.parentNode.childNodes.indexOf(this);
    return i > 0 ? this.parentNode.childNodes[i - 1] ?? null : null;
  }
  get isConnected() {
    let n = this;
    while (n) { if (n === globalThis.document) return true; n = n.parentNode; }
    return false;
  }
  appendChild(child) {
    if (!child) return child;
    if (child.nodeType === 11) {
      for (const c of [...child.childNodes]) this.appendChild(c);
      return child;
    }
    if (child.parentNode) child.parentNode.removeChild(child);
    child.parentNode = this;
    this.childNodes.push(child);
    return child;
  }
  insertBefore(child, ref) {
    if (!ref) return this.appendChild(child);
    if (child.parentNode) child.parentNode.removeChild(child);
    const i = this.childNodes.indexOf(ref);
    child.parentNode = this;
    if (i < 0) this.childNodes.push(child);
    else this.childNodes.splice(i, 0, child);
    return child;
  }
  removeChild(child) {
    const i = this.childNodes.indexOf(child);
    if (i >= 0) { this.childNodes.splice(i, 1); child.parentNode = null; }
    return child;
  }
  remove() { if (this.parentNode) this.parentNode.removeChild(this); }
  replaceChildren(...nodes) {
    for (const c of [...this.childNodes]) this.removeChild(c);
    for (const n of nodes) this.appendChild(typeof n === 'string' ? new FakeText(n) : n);
  }
  append(...nodes) {
    for (const n of nodes) this.appendChild(typeof n === 'string' ? new FakeText(n) : n);
  }
  prepend(...nodes) {
    const first = this.firstChild;
    for (const n of nodes) this.insertBefore(typeof n === 'string' ? new FakeText(n) : n, first);
  }
  contains(other) {
    let n = other;
    while (n) { if (n === this) return true; n = n.parentNode; }
    return false;
  }
  addEventListener(type, fn) {
    if (!fn) return;
    if (!this._listeners.has(type)) this._listeners.set(type, new Set());
    this._listeners.get(type).add(fn);
  }
  removeEventListener(type, fn) {
    this._listeners.get(type)?.delete(fn);
  }
  dispatchEvent(ev) {
    if (!ev.target) ev.target = this;
    let cur = this;
    while (cur) {
      ev.currentTarget = cur;
      const fns = cur._listeners.get(ev.type);
      if (fns) for (const fn of [...fns]) fn.call(cur, ev);
      if (!ev.bubbles || ev._stop) break;
      cur = cur.parentNode;
    }
    return !ev.defaultPrevented;
  }
  cloneNode(deep = false) {
    const copy = this.nodeType === 3 ? new FakeText(this.data) : new FakeElement(this.tagName);
    if (this.nodeType === 1) {
      for (const [k, v] of this._attrs) copy.setAttribute(k, v);
      if (deep) for (const c of this.childNodes) copy.appendChild(c.cloneNode(true));
    }
    return copy;
  }
}

class FakeText extends FakeNode {
  constructor(text) { super(3); this.data = String(text ?? ''); }
  get textContent() { return this.data; }
  set textContent(v) { this.data = String(v ?? ''); }
}

class FakeFragment extends FakeNode {
  constructor() { super(11); }
}

function parseHtmlInto(parent, html) {
  const s = String(html ?? '');
  const stack = [parent];
  let i = 0;
  const tagRe = /<!--[\s\S]*?-->|<\/([a-zA-Z0-9:-]+)\s*>|<([a-zA-Z0-9:-]+)((?:\s+[^<>'"=]+(?:\s*=\s*(?:"[^"]*"|'[^']*'|[^\s"'=<>`]+))?)*)\s*(\/?)>/g;
  let m;
  while ((m = tagRe.exec(s)) !== null) {
    if (m.index > i) {
      const text = decodeHtml(s.slice(i, m.index));
      if (text) stack[stack.length - 1].appendChild(new FakeText(text));
    }
    i = tagRe.lastIndex;
    if (m[0].startsWith('<!--')) continue;
    if (m[1]) {
      const closeTag = m[1].toLowerCase();
      for (let k = stack.length - 1; k > 0; k--) {
        if (stack[k].tagName.toLowerCase() === closeTag) { stack.length = k; break; }
      }
      continue;
    }
    const tag = m[2];
    const attrsRaw = m[3] || '';
    const selfClose = !!m[4] || VOID_TAGS.has(tag.toLowerCase());
    const el = new FakeElement(tag);
    const attrRe = /([^\s=/>]+)(?:\s*=\s*(?:"([^"]*)"|'([^']*)'|([^\s"'=<>`]+)))?/g;
    let am;
    while ((am = attrRe.exec(attrsRaw)) !== null) {
      const val = am[2] ?? am[3] ?? am[4] ?? '';
      el.setAttribute(am[1], decodeHtml(val));
    }
    stack[stack.length - 1].appendChild(el);
    if (!selfClose) stack.push(el);
  }
  if (i < s.length) {
    const text = decodeHtml(s.slice(i));
    if (text) stack[stack.length - 1].appendChild(new FakeText(text));
  }
}

class FakeElement extends FakeNode {
  constructor(tag) {
    super(1);
    this.tagName = String(tag).toUpperCase();
    this._attrs = new Map();
    this._style = new Map();
    this._value = undefined;
    this._checked = undefined;
    this.scrollTop = 0;
    this.scrollLeft = 0;
    this.scrollHeight = 0;
    this.clientHeight = 0;
    this.offsetWidth = 100;
    this.offsetHeight = 40;
    this.open = false;
    this.style = new Proxy(this._style, {
      get: (t, k) => {
        if (k === 'setProperty') return (p, v) => t.set(p, String(v));
        if (k === 'removeProperty') return (p) => t.delete(p);
        if (k === 'getPropertyValue') return (p) => t.get(p) ?? '';
        return t.get(String(k)) ?? '';
      },
      set: (t, k, v) => { t.set(String(k), String(v)); return true; },
    });
    this.dataset = new Proxy({}, {
      get: (_t, k) => {
        const attr = 'data-' + String(k).replace(/[A-Z]/g, (c) => `-${c.toLowerCase()}`);
        return this.hasAttribute(attr) ? this.getAttribute(attr) : undefined;
      },
      set: (_t, k, v) => {
        const attr = 'data-' + String(k).replace(/[A-Z]/g, (c) => `-${c.toLowerCase()}`);
        this.setAttribute(attr, String(v));
        return true;
      },
      deleteProperty: (_t, k) => {
        const attr = 'data-' + String(k).replace(/[A-Z]/g, (c) => `-${c.toLowerCase()}`);
        this.removeAttribute(attr);
        return true;
      },
    });
    this.classList = {
      _list: () => (this.getAttribute('class') || '').trim().split(/\s+/).filter(Boolean),
      _set: (arr) => this.setAttribute('class', arr.join(' ')),
      contains: (c) => this.classList._list().includes(c),
      add: (...cs) => { const s = new Set(this.classList._list()); cs.forEach((c) => c && s.add(c)); this.classList._set([...s]); },
      remove: (...cs) => { const drop = new Set(cs); this.classList._set(this.classList._list().filter((c) => !drop.has(c))); },
      toggle: (c, force) => {
        const has = this.classList.contains(c);
        const on = force === undefined ? !has : !!force;
        if (on) this.classList.add(c); else this.classList.remove(c);
        return on;
      },
    };
  }
  get children() { return this.childNodes.filter((c) => c.nodeType === 1); }
  get firstElementChild() { return this.children[0] ?? null; }
  get lastElementChild() { const cs = this.children; return cs[cs.length - 1] ?? null; }
  get id() { return this.getAttribute('id') ?? ''; }
  set id(v) { this.setAttribute('id', v); }
  get className() { return this.getAttribute('class') ?? ''; }
  set className(v) { this.setAttribute('class', v); }
  get title() { return this.getAttribute('title') ?? ''; }
  set title(v) { this.setAttribute('title', v); }
  get name() { return this.getAttribute('name') ?? ''; }
  set name(v) { this.setAttribute('name', v); }
  get type() { return this.getAttribute('type') ?? ''; }
  set type(v) { this.setAttribute('type', v); }
  get href() { return this.getAttribute('href') ?? ''; }
  set href(v) { this.setAttribute('href', v); }
  get src() { return this.getAttribute('src') ?? ''; }
  set src(v) { this.setAttribute('src', v); }
  get hidden() { return this.hasAttribute('hidden'); }
  set hidden(v) { if (v) this.setAttribute('hidden', ''); else this.removeAttribute('hidden'); }
  get disabled() { return this.hasAttribute('disabled'); }
  set disabled(v) { if (v) this.setAttribute('disabled', ''); else this.removeAttribute('disabled'); }
  get checked() { return this._checked !== undefined ? this._checked : this.hasAttribute('checked'); }
  set checked(v) { this._checked = !!v; }
  get value() {
    if (this._value !== undefined) return this._value;
    if (this.tagName === 'SELECT') {
      const opt = this.querySelector('option[selected]') || this.querySelector('option');
      return opt ? (opt.getAttribute('value') ?? opt.textContent) : '';
    }
    return this.getAttribute('value') ?? '';
  }
  set value(v) { this._value = String(v ?? ''); }
  get options() { return this.querySelectorAll('option'); }
  get attributes() { return [...this._attrs.entries()].map(([name, value]) => ({ name, value })); }
  getAttribute(k) { const v = this._attrs.get(k.toLowerCase()); return v === undefined ? null : v; }
  setAttribute(k, v) { this._attrs.set(k.toLowerCase(), String(v ?? '')); }
  removeAttribute(k) { this._attrs.delete(k.toLowerCase()); }
  hasAttribute(k) { return this._attrs.has(k.toLowerCase()); }
  toggleAttribute(k, force) {
    const has = this.hasAttribute(k);
    const on = force === undefined ? !has : !!force;
    if (on) this.setAttribute(k, ''); else this.removeAttribute(k);
    return on;
  }
  get textContent() { return this.childNodes.map((c) => c.textContent).join(''); }
  set textContent(v) {
    this.childNodes = [];
    const s = String(v ?? '');
    if (s) this.appendChild(new FakeText(s));
  }
  get innerText() { return this.textContent; }
  set innerText(v) { this.textContent = v; }
  get innerHTML() {
    return this.childNodes.map((c) => {
      if (c.nodeType === 3) return c.data;
      const attrs = [...c._attrs.entries()].map(([k, v]) => ` ${k}="${v}"`).join('');
      const tag = c.tagName.toLowerCase();
      return VOID_TAGS.has(tag) ? `<${tag}${attrs}>` : `<${tag}${attrs}>${c.innerHTML}</${tag}>`;
    }).join('');
  }
  set innerHTML(html) {
    this.childNodes = [];
    parseHtmlInto(this, html);
  }
  get outerHTML() {
    const attrs = [...this._attrs.entries()].map(([k, v]) => ` ${k}="${v}"`).join('');
    const tag = this.tagName.toLowerCase();
    return VOID_TAGS.has(tag) ? `<${tag}${attrs}>` : `<${tag}${attrs}>${this.innerHTML}</${tag}>`;
  }
  insertAdjacentHTML(pos, html) {
    const frag = new FakeFragment();
    parseHtmlInto(frag, html);
    if (pos === 'beforeend') this.appendChild(frag);
    else if (pos === 'afterbegin') {
      const first = this.firstChild;
      for (const c of [...frag.childNodes]) this.insertBefore(c, first);
    } else if (pos === 'beforebegin' && this.parentNode) {
      for (const c of [...frag.childNodes]) this.parentNode.insertBefore(c, this);
    } else if (pos === 'afterend' && this.parentNode) {
      const next = this.nextSibling;
      for (const c of [...frag.childNodes]) this.parentNode.insertBefore(c, next);
    }
  }
  matches(sel) { return matchSelector(this, sel); }
  closest(sel) {
    let cur = this;
    while (cur && cur.nodeType === 1) { if (cur.matches(sel)) return cur; cur = cur.parentNode; }
    return null;
  }
  querySelectorAll(sel) {
    const out = [];
    const walk = (n) => {
      for (const c of n.childNodes) {
        if (c.nodeType === 1) {
          if (c.matches(sel)) out.push(c);
          walk(c);
        }
      }
    };
    walk(this);
    return out;
  }
  querySelector(sel) { return this.querySelectorAll(sel)[0] ?? null; }
  getElementsByTagName(t) { return this.querySelectorAll(t); }
  getElementsByClassName(c) { return this.querySelectorAll(`.${c}`); }
  focus() { if (globalThis.document) globalThis.document.activeElement = this; }
  blur() { if (globalThis.document?.activeElement === this) globalThis.document.activeElement = null; }
  click() { this.dispatchEvent(new FakeEvent('click', { bubbles: true })); }
  select() {}
  scrollIntoView() {}
  scrollBy() {}
  showModal() { this.open = true; this.setAttribute('open', ''); }
  close() { this.open = false; this.removeAttribute('open'); }
  getBoundingClientRect() { return { left: 0, top: 0, right: 100, bottom: 40, width: 100, height: 40 }; }
  setCustomValidity() {}
  reportValidity() { return true; }
  checkValidity() { return true; }
}

class FakeEvent {
  constructor(type, init = {}) {
    this.type = type;
    this.bubbles = !!init.bubbles;
    this.cancelable = !!init.cancelable;
    this.detail = init.detail;
    this.defaultPrevented = false;
    this._stop = false;
    this.target = null;
    this.currentTarget = null;
  }
  preventDefault() { this.defaultPrevented = true; }
  stopPropagation() { this._stop = true; }
}

const docEl = new FakeElement('html');
const headEl = new FakeElement('head');
const bodyEl = new FakeElement('body');
docEl.appendChild(headEl);
docEl.appendChild(bodyEl);

const storageMap = new Map();
const fakeStorage = {
  getItem: (k) => (storageMap.has(String(k)) ? storageMap.get(String(k)) : null),
  setItem: (k, v) => { storageMap.set(String(k), String(v)); },
  removeItem: (k) => { storageMap.delete(String(k)); },
  clear: () => { storageMap.clear(); },
};

const fakeDocument = Object.assign(new FakeNode(9), {
  documentElement: docEl,
  head: headEl,
  body: bodyEl,
  title: '',
  activeElement: null,
  visibilityState: 'visible',
  createElement: (tag) => new FakeElement(tag),
  createElementNS: (_ns, tag) => new FakeElement(tag),
  createTextNode: (t) => new FakeText(t),
  createDocumentFragment: () => new FakeFragment(),
  getElementById: (id) => docEl.querySelector(`#${id}`),
  querySelector: (sel) => docEl.querySelector(sel),
  querySelectorAll: (sel) => docEl.querySelectorAll(sel),
});
docEl.parentNode = fakeDocument;
fakeDocument.childNodes.push(docEl);

const fakeWindow = {
  document: fakeDocument,
  location: { href: 'http://localhost:1420/', search: '', pathname: '/', hash: '', origin: 'http://localhost:1420' },
  localStorage: fakeStorage,
  sessionStorage: fakeStorage,
  navigator: { language: 'en-US', languages: ['en-US'], userAgent: 'node-test', clipboard: { writeText: async () => {} } },
  crypto: webcrypto,
  matchMedia: () => ({ matches: false, addEventListener() {}, removeEventListener() {} }),
  requestAnimationFrame: (fn) => setTimeout(() => fn(Date.now()), 0),
  cancelAnimationFrame: (id) => clearTimeout(id),
  getComputedStyle: () => ({ getPropertyValue: () => '' }),
  addEventListener: (t, fn) => fakeDocument.addEventListener(t, fn),
  removeEventListener: (t, fn) => fakeDocument.removeEventListener(t, fn),
  dispatchEvent: (ev) => fakeDocument.dispatchEvent(ev),
  innerWidth: 1280,
  innerHeight: 800,
  scrollTo() {},
  open() {},
  confirm: () => true,
  alert() {},
  HTMLElement: FakeElement,
  Node: FakeNode,
  Event: FakeEvent,
  CustomEvent: FakeEvent,
  DOMParser: class {
    parseFromString(str) {
      const d = new FakeElement('html');
      d.innerHTML = str;
      return { documentElement: d.firstElementChild || d, body: d, querySelector: (s) => d.querySelector(s), querySelectorAll: (s) => d.querySelectorAll(s) };
    }
  },
  MutationObserver: class { observe() {} disconnect() {} },
  ResizeObserver: class { observe() {} unobserve() {} disconnect() {} },
  IntersectionObserver: class { observe() {} unobserve() {} disconnect() {} },
};
fakeWindow.window = fakeWindow;
fakeWindow.self = fakeWindow;
fakeWindow.top = fakeWindow;
fakeWindow.parent = fakeWindow;

for (const [k, v] of Object.entries(fakeWindow)) {
  if (!(k in globalThis) || k === 'location' || k === 'navigator' || k === 'crypto') {
    Object.defineProperty(globalThis, k, { value: v, configurable: true, writable: true });
  }
}
globalThis.window = fakeWindow;
globalThis.document = fakeDocument;
globalThis.localStorage = fakeStorage;
globalThis.sessionStorage = fakeStorage;
globalThis.matchMedia = fakeWindow.matchMedia;
globalThis.requestAnimationFrame = fakeWindow.requestAnimationFrame;
globalThis.cancelAnimationFrame = fakeWindow.cancelAnimationFrame;
globalThis.getComputedStyle = fakeWindow.getComputedStyle;
globalThis.HTMLElement = FakeElement;
globalThis.Node = FakeNode;
globalThis.DOMParser = fakeWindow.DOMParser;
globalThis.MutationObserver = fakeWindow.MutationObserver;
globalThis.ResizeObserver = fakeWindow.ResizeObserver;
globalThis.IntersectionObserver = fakeWindow.IntersectionObserver;

// ---- Track unhandled errors ----
const uncaught = [];
process.on('uncaughtException', (e) => uncaught.push(e));
process.on('unhandledRejection', (e) => uncaught.push(e));

// ---- Boot dev mock and stores ----
await import('../src/dev/mock.js');
const { store } = await import('../src/store.js');
const { crestStore } = await import('../src/crest-store.js');
const { gameForPage, gameOf } = await import('../src/games.js');

await store.start();
await crestStore.start();

// Discover every page in src/pages/*.js that exports `render`
const pagesDir = join(root, 'src', 'pages');
const pageFiles = readdirSync(pagesDir)
  .filter((f) => f.endsWith('.js'))
  .filter((f) => /export\s+(?:async\s+)?function\s+render\b/.test(readFileSync(join(pagesDir, f), 'utf8')))
  .sort();

if (!pageFiles.length) {
  console.error('FAIL: no page modules found in src/pages/');
  process.exit(1);
}

const view = fakeDocument.createElement('main');
view.id = 'view';
fakeDocument.body.appendChild(view);

let failed = 0;
const tick = (ms = 25) => new Promise((r) => setTimeout(r, ms));

for (const file of pageFiles) {
  const id = file.replace(/\.js$/, '');
  const beforeErrs = uncaught.length;
  const host = fakeDocument.createElement('div');
  host.className = 'page-host';
  view.replaceChildren(host);
  const leaving = [];
  const owner = gameForPage(gameOf(), id) || gameOf();
  // Match main.js ctx shape exactly (notably NO ctx.onLeave; cleanup is render()'s return value).
  const ctx = {
    go: () => {},
    switchGame: () => {},
    chooseGame: () => {},
    game: owner,
    on(fn) {
      const off = store.subscribe(fn);
      leaving.push(off);
      return off;
    },
  };

  try {
    const mod = await import(`../src/pages/${file}`);
    const dispose = await mod.render(host, ctx);
    await tick(30);
    if (!host.childNodes.length && !host.innerHTML.trim()) {
      throw new Error('rendered empty host');
    }
    if (typeof dispose === 'function') dispose();
    for (const off of leaving) off();
    await tick(10);
    if (uncaught.length > beforeErrs) {
      throw uncaught[beforeErrs];
    }
    console.log(`PASS ${id}`);
  } catch (e) {
    failed++;
    console.error(`FAIL ${id}:`, e?.stack || e);
  }
}

console.log(failed ? `PAGE RENDER CHECK FAILED (${failed}/${pageFiles.length})` : `all ${pageFiles.length} pages rendered and cleaned up cleanly`);
process.exit(failed ? 1 : 0);
