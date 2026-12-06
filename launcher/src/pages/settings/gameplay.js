// Gameplay: the way from Settings > Gameplay to the same rows on the Mods page (Native mods, settings-schema.js NATIVE_MODS).
export function createGameplayActions(h) {
  return {
    actions: {
      'native-mods': () => h.ctx.go('mods', { tab: 'native' }),
    },
  };
}
