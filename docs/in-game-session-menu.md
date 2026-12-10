# In-game player menu (#1159)

The goal is to reach players, co-op, profiles and save tools from the game window, so an external launcher can start Recompia directly.
This draft starts with a singleplayer handoff. It does not complete #1159.

## Baseline implementation

- [x] Send the running game a bounded snapshot of the existing profile list, without account credentials or save paths.
- [x] Show the current player and a next-start player selector in the game's Settings > Players & Online tab.
- [x] Apply queues the choice; Discard keeps the previous choice. The running account and save stay in place.
- [x] After a clean exit, validate the request and use the existing profile backend to select that player for the next start.
- [x] Support the same handoff through the launcher window and through `--play`.
- [x] Isolate requests per process launch, discard requests after crashes, and exclude co-op.
- [x] Build the launcher, runtime DLL and game executable; run the existing launcher checks and handoff regression tests.

## Before direct launch can replace the launcher window

- [ ] Offer a controller-friendly player picker before any save or player identity is loaded.
- [ ] Define and implement a save-and-restart transition for changing player or mode from a running game.
- [ ] Add profile creation, rename and removal through the same profile backend used by the launcher.
- [ ] Add co-op group selection, invitations, relay lifetime and local multi-window orchestration through the existing co-op backend.
- [ ] Add save import, backups and restore with the existing checks and confirmations, while the affected game process is stopped.
- [ ] Add translations and finish the menu's presentation and input hints.
- [ ] Playtest Apply, Discard, clean exit, crash, controller navigation, Unicode names and singleplayer/co-op boundaries on Windows, Linux and handhelds.
- [ ] Coordinate the separate RecompLauncher PR for `start.args: ["--play"]` and the removal of per-player settings.

## Maintenance boundary

The Rust launcher remains the owner of profile records, save locations, per-player files and launch preparation. The runtime receives only
profile IDs and display names and writes a next-player request. It never parses `profiles.json`, edits an account UID or moves saves.
Both the window and `--play` use `play_run::Run`, so they share the same handoff and profile implementation.

Each singleplayer launch gets its own temporary directory. `RECOMPIA_SESSION_DIR` points only the child at it. The directory contains
`players.bin`, an immutable snapshot, and optionally `next-player`, an atomically written profile ID. Co-op children have that environment
variable removed. The directory is removed when the supervisor finishes; a leftover directory from an interrupted supervisor is never read
by a later run.

`players.bin` version 1 consists of the eight bytes `RCPPLY01`, then little-endian u32 active index and profile count, then two
length-prefixed UTF-8 strings per profile (ID, display name). Limits are 256 profiles, 64 bytes per ID, 256 bytes per name and 128 KiB
for the whole file. `next-player` is one of those IDs followed by a newline, at most 65 bytes. Unknown versions and malformed data disable
the selector. This is a private launcher/runtime protocol, independent of save formats and multiplayer messages.

Only a clean singleplayer exit may apply a request, after the game, cloud gateway and backup watcher have stopped. The supervisor checks
that no game process is running, that the active profile has not changed, and that the requested profile still has the identity from the
snapshot. It then calls `profiles::select_named`, invalidates the cloud sign-in cache and refreshes the mod plan, as the profile picker does.
There is no automatic restart in this baseline: the player closes the game normally and starts it again.

The baseline extends the existing Online tab because the game's tab bar already uses all 16 cells. Its online settings retain their
existing model. The external launch manifest remains unchanged until the complete replacement is ready.
