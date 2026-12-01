// SPDX-License-Identifier: GPL-3.0-or-later
// The rows of the notice posters (pkp_coop_posters.h): every call site of the contents notifier 0x1353a0, 39 in all, by the notifier's
// return address (RE-Q2-Q4.md Q2 table; main offsets). Included by pkp_coop_posters.cpp.
//
// Every process posts its own player's notices and its own scheduler takes them (slice R14); what they queue runs where the record
// claims say (pkp_coop_claims.h). The rows:
//   ROW(name, entry, ret, kind, list, why)    a claimed row whose trigger list is known (the notifier's x1 is checked against it)
//   NOTE(name, entry, ret, kind, why)         a claimed row whose list is not checked
//   LOCAL(name, entry, ret, kind, why)        per player: the records its notice queues act on the notifying process's own player (a
//                                             stage entry's warps, RE-Q7-Q9 Q9.2), so they run on every process with no claim
// Three posters return at the visitor test before they write the block (every co-op member is a visitor): 0x1355ec (talked to),
// 0x135ed8 (a move hits a creature), 0x1363dc (kind 26). Their tests answer as the host on a member (pkp_coop_role_table.inc), so
// their notices reach the member's own notifier. The posters that skip a visitor by design (the authority's world upkeep) post on
// the authority alone, and their records run there.

// ---- 0: a stage's entry ----
LOCAL("stage entry", 0xb4240, 0xb44a0, 0, "per player: its own stage entry")
// ---- 1: talked to (its visitor test 0x135630 answers as the host on a member) ----
ROW("talked to", 0x1355ec, 0x135680, 1, 4, "the talking player's own")
// ---- 2: an event ended ----
ROW("ended scene", 0x1356b8, 0x135700, 2, 5, "the player who played the scene")
ROW("ended id", 0x135720, 0x135768, 2, 5, "the player who played the event")
ROW("ended n", 0x135788, 0x1357d0, 2, 5, "the player who played the event")
// ---- 3 ----
NOTE("scene and character", 0x1357f0, 0x135854, 3, "caller's role branch not read (RE Q2)")
// ---- 4: a value (< 500) ----
ROW("kind 4", 0x135874, 0x1358bc, 4, 7, "the acting player's own")
// ---- 5: an object placed (pkp_coop_placement.cpp has its own hook on 0x13596c) ----
NOTE("block placed", 0x1358dc, 0x135934, 5, "caller's role branch not read (RE Q2)")
NOTE("object placed", 0x13596c, 0x1359d8, 5, "own hook (placement::on_placed_notice: the host's world places it)")
// ---- 6 ----
ROW("kind 6", 0x135a18, 0x135a60, 6, 9, "the acting player's own")
// ---- 7 ----
NOTE("kind 7 block", 0x135a84, 0x135ad8, 7, "caller's role branch not read (RE Q2)")
NOTE("kind 7 object", 0x135b00, 0x135b54, 7, "caller's role branch not read (RE Q2)")
NOTE("kind 7 move", 0x1360f0, 0x13614c, 7, "caller's role branch not read (RE Q2)")
// ---- 8 ----
NOTE("kind 8", 0x136174, 0x1361ac, 8, "caller's role branch not read (RE Q2)")
// ---- 9: the authority's world upkeep ----
NOTE("kind 9 (0x17d6b4)", 0x17d6b4, 0x17d86c, 9, "world upkeep: the poster skips on a visitor by design")
NOTE("kind 9 (0x1f21b8)", 0x1f21b8, 0x1f25fc, 9, "world upkeep: the poster skips on a visitor by design")
// ---- 10, 11: an item got, an item used ----
ROW("item got", 0x135b7c, 0x135bc8, 10, 30, "the player who got it")
ROW("item used", 0x135bec, 0x135c38, 11, 31, "the player who used it")
// ---- 12 ----
NOTE("kind 12", 0x135c5c, 0x135cd0, 12, "caller's role branch not read (RE Q2)")
// ---- 14: an object used ----
ROW("used with mode", 0x135cf4, 0x135d64, 14, 14, "the player who used it")
ROW("used", 0x135d80, 0x135ddc, 14, 15, "the player who used it")
// ---- 15 ----
ROW("kind 15", 0x135e00, 0x135e48, 15, 16, "the acting player's own")
// ---- 17: the authority's world upkeep ----
NOTE("kind 17", 0x1f9f60, 0x1fa098, 17, "world upkeep: the poster skips on a visitor by design")
// ---- 18: a move used ----
ROW("move used", 0x135e6c, 0x135eb4, 18, 19, "the player who used the move")
// ---- 19: a move hits (0x135ed8's visitor test 0x135f28 answers as the host on a member) ----
ROW("move hit creature", 0x135ed8, 0x135fc8, 19, 20, "the player whose move hit")
ROW("move hit object", 0x135fe8, 0x136044, 19, 20, "the player whose move hit")
ROW("move hit block", 0x13606c, 0x1360c8, 19, 20, "the player whose move hit")
// ---- 20..23 ----
NOTE("kind 20", 0x1361c4, 0x13620c, 20, "caller's role branch not read (RE Q2)")
NOTE("kind 21", 0x136230, 0x136278, 21, "caller's role branch not read (RE Q2)")
NOTE("kind 22", 0x13629c, 0x1362e4, 22, "caller's role branch not read (RE Q2)")
NOTE("building done", 0x136308, 0x13634c, 23, "own hook (pkp_coop_builddone.cpp: the authority raises it for a member's building)")
// ---- 25, 26 (0x1363dc's visitor test 0x136420 answers as the host on a member) ----
ROW("kind 25", 0x136370, 0x1363b8, 25, 26, "the acting player's own")
ROW("kind 26", 0x1363dc, 0x136470, 26, 27, "the acting player's own")
// ---- 27, 28 ----
LOCAL("kind 27", 0x1364a4, 0x1364dc, 27, "per player: input mode")
LOCAL("pane", 0x1364f4, 0x13652c, 28, "per player: its own UI pane")
// ---- 29: fed (an own hook: a creature, its eat) ----
NOTE("fed", 0x136548, 0x13661c, 29, "own hook (on_fed: the authority's creature eats; no record waits on kind 29)")
// ---- 30, 31, 35 ----
NOTE("kind 30", 0x13664c, 0x1366e0, 30, "already reaches the authority: talk-end event 0x1e via 0x2197a0")
NOTE("kind 31", 0x13a2b8, 0x13a3f8, 31, "effect-command flag setters: whether they run on the authority for a member is unread (RE Q2)")
LOCAL("kind 35", 0x1f97d0, 0x1f9a58, 35, "per player: its own clock")
