// Settings > Background: the SteamGridDB hero a game with a look of its own shows (look-art.js keeps the pick, themes.js paints it). Every
// player gets the heroes games.js links; a player's own API key adds the rest of the game's (griddb_api.rs). Each preview is fetched and
// kept by griddb.rs.
import { convertFileSrc } from '@tauri-apps/api/core';
import { api } from '../../api.js';
import { LOOKS, gameOf } from '../../games.js';
import { t } from '../../i18n.js';
import { chooseLookArt } from '../../themes.js';
import { askText, toast } from '../../ui.js';

const previewUrl = (path) => { try { return convertFileSrc(path, 'griddb-data'); } catch { return `griddb-data://localhost/${path}`; } };

export function createLookArtActions(h) {
  const { st } = h;
  const look = () => gameOf(st.game)?.look ?? null;
  st.lookArt = { hasKey: false, heroes: [], page: 0, more: false, loading: false };

  const withPreviews = (heroes) => Promise.all(heroes.map(async (hero) => ({ ...hero, src: previewUrl(await api.griddbThumb({ url: hero.thumb }).catch(() => '')) })));

  async function loadPage(page) {
    const id = LOOKS[look()]?.griddbGame;
    if (!id || !st.lookArt.hasKey || st.lookArt.loading) return;
    st.lookArt.loading = true;
    h.draw();
    try {
      const got = await api.griddbHeroes({ game: id, page });
      const fresh = got.heroes.filter((hero) => !st.lookArt.heroes.some((had) => had.url === hero.url));
      Object.assign(st.lookArt, { heroes: [...st.lookArt.heroes, ...(await withPreviews(fresh))], page, more: got.more });
    } catch (e) {
      toast(String(e), 'error');
    }
    st.lookArt.loading = false;
    h.draw();
  }

  /** The linked heroes, then (with a key) the game's others. */
  async function load() {
    if (!look()) return;
    st.lookArt.heroes = await withPreviews(LOOKS[look()].arts);
    st.lookArt.hasKey = await api.griddbHasKey().catch(() => false);
    h.draw();
    await loadPage(0);
  }

  return {
    load,
    actions: {
      async 'griddb-key'() {
        const key = await askText({ title: t('SteamGridDB API key'), body: t('Your key stays on this PC and is sent only to SteamGridDB.'), label: t('SteamGridDB API key'), ok: t('Save'), max: 64 });
        if (!key) return;
        await api.griddbSetKey({ key });
        await load();
      },
      async 'griddb-key-remove'() {
        await api.griddbSetKey({ key: '' });
        Object.assign(st.lookArt, { hasKey: false, more: false });
        await load();
      },
      async 'look-art-pick'(i) {
        await chooseLookArt(look(), st.lookArt.heroes[Number(i)] ?? null);
        h.draw();
      },
      'look-art-more': () => loadPage(st.lookArt.page + 1),
    },
  };
}
