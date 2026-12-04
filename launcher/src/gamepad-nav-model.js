// Controller navigation, the pure part: which way a pad is pushed, which buttons just went down, and which control is next in a direction.
// No DOM here, so it runs under plain node (scripts/test-gamepad-nav.mjs). The glue is gamepad-nav.js.

export const STICK_ON = 0.55;     // a stick this far over counts as a push (and a d-pad)
export const FIRST_REPEAT_MS = 420;
export const REPEAT_MS = 130;

// Standard-mapping button numbers (the browser's "standard" gamepad layout, which Steam Input and the XInput pads use).
export const BTN = { A: 0, B: 1, X: 2, Y: 3, LB: 4, RB: 5, LT: 6, RT: 7, BACK: 8, START: 9, UP: 12, DOWN: 13, LEFT: 14, RIGHT: 15 };

/** What a pad is doing now: { dir: 'up'|'down'|'left'|'right'|null, down: Set of button numbers, scroll: -1..1 (right stick, + = down) }. */
export function readPad(pad) {
  const out = { dir: null, down: new Set(), scroll: 0 };
  if (!pad) return out;
  (pad.buttons || []).forEach((b, i) => { if (b && (b.pressed || b.value > 0.5)) out.down.add(i); });
  const ax = (i) => (pad.axes && Math.abs(pad.axes[i]) > 0.01 ? pad.axes[i] : 0);
  const lx = ax(0), ly = ax(1);
  if (out.down.has(BTN.UP)) out.dir = 'up';
  else if (out.down.has(BTN.DOWN)) out.dir = 'down';
  else if (out.down.has(BTN.LEFT)) out.dir = 'left';
  else if (out.down.has(BTN.RIGHT)) out.dir = 'right';
  else if (Math.max(Math.abs(lx), Math.abs(ly)) >= STICK_ON) out.dir = Math.abs(lx) > Math.abs(ly) ? (lx < 0 ? 'left' : 'right') : (ly < 0 ? 'up' : 'down');
  const ry = ax(3);
  out.scroll = Math.abs(ry) >= 0.2 ? ry : 0;
  return out;
}

/** The buttons that are down in `cur` and were not in `prev` (both from readPad). */
export function newlyDown(prev, cur) {
  const out = [];
  for (const b of cur.down) if (!prev || !prev.down.has(b)) out.push(b);
  return out;
}

/** Turns a held direction into steps: one at once, then after FIRST_REPEAT_MS every REPEAT_MS. state is kept by the caller: { dir, since, last }. */
export function repeatStep(state, dir, now) {
  if (!dir) { state.dir = null; return false; }
  if (state.dir !== dir) { state.dir = dir; state.since = now; state.last = now; return true; }
  if (now - state.since >= FIRST_REPEAT_MS && now - state.last >= REPEAT_MS) { state.last = now; return true; }
  return false;
}

const centre = (r) => ({ x: (r.left + r.right) / 2, y: (r.top + r.bottom) / 2 });

/**
 * The control to go to from `from` in a direction. Rects are { left, top, right, bottom }. A candidate has to lie in that direction
 * (its centre past the edge of `from` on that side, or past its centre when they overlap); the nearest wins, with a sideways miss counting
 * double so a row of buttons is walked along before jumping to another row. Returns an index into `rects` or -1.
 */
export function pickNext(from, rects, dir) {
  const f = centre(from);
  let best = -1, bestScore = Infinity;
  rects.forEach((r, i) => {
    if (r === from) return;
    const c = centre(r);
    let along, across;
    if (dir === 'right') { along = r.left >= from.right - 1 ? r.left - from.right : c.x - f.x; across = Math.abs(c.y - f.y); if (c.x <= f.x) return; }
    else if (dir === 'left') { along = r.right <= from.left + 1 ? from.left - r.right : f.x - c.x; across = Math.abs(c.y - f.y); if (c.x >= f.x) return; }
    else if (dir === 'down') { along = r.top >= from.bottom - 1 ? r.top - from.bottom : c.y - f.y; across = Math.abs(c.x - f.x); if (c.y <= f.y) return; }
    else if (dir === 'up') { along = r.bottom <= from.top + 1 ? from.top - r.bottom : f.y - c.y; across = Math.abs(c.x - f.x); if (c.y >= f.y) return; }
    else return;
    const score = Math.max(0, along) + 2 * across;
    if (score < bestScore) { bestScore = score; best = i; }
  });
  return best;
}

