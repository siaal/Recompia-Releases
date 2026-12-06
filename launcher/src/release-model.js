// What every game released on GitHub (Zonith, Crest) shows of its releases the same way: a tag as a version and a download's size.
// Pure, so the model tests run it with node.
import { t } from './i18n.js';

/** The version a tag or release name stands for, without the v ('v0.5.0' -> '0.5.0'). */
export const versionOf = (tag) => String(tag ?? '').replace(/^v(?=\d)/i, '');

/** "1.5 GB download" for a size in bytes, or '' when unknown. */
export function sizeLine(bytes) {
  if (!bytes) return '';
  const gb = bytes / 2 ** 30;
  const size = gb >= 1 ? `${gb.toFixed(1)} GB` : `${Math.max(1, Math.round(bytes / 2 ** 20))} MB`;
  return t('{size} download', { size });
}

/** The releases What's New lists: newest first, prereleases left out unless asked for. */
export function notesOf(status, { prerelease = false } = {}) {
  return (status?.releases ?? []).filter((r) => prerelease || !r.prerelease);
}
