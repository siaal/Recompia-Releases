// A Settings view of its own on another page: draws one section that is not among Settings' pills (settings-schema.js NATIVE_MODS on the
// Mods page) with the Settings page's own state, rows, drawer, writer and controls, so its rows read and save exactly as they do there.
// It wires only what such a section's rows need (their own controls, no action buttons). `el` must hold `#set-saved` and `#set-body`,
// which the drawer and the writer look for; the page that mounts it never shows Settings at the same time.
import '../settings.css';
import { api } from '../../api.js';
import { createState, env } from './state.js';
import { createDrawer } from './draw.js';
import { createWriter } from './writer.js';
import { createControls } from './controls.js';

/** Reads the settings and draws `section` into `el`; returns { draw, dispose }. */
export async function mountPanel(el, ctx, section) {
  const [dump, cfg] = await Promise.all([api.readSettings(), api.getConfig()]);
  const st = createState({ dump, cfg, dlss: null, overview: null, promptIcons: null, sections: [section] }, ctx);
  const drawer = createDrawer(el, st);
  const writer = createWriter(el, st, drawer.draw);
  const h = { el, ctx, st, draw: drawer.draw, env: () => env(st), ...writer };
  const controls = createControls(h, null);   // no row of a panel section asks for DLSS

  el.addEventListener('change', (e) => controls.onChange(e.target));
  el.addEventListener('input', (e) => controls.onInput(e.target));

  // the game writes its settings as it leaves: read them again then, as Settings does
  let wasActive = h.env().gameBusy;
  const off = ctx.on(() => {
    const active = h.env().gameBusy;
    if (wasActive && !active) writer.reload().catch((e) => console.error(e));
    else drawer.draw();
    wasActive = active;
  });

  drawer.draw(true);
  return {
    draw: drawer.draw,
    dispose() {
      off?.();
      drawer.dispose();
      writer.dispose();
    },
  };
}