/** The next index in a list of n, wrapping: step is +1 or -1. */
export function cycle(i, n, step) {
  if (n <= 0) return -1;
  return ((i < 0 ? (step > 0 ? -1 : 0) : i) + step + n) % n;
}

/** A pad as readPad reads it, from the launcher's own pad reader (src-tauri/src/pad.rs `pad-state`): { connected, buttons: [bool x17] in
 *  standard order, axes: [lx, ly, rx, ry] }. Null when it reports none. Used where the webview has no Gamepad API (WebKitGTK on Linux). */
export function nativePad(state) {
  if (!state || !state.connected) return null;
  return {
    connected: true,
    buttons: (state.buttons || []).map((on) => ({ pressed: !!on, value: on ? 1 : 0 })),
    axes: [...(state.axes || [])],
  };
}

// ---- the controller's own button labels -------------------------------------------------------------------------------------------
// The standard mapping numbers buttons by position (button 0 is the bottom face button on every pad), so a hint names the label printed
// at that position on the pad in use: a PlayStation pad's cross, a Nintendo pad's B. Xbox-style labels for everything else: Xbox and
// XInput pads, Steam Input's virtual pad and the Steam Deck (whose buttons read A B X Y where an Xbox pad's do).

/** The family of a pad from its name and USB vendor id: 'ps' (Sony), 'ns' (Nintendo) or 'xbox'. `id` is the Gamepad API's id, which
 *  Chromium and WebView2 end with "Vendor: 054c Product: 0ce6" and Firefox starts with "054c-0ce6-"; `vendor` is pad.rs's number when known. */
export function padFamily(id = '', vendor = null) {
  const s = String(id);
  const m = /vendor:\s*([0-9a-f]{4})/i.exec(s) || /^([0-9a-f]{4})-[0-9a-f]{4}-/i.exec(s);
  const v = vendor ?? (m ? parseInt(m[1], 16) : null);
  if (v === 0x054c) return 'ps';
  if (v === 0x057e) return 'ns';
  if (v != null) return 'xbox';
  // names only (WebKit gives no ids): Sony's pads call themselves "Wireless Controller"
  if (/dualsense|dualshock|playstation|ps[345]\b|^wireless controller/i.test(s)) return 'ps';
  if (/nintendo|pro controller|joy-?con|switch/i.test(s)) return 'ns';
  return 'xbox';
}

/** What each family prints on the buttons the hints use, by standard-mapping position (A = bottom, B = right, X = left, Y = top). */
export const PAD_LABELS = {
  xbox: { A: 'A', B: 'B', X: 'X', Y: 'Y', LB: 'LB', RB: 'RB', LT: 'LT', RT: 'RT', Start: '≡' },
  ps: { A: '✕', B: '○', X: '□', Y: '△', LB: 'L1', RB: 'R1', LT: 'L2', RT: 'R2', Start: '≡' },
  ns: { A: 'B', B: 'A', X: 'Y', Y: 'X', LB: 'L', RB: 'R', LT: 'ZL', RT: 'ZR', Start: '+' },
};

/** The label of a hint button (a PAD_LABELS key) on a family's pad; an unknown family reads as Xbox, an unknown button as itself. */
export const padLabel = (family, button) => (PAD_LABELS[family] ?? PAD_LABELS.xbox)[button] ?? button;
