// The SteamGridDB hero each fixed look shows: the one the player picked in Settings (per PC, in localStorage), else the look's own
// (games.js LOOKS). themes.js paints it, settings-schema.js credits its artist, pages/settings/look-art.js picks it.
import { LOOKS } from './games.js';

const KEY = 'lookChoice';   // { [look]: { url, artist, position } }
const PICKED_POSITION = '50% 35%';   // a picked hero has no tuned position: the middle, a little above

const read = () => { try { return JSON.parse(localStorage.getItem(KEY)) || {}; } catch { return {}; } };

/** The art look `look` shows: { url, artist, position }, or null for a look with none. */
export const chosenArt = (look) => read()[look] ?? LOOKS[look]?.arts[0] ?? null;

/** Picks a hero ({ url, artist }) for look `look`; null goes back to the look's own. */
export function setChosenArt(look, hero) {
  const all = read();
  const arts = LOOKS[look]?.arts ?? [];
  const linked = arts.find((a) => a.url === hero?.url);
  if (!hero || linked === arts[0]) delete all[look];
  else all[look] = linked ? { url: linked.url, artist: linked.artist, position: linked.position } : { url: hero.url, artist: hero.artist, position: PICKED_POSITION };
  try { localStorage.setItem(KEY, JSON.stringify(all)); } catch { /* the pick lasts until the launcher closes */ }
}
