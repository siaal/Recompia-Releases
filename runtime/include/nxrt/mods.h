// SPDX-License-Identifier: GPL-3.0-or-later
// The mods host: runs Modtopia mods (third_party/modtopia, MIT; its docs/HOST.md is the contract) on the game. Game-independent: the game
// supplies its folders and the host's name through game::Info::mods (nxrt/game.h) and calls the entry points below at the right moments.
//
//   start()            once, after the game's modules are mapped and linked and before its first instruction: writes the embedded mappings,
//                      finds the mods, lays the data mods over the RomFS (services fsapi::set_romfs_overlays, under [fs] romfs_mod),
//                      registers the code mods' hook points at the sites the game build has (game::ModHost::hooks_built), starts the code
//                      mods, applies the mods' patches to the game's files and checks the data mods. Without a mods folder it does nothing
//                      but log one line, and the game runs exactly as without the host. Code the player has not allowed in the launcher
//                      (MT_MOD_NEW_CODE on a mod that is on) never runs: then no code mod runs this time and code mods' files wait too;
//                      the player's saved switches stay; each such mod's MtModInfo.message says why, and a message over the picture
//                      (nxrt/notices.h) names each new one. With [mods] off (env NXRT_MODS_OFF) it loads nothing and touches nothing of the
//                      mods: a start without mods, logged and noticed over the picture.
//   frame()            once a game frame, on the game's thread (the core's FrameStart, AreaEntered, SaveLoaded, and a SaveWritten for each
//                      save committed since the last frame).
//   SaveWritten        after each save data commit: the fs listener (services fsapi::set_save_commit_listener) only queues it on whatever
//                      thread committed, and frame() posts it on the game's thread, so a mod's handlers never run on two threads at once.
//   gameplay_mods()    for Link Play: mods with scope = "all", "id@version", sorted. A game appends them after its own features in
//                      the session's mods fingerprint (services ldnapi::set_coop_mods), so two hosts refuse the same mismatches.
//   host_mods()        for Link Play: mods with scope = "host" (only the host needs these; guests follow the host), "id@version", sorted.
//   loader()           the core itself, for a mod list and mod settings (modtopia/modtopia_host.h: mt_loader_count, mt_setting_*, ...).
//   started_without()  true when this start runs without mods ([mods] off), so a mod list can say why it is empty.
//   locked(id)         the launcher keeps this mod on ([mods] locked, ids): a mod list must not switch it off.
//   setting_locked(id, key)  the launcher keeps this setting of a mod on ([mods] locked_settings, `id:key`): a mod list must not change it.
//                      Both lists are the launcher's (it writes them into the ini); this host names no mod. Read at start.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct MtBackend;
struct MtLoader;   // modtopia/modtopia_host.h
struct MtModInfo;
struct MtOptions;
struct MtSettingInfo;

namespace nxrt::mods {

struct CoreApi {
    MtLoader* (*loader_new)(const MtOptions*, const MtBackend*);
    void (*loader_free)(MtLoader*);
    int (*loader_scan)(MtLoader*);
    int (*loader_start)(MtLoader*);
    void (*loader_frame)(MtLoader*);
    void (*loader_save_written)(MtLoader*);
    int (*hook_dispatch)(MtLoader*, uint64_t, void*);
    int (*loader_overlay_count)(MtLoader*);
    const char* (*loader_overlay_root)(MtLoader*, int);
    const char* (*loader_overlay_mod)(MtLoader*, int);
    void (*loader_check_data)(MtLoader*);
    int (*loader_apply_patches)(MtLoader*);
    int (*loader_point_count)(MtLoader*);
    int (*loader_point)(MtLoader*, int, uint64_t*, int*, const char**, const char**);
    void (*loader_note)(MtLoader*, const char*, const char*);
    int (*loader_count)(MtLoader*);
    const MtModInfo* (*loader_info)(MtLoader*, int);
    int (*loader_find)(MtLoader*, const char*);
    int (*loader_set_enabled)(MtLoader*, const char*, int);
    int (*loader_save_list)(MtLoader*);
    int (*setting_count)(MtLoader*, int);
    const MtSettingInfo* (*setting_info)(MtLoader*, int, int);
    int (*setting_get_text)(MtLoader*, int, int, char*, size_t);
    double (*setting_get_number)(MtLoader*, int, int);
    int (*setting_set_number)(MtLoader*, int, int, double);
    int (*setting_set_text)(MtLoader*, int, int, const char*);
    int (*loader_gameplay_mods)(MtLoader*, void (*)(void*, const char*), void*);
    int (*loader_host_mods)(MtLoader*, void (*)(void*, const char*), void*);
};
const CoreApi& core_api();

struct StartOptions {
    const char* host_version = "";   // the build's version, shown to mods after game::ModHost::host ("Recompia 0.12.0")
};

void start(const StartOptions& opt);
void frame();
std::vector<std::string> gameplay_mods();   // empty when no scope = "all" mod is on (or before start)
std::vector<std::string> host_mods();       // empty when no scope = "host" mod is on (or before start)
MtLoader* loader();                         // nullptr when no mods folder was found, or this start runs without mods (or before start)
bool started_without();                     // this start runs without mods ([mods] off)
bool locked(const char* id);
bool setting_locked(const char* id, const char* key);

}  // namespace nxrt::mods
