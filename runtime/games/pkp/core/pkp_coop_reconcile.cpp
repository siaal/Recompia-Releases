// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's stuck-record reconcile on the authority (pkp_coop_internal.h; RE: modding-docs
// coop-v2/robustness/RE-Q17-Q22.md Q17, robustness PLAN R13). One generic check "a record waits on a state that is already true",
// in three shapes, replacing the hand lists of the lost scenes (pkp_coop_contents.cpp's kLost), the stuck building chain
// (pkp_coop_builddone.cpp's kStuck) and the stuck town walks (pkp_coop_repairs.cpp's kWalks). It reads the game's own records:
// the pool of every loaded content's record, its progress and its action list (layout::kContents*), so no quest, box, press, level
// or "none of" column is needed: if the record ran, its condition held once.
//
//   S  a spent record whose scene never played. A mode-0 record whose progress says it ran its last action (state 2) and whose action
//      list queues a scene (command 2000) that this save never played: the game's event queue refused the scene (0x45d5a0 drops it,
//      0x12b544 is void) and the record is gone for good. The scene is asked for with the contents' own retry (contents::ask_scene,
//      Polled), one scene at a time in the content's record order (a record that took a press for a scene before it blocks the next
//      one's; the scene that plays moves the story on). A scene is asked for once per area entry, only in a session (the retry
//      lives there). A repeatable scene would look lost too: the detection line shows the scene row's byte +0x20 (not known to
//      tell them apart) so the first tester log settles it.
//   E  a listed record waiting for a notice that already happened. A record in the "scene ended" list (SC+0x8d0e0) whose condition has
//      the leaf 0x3fc for a scene that played, or in the "building completed" list (SC+0xdb778) with the leaf 0x5eb for a building
//      that stands finished here, never got its notice (its content was not armed then, or the notice was lost): the game's own
//      notice is posted again (0x1356b8 / 0x136308) and the game evaluates the whole condition, so nothing runs unless the AND / OR holds.
//      A notice is not posted when a mode-1 (edge) record listens for it too: that record would run again.
//   W  a walk that never arrived. A listed polled record that waits on "record R1 ran" (leaf 0x1) and on a character in a box (leaf
//      0xd52), where R1 is spent and its action is the walk (0xdc3, the contents command 0x12cb40 -> 0x11a544): the walk is issued
//      again with R1's own words (a walk issued while the character was held as an escort, or ended by a talk on the way, stays lost).
//   T  a spent record's story talk not in place (talks_of_content; the saves of 0.22.2 and older, where a member's run never made its
//      0x7da on the authority). Its action list is read with pkp_contents_actions.h (all lengths), not the table below. Also a waited
//      talk (waited_talk): the character, the professor included, holds none of this content's, while a record not spent waits on
//      the end of the spent records' talk scene, which never played here (0.24.0 and older: a member's professor talk not forwarded).
//   F  a spent record's content flag step not in place (flags_of_content, read with shape T; the saves of 0.24.0 and older, where a
//      member's run never made its content-state steps on the authority: pkp_coop_content_state.cpp). The step is run again
//      through the game's own handler, so the content's records that wait on the flag (leaf 0xa) match here again. Counter and
//      timer steps of spent records are only logged: an add has no target value the save could be checked against.
//   R  a done record without its ran bit (shape_ran; saves from before the claims' spend set it, a member having run the record): a
//      mode-0 record at progress state 2, or one with its +0x2c done bit, whose progress +0xe bit 1 is clear. A record waiting on it
//      ("record R ran", leaf 0x1, 0x1266a0) never matches; the bit is set as the game's queue sets it. Runs first in each scan.
//
// The slow pass (every kSlow seconds in a session, once the area is settled and it is a safe moment, on every process): the same scan,
// except that every content with a record under an open Record claim (the lease table's, on the authority) or a queued record
// (running or parked here) is left out whole, and that a member runs only shape R (a ran bit; no scene, notice, walk or talk is made
// on a member: those belong to the authority). A walk is issued at most once per record and session by it. Every pass logs its
// start (how late), what it held back and why, what it read and every fix; every fix is also a flight repair (pkp_coop_flight.h).
//
// When: once per area entry, kAfter seconds after the area settled (the contents' arming and the spawns ran), at a safe moment (no
// talk, group move, event or stage-change request, the scheduler can take a notice), and only on the acting authority. Every
// detection and every repair is one journal line "stuck record" (shape, content, record, what was read, what was done), and each
// scan logs how many records it read in how many entries. The game's layout is checked on the way: a pool record whose entry index,
// id or action pointer does not match its content file's header is skipped and counted, never acted on.
// An action list is read with the lengths of the actions the scan needs (actions.md section 0) and stops at the first id it does not
// know (0xbcc's length differs per file): a scene after an unknown action is not seen.
#include "core/pkp_contents_actions.h"
#include "core/pkp_contents_lists.h"
#include "core/pkp_contents_state.h"
#include "core/pkp_coop_claims.h"
#include "core/pkp_coop_flight.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_lease.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::reconcile {

namespace {

constexpr const char* kTag = "pkp";
constexpr double kSlow = 120.0;            // seconds between the slow passes in a session
constexpr size_t kHeldLines = 32;          // held-back lines written per slow pass
constexpr double kAfter = 8.0;             // seconds after the area settled: the arming and the records' own run had their turn
constexpr uint32_t kActionMax = 32;        // actions read per record
constexpr uint32_t kFileRecordMax = 1024;  // a content file's headers (and an entry's records) walked at most
constexpr size_t kPostMax = 8;             // notices posted per scan
constexpr size_t kWalkMax = 4;             // walks issued per scan
constexpr size_t kAskedMax = 64;           // scenes asked for in this area entry, kept at most
constexpr uint64_t kLeafBytes = 32;        // a lone leaf's bytes read
constexpr uint64_t kPolledLists = 3;       // the scheduler's polled lists (SC + 0x786b8, lists 0..2)
constexpr uint32_t kActTalk = 0x7da;       // [0x7da, data id, scene]: a character's story talk (0x12b634)
constexpr uint32_t kActRequestByte = 0xbc1;   // [0xbc1, request, a, b]: a request's state step

// An action's length in words (the id included), 0 when the scan does not know it (actions.md section 0).
uint32_t action_words(uint32_t id) {
    switch (id) {
    case layout::kActPlayScene: return 2;
    case layout::kActWalk: return 6;
    case 0x3e8: return 7;
    case 0x3f2: return 6;
    case 0xc1e: case 0x4a6: return 5;
    case 0xdac: case 0xbea: case 0x1869f: return 3;
    default: return 0;
    }
}

struct Action {
    uint32_t id;
    uint64_t at;   // the action's first word
};

// One pool record of an active entry, read.
struct Rec {
    uint64_t addr = 0;   // the pool record
    uint16_t content = 0;
    uint32_t id = 0, mode = 0;
    bool spent = false;
    bool done = false;    // spent, or its +0x2c done bit (an edge record that ran)
    uint64_t progress = 0;
    std::vector<Action> actions;
};

struct Todo {
    uint16_t content;
    uint32_t record, scene;
};

struct State {
    bool settled = false, due = false;
    uint8_t due_stage = 0;
    double due_at = 0.0;
    std::vector<Todo> scenes;     // shape S, in the order they are asked for
    uint32_t current = 0;         // the scene asked for last, while the retry still holds it (0: none)
    std::vector<uint16_t> asked;  // scenes asked for in this area entry
    std::vector<uint64_t> acted;  // (shape, content, record) already acted on this session: never again
    double next_slow = 0.0, slow_due = 0.0;   // the next slow pass (0: not set in this session yet), and when it fell due
    bool slow_waited = false;     // the wait of this due pass is logged
    uint32_t slow_n = 0;
    bool slow = false;            // the scan in hand is a slow pass
    size_t fixes = 0;             // fixes made by the scan in hand
    size_t held_hits = 0;         // listed records of a held-back content, left out by the scan in hand
    std::vector<uint16_t> held;   // the contents the slow pass leaves out
};
State& st() {
    static State s;
    return s;
}

bool authority() { return link::acting_authority(); }

uint64_t scheduler() { return contentslists::scheduler(base()); }

// Why this is not the moment (a notice or a walk runs the game's story code), or nullptr when it is.
const char* busy(::Ctx* c, bool in_game) {
    if (talk::talking()) return "a talk";
    if (travel::moving()) return "a group move";
    if (contents::current_event(c)) return "an event";
    uint32_t phase = 0, kind = 0;
    if (contents::stage_request(&phase, &kind)) return "a stage-change request";
    if (const char* why = session::walk_block(in_game)) return why;
    return intents::post_block(c);
}

// The content file of `content`, or 0.
uint64_t content_file(uint64_t sc, uint16_t content) {
    if (content >= layout::kContentsFileMax) return 0;
    const uint64_t slot = sc + layout::kContentsFiles + content * 8ull;
    const uint64_t desc = guest::ok(slot, 8) ? guest::rd<uint64_t>(slot) : 0;
    if (!desc || !guest::ok(desc + layout::kContentsFileLoaded, 1) || !guest::ok(desc + layout::kContentsFilePtr, 8) ||
        !guest::rd<uint8_t>(desc + layout::kContentsFileLoaded))
        return 0;
    const uint64_t file = guest::rd<uint64_t>(desc + layout::kContentsFilePtr);
    return file && guest::ok(file, 4) ? file : 0;
}

// The file's header of this pool record (its id and its action list's address agree), its action count in *count; 0 when the file
// has none: the layout is not as read, and the record is not acted on.
uint64_t file_header(uint64_t file, uint64_t rec, uint32_t id, uint32_t* count) {
    const uint32_t n = guest::rd<uint32_t>(file);
    const uint64_t actions = guest::rd<uint64_t>(rec + layout::kContentsRecActions);
    if (n == 0 || n > kFileRecordMax || !guest::ok(file + 4, 4ull * n)) return 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint64_t hdr = file + guest::rd<uint32_t>(file + 4 + 4ull * i);
        if (!guest::ok(hdr, 11 * 4)) continue;
        if (guest::rd<uint32_t>(hdr) != id || file + guest::rd<uint32_t>(hdr + 9 * 4) != actions) continue;
        *count = guest::rd<uint32_t>(hdr + 10 * 4);
        return hdr;
    }
    return 0;
}

// The pool record at addr of entry `index`, read into out; false when it is not a record of the pool, of that entry, or of that file.
bool read_record(uint64_t sc, uint64_t addr, uint32_t index, uint16_t content, uint64_t file, Rec& out) {
    const uint64_t pool = sc + layout::kContentsPool;
    const uint32_t pool_n = guest::ok(sc + layout::kContentsPoolCount, 4) ? guest::rd<uint32_t>(sc + layout::kContentsPoolCount) : 0;
    if (!file || pool_n == 0 || pool_n > layout::kContentsPoolMax || addr < pool || (addr - pool) % layout::kContentsPoolRecSize ||
        (addr - pool) / layout::kContentsPoolRecSize >= pool_n || !guest::ok(addr, layout::kContentsPoolRecSize) ||
        guest::rd<uint32_t>(addr) != index)
        return false;
    out = Rec{};
    out.addr = addr;
    out.content = content;
    out.id = guest::rd<uint32_t>(addr + layout::kContentsRecId);
    out.mode = guest::rd<uint32_t>(addr + layout::kContentsRecMode);
    const uint64_t progress = guest::rd<uint64_t>(addr + layout::kContentsRecProgress);
    // The save's progress record carries the record's id (+8): another id means the layout is not as read.
    if (progress && (!guest::ok(progress, 16) || (guest::rd<uint32_t>(progress + layout::kContentsProgId) & 0xffff) != (out.id & 0xffff)))
        return false;
    out.spent = out.mode != 1 && progress && guest::ok(progress, 16) &&
                guest::rd<uint8_t>(progress + layout::kContentsProgState) == layout::kContentsProgSpent;
    out.progress = progress;
    out.done = (progress && guest::rd<uint8_t>(progress + layout::kContentsProgState) == layout::kContentsProgSpent) ||
               (guest::rd<uint16_t>(addr + layout::kContentsRecState) & layout::kContentsRecDoneBit);
    uint32_t count = 0;
    if (!file_header(file, addr, out.id, &count)) return false;
    uint64_t at = guest::rd<uint64_t>(addr + layout::kContentsRecActions);
    for (uint32_t i = 0; i < count && i < kActionMax; ++i) {
        const uint32_t words = guest::ok(at, 4) ? action_words(guest::rd<uint32_t>(at)) : 0;
        if (!words || !guest::ok(at, 4ull * words)) break;   // an id not known: the rest of the list is not read
        out.actions.push_back(Action{guest::rd<uint32_t>(at), at});
        at += 4ull * words;
    }
    return true;
}

// Every record of every active entry, ordered by content and record id; unread counts the pool records the layout check refused.
struct Pool {
    std::vector<Rec> recs;
    uint32_t entries = 0, unread = 0;
};
Pool read_pool(uint64_t sc) {
    Pool p;
    if (!guest::ok(sc + layout::kContentsActive, 4)) return p;
    const uint32_t active = std::min<uint32_t>(guest::rd<uint32_t>(sc + layout::kContentsActive), layout::kContentsEntryCount);
    const uint64_t first = sc + layout::kContentsEntries;
    for (uint32_t k = 0; k < active; ++k) {
        const uint64_t slot = sc + layout::kContentsActiveList + 8ull * k;
        const uint64_t entry = guest::ok(slot, 8) ? guest::rd<uint64_t>(slot) : 0;
        if (entry < first || (entry - first) % layout::kContentsEntrySize ||
            (entry - first) / layout::kContentsEntrySize >= layout::kContentsEntryCount ||
            !guest::ok(entry, layout::kContentsEntryRecs + 8))
            continue;
        if (guest::rd<uint32_t>(entry + layout::kContentsEntryStatus) >= layout::kContentsEntryAlive) continue;
        const uint32_t index = static_cast<uint32_t>((entry - first) / layout::kContentsEntrySize);
        const uint16_t content = guest::rd<uint16_t>(entry + layout::kContentsEntryId);
        const uint32_t n = guest::rd<uint32_t>(entry + layout::kContentsEntryRecCount);
        if (n > kFileRecordMax || !guest::ok(entry + layout::kContentsEntryRecs, 8ull * n)) {
            ++p.unread;
            continue;
        }
        ++p.entries;
        const uint64_t file = content_file(sc, content);
        for (uint32_t i = 0; i < n; ++i) {
            Rec r;
            if (read_record(sc, guest::rd<uint64_t>(entry + layout::kContentsEntryRecs + 8ull * i), index, content, file, r))
                p.recs.push_back(std::move(r));
            else
                ++p.unread;
        }
    }
    std::stable_sort(p.recs.begin(), p.recs.end(), [](const Rec& a, const Rec& b) {
        return a.content != b.content ? a.content < b.content : a.id < b.id;
    });
    return p;
}

const Rec* find(const Pool& p, uint16_t content, uint32_t id) {
    for (const Rec& r : p.recs)
        if (r.content == content && r.id == id) return &r;
    return nullptr;
}

// A record is acted on at most once a session, per shape; later area entries log the skip.
uint64_t key_of(char shape, uint16_t content, uint32_t record) {
    return uint64_t{static_cast<uint8_t>(shape)} << 56 | uint64_t{content} << 32 | record;
}
bool acted(uint64_t key) {
    for (const uint64_t k : st().acted)
        if (k == key) return true;
    return false;
}
void mark(uint64_t key) {
    if (st().acted.size() < 4096) st().acted.push_back(key);
}

bool held_back(uint16_t content) {
    const std::vector<uint16_t>& h = st().held;
    return std::find(h.begin(), h.end(), content) != h.end();
}

// One fix made: counted by the scan and recorded as a flight repair (host / member: the two values the shape compared or wrote).
void fixed(char shape, uint16_t content, uint32_t record, uint32_t host, uint32_t member) {
    ++st().fixes;
    flight::repair(0, journal::fmt("reconcile shape %c content %u record %u", shape, content, record), key_of(shape, content, record), host,
                   member, static_cast<uint8_t>(shape));
}

bool already_asked(uint32_t scene) {
    for (const uint16_t a : st().asked)
        if (a == scene) return true;
    return false;
}

// A listed record's content (0: its entry is not alive or the record is not readable), and its mode in *mode.
uint16_t listed_content(uint64_t sc, uint64_t rec, uint32_t* mode) {
    if (!guest::ok(rec, layout::kContentsRecCond + 8)) return 0;
    const uint32_t index = guest::rd<uint32_t>(rec + layout::kContentsRecEntry);
    if (index >= layout::kContentsEntryCount) return 0;
    const uint64_t entry = sc + layout::kContentsEntries + index * layout::kContentsEntrySize;
    if (!guest::ok(entry, layout::kContentsEntryStatus + 4) ||
        guest::rd<uint32_t>(entry + layout::kContentsEntryStatus) >= layout::kContentsEntryAlive)
        return 0;
    *mode = guest::rd<uint32_t>(rec + layout::kContentsRecMode);
    return guest::rd<uint16_t>(entry + layout::kContentsEntryId);
}

// S: the spent records' unplayed scenes, queued in order.
void shape_scenes(::Ctx* c, const Pool& p, size_t& found) {
    State& t = st();
    t.scenes.clear();
    for (const Rec& r : p.recs) {
        if (!r.spent) continue;
        for (const Action& a : r.actions) {
            if (a.id != layout::kActPlayScene) continue;
            const uint32_t scene = guest::rd<uint32_t>(a.at + 4) & 0xffff;
            if (!contents::scene_known(scene) || contents::scene_played(scene)) continue;
            ++found;
            journal::Rec rec(journal::Area::Sync, "stuck record");
            rec.in("shape S: content %u record %u ran its last action, its scene %u never played (scene row byte 0x20: %d)",
                   r.content, r.id, scene, contents::scene_flag(c, scene));
            const uint64_t key = key_of('S', r.content, r.id);
            if (acted(key))
                rec.refused("already acted on this session: not again");
            else if (contents::scene_flag(c, scene) == 1)
                rec.refused("the scene row's byte 0x20 is 1: treated as repeatable, not asked for");
            else if (!link::in_session())
                rec.refused("not in a session: the scenes' retry lives there");
            else if (!contents::event_of(c, scene))
                rec.refused("the scene has no event");
            else if (already_asked(scene) || contents::asking(scene))
                rec.refused("asked for already in this area entry");
            else {
                mark(key);
                t.scenes.push_back(Todo{r.content, r.id, scene});
                rec.out("queued to be asked for (%zu waiting)", t.scenes.size());
            }
        }
    }
}

// The scene queue: one scene at a time, the next when the retry let go of the last (played, given up or dropped).
void drain_scenes(::Ctx* c) {
    State& t = st();
    if (t.current && contents::asking(t.current)) return;
    t.current = 0;
    while (!t.scenes.empty()) {
        const Todo todo = t.scenes.front();
        t.scenes.erase(t.scenes.begin());
        if (contents::scene_played(todo.scene) || already_asked(todo.scene)) continue;
        if (t.asked.size() < kAskedMax) t.asked.push_back(static_cast<uint16_t>(todo.scene));
        contents::ask_scene(c, todo.scene, "was lost in this save (the record that queued it ran and the scene did not play)",
                            contents::Ask::Polled);
        const bool taken = contents::asking(todo.scene);
        journal::Rec(journal::Area::Sync, "stuck record")
            .in("shape S: content %u record %u, scene %u", todo.content, todo.record, todo.scene)
            .out("asked for the scene with the contents' retry")
            .expect("the retry holds it")
            .ok(taken);
        if (taken) {
            fixed('S', todo.content, todo.record, todo.scene, 0);
            t.current = todo.scene;
            return;
        }
    }
}

// E: a listed record waits on a notice whose fact is already true.
struct Listener {
    uint32_t arg;
    uint16_t content;
    uint32_t record, mode;
};

// The records of the list at SC + list whose condition has the leaf `leaf` for an argument with a true fact.
template <class Fact>
void listeners(uint64_t sc, uint64_t list, uint32_t leaf, Fact&& fact, std::vector<Listener>& out) {
    contentslists::each_record(sc, list, [&](uint64_t rec) {
        uint32_t mode = 0;
        const uint16_t content = listed_content(sc, rec, &mode);
        if (!content) return false;
        if (held_back(content)) {
            ++st().held_hits;
            return false;
        }
        const uint64_t cond = guest::rd<uint64_t>(rec + layout::kContentsRecCond);
        contentslists::each_leaf(cond, leaf, kLeafBytes, [&](uint64_t at, uint64_t) {
            const uint32_t arg = guest::rd<uint32_t>(at + 8) & 0xffff;
            if (fact(arg) && out.size() < kFileRecordMax)
                out.push_back(Listener{arg, content, guest::rd<uint32_t>(rec + layout::kContentsRecId), mode});
            return false;
        });
        return false;
    });
}

// Posts the notice of every distinct argument in `found` once (the game's own function `notice(SC, arg)`), unless a mode-1 record
// listens for it too; the list's record count before and after is shown, a one-shot record that ran is unlinked.
void post_notices(::Ctx* c, uint64_t sc, uint64_t list, uint64_t notice, const char* what, const std::vector<Listener>& found,
                  size_t& detected, size_t& posted) {
    std::vector<uint32_t> done;
    for (const Listener& l : found) {
        ++detected;
        journal::Rec rec(journal::Area::Sync, "stuck record");
        rec.in("shape E: content %u record %u (mode %u) waits for %s %u, which already happened", l.content, l.record, l.mode, what,
               l.arg);
        if (std::find(done.begin(), done.end(), l.arg) != done.end()) {
            rec.out("the notice for %u is posted for the record before it", l.arg);
            continue;
        }
        const uint64_t key = key_of('E', l.content, l.record);
        if (acted(key)) {
            rec.refused("already acted on this session: not again");
            continue;
        }
        bool edge = false;
        for (const Listener& o : found) edge = edge || (o.arg == l.arg && o.mode == 1);
        if (edge) {
            rec.refused("a mode-1 record listens for it too: it would run again");
            continue;
        }
        if (posted >= kPostMax) {
            rec.refused("%zu notices posted in this scan: the next entry", kPostMax);
            continue;
        }
        done.push_back(l.arg);
        for (const Listener& o : found)
            if (o.arg == l.arg) mark(key_of('E', o.content, o.record));
        ++posted;
        const uint32_t before = guest::rd<uint32_t>(sc + list + layout::kContentsListCount);
        guest::call(c, base() + notice, sc, l.arg);
        const uint32_t after = guest::rd<uint32_t>(sc + list + layout::kContentsListCount);
        rec.out("posted the game's own notice (0x%llx): the list holds %u -> %u records", static_cast<unsigned long long>(notice),
                before, after);
        fixed('E', l.content, l.record, before, after);
    }
}

void shape_notices(::Ctx* c, uint64_t sc, size_t& detected, size_t& posted) {
    std::vector<Listener> ended, built;
    listeners(sc, layout::kContentsEndedList, layout::kCondSceneEnded,
              [](uint32_t scene) { return contents::scene_known(scene) && contents::scene_played(scene); }, ended);
    listeners(sc, layout::kBuildListDone, layout::kCondBuildDone,
              [c](uint32_t building) { return building >= 1 && building <= 0x7f && builddone::completed(c, static_cast<uint8_t>(building)); },
              built);
    post_notices(c, sc, layout::kContentsEndedList, layout::kSceneEndedNotice, "the end of scene", ended, detected, posted);
    post_notices(c, sc, layout::kBuildListDone, layout::kBuildDoneNotice, "the completion of building", built, detected, posted);
}

// W: a polled record waits on a walk that its spent record ran.
void shape_walks(::Ctx* c, uint64_t sc, const Pool& p, size_t& detected) {
    std::vector<std::pair<uint16_t, uint32_t>> seen;   // (content, waiting record): once a scan
    size_t walks = 0;
    for (uint64_t k = 0; k < kPolledLists; ++k) {
        contentslists::each_record(sc, layout::kContentsLists + k * layout::kContentsListSize, [&](uint64_t rec) {
            uint32_t mode = 0;
            const uint16_t content = listed_content(sc, rec, &mode);
            if (!content) return false;
            if (held_back(content)) {
                ++st().held_hits;
                return false;
            }
            const uint32_t waiting = guest::rd<uint32_t>(rec + layout::kContentsRecId);
            const uint64_t cond = guest::rd<uint64_t>(rec + layout::kContentsRecCond);
            contentslists::each_leaf(cond, layout::kCondRecordRan, kLeafBytes, [&](uint64_t at, uint64_t) {
                const Rec* walk = find(p, content, guest::rd<uint32_t>(at + 8));
                if (!walk || !walk->spent) return false;
                for (const Action& a : walk->actions) {
                    if (a.id != layout::kActWalk) continue;
                    // The record also waits for that character in a box (leaf 0xd52, its data id first): the leaf word scan over-matches
                    // a stray 1, this ties the walk to the record.
                    const uint32_t who = guest::rd<uint32_t>(a.at + 4);
                    if (contentslists::each_leaf(cond, layout::kCondCharInBox, kLeafBytes, [who](uint64_t leaf, uint64_t) {
                            return guest::rd<uint32_t>(leaf + 8) == who;
                        }) != contentslists::Scan::Found)
                        return false;
                    if (std::find(seen.begin(), seen.end(), std::make_pair(content, waiting)) != seen.end()) return true;
                    seen.emplace_back(content, waiting);
                    if (st().slow) {
                        const uint64_t wk = key_of('W', content, waiting);
                        if (acted(wk)) {
                            NXLOG_I(kTag, "Co-op reconcile: slow pass: content %u record %u still waits on a walk issued before in this session: "
                                    "not again", content, waiting);
                            return true;
                        }
                        mark(wk);
                    }
                    ++detected;
                    const uint32_t chara = guest::rd<uint32_t>(a.at + 4), point = guest::rd<uint32_t>(a.at + 8);
                    const int32_t arg = guest::rd<int32_t>(a.at + 12), dir = guest::rd<int32_t>(a.at + 16);
                    const uint32_t mode_word = guest::rd<uint32_t>(a.at + 20);
                    journal::Rec j(journal::Area::Sync, "stuck record");
                    j.in("shape W: content %u record %u (the walk of character 0x%x to point 0x%x) ran, record %u still waits", content,
                         walk->id, chara, point, waiting);
                    const uint64_t pm = guest::rd<uint64_t>(base() + layout::kPlayerManager);
                    if (!pm || !guest::call(c, base() + layout::kFirstResidentOf, pm, chara)) {
                        j.refused("the character is not in this world");
                    } else if (walks >= kWalkMax) {
                        j.refused("%zu walks issued in this scan: the next entry", kWalkMax);
                    } else {
                        ++walks;
                        const bool escort = follow::is_escort(static_cast<uint16_t>(chara));
                        // 0x11a544 answers 0 when the point has no row or its cell does not resolve, else 0x117d44's result & 1.
                        const bool taken = (guest::call(c, base() + layout::kWalkToPoint, chara, point,
                                                        static_cast<uint64_t>(static_cast<int64_t>(arg)),
                                                        static_cast<uint64_t>(static_cast<int64_t>(dir)), mode_word == 1) &
                                            1) != 0;
                        j.out("walked it again (0x11a544 arg %d dir %d mode %u, escort before: %d): %s", arg, dir, mode_word,
                          escort ? 1 : 0, taken ? "taken" : "refused")
                            .expect("the walk taken, released from any follow")
                            .ok(taken && !follow::is_escort(static_cast<uint16_t>(chara)));
                        fixed('W', content, waiting, chara, taken ? 1u : 0u);
                    }
                    return true;
                }
                return false;
            });
            return false;
        });
    }
}

// T and F, one content's spent records [from, to) of the pool (sorted by content): what each one's run leaves in place.
struct Ran {
    uint32_t id = 0;
    std::vector<uint32_t> after;                         // records of this content its condition waits on (leaf 0x1)
    std::vector<std::pair<uint16_t, uint16_t>> talks;    // its 0x7da steps (character, scene), in order
    std::vector<uint64_t> requests;                      // its 0xbc1 steps (the words), only logged
    std::vector<uint64_t> flags;                         // its 0x1 steps (the words), in order
    std::vector<uint64_t> others;                        // its counter and timer steps (the words), only logged
};

// b ran after a: b's condition waits on a, directly or through records between (depth-bounded).
bool ran_after(const std::vector<Ran>& rs, size_t b, uint32_t a, int depth = 0) {
    if (depth > 16) return false;
    for (const uint32_t d : rs[b].after) {
        if (d == a) return true;
        for (size_t k = 0; k < rs.size(); ++k)
            if (rs[k].id == d && ran_after(rs, k, a, depth + 1)) return true;
    }
    return false;
}

// A record's last talk step for this character, or -1.
int last_talk(const Ran& r, uint16_t who) {
    int scene = -1;
    for (const auto& [w, s] : r.talks)
        if (w == who) scene = s;
    return scene;
}

std::string ids_text(const std::vector<uint32_t>& ids) {
    std::string t;
    for (const uint32_t id : ids) t += journal::fmt(t.empty() ? "%u" : ", %u", id);
    return t;
}

// One content's spent records [from, to) read into rs (their steps and order); false when one action list does not read to its
// end: one unread record could hold the step that came last, so the whole content is left as it is.
bool runs_of_content(uint64_t sc, const Pool& p, size_t from, size_t to, std::vector<Ran>& rs) {
    const uint16_t content = p.recs[from].content;
    for (size_t i = from; i < to; ++i) {
        const Rec& r = p.recs[i];
        if (!r.spent) continue;   // a record not run is never applied
        Ran ran;
        ran.id = r.id;
        uint32_t stop = 0;
        const contentsactions::Walk w = contentsactions::each_action(sc, r.addr, [&](uint64_t at, uint32_t id, uint32_t) {
            if (id == kActTalk)
                ran.talks.emplace_back(static_cast<uint16_t>(guest::rd<uint32_t>(at + 4)),
                                       static_cast<uint16_t>(guest::rd<uint32_t>(at + 8)));
            else if (id == kActRequestByte)
                ran.requests.push_back(at);
            else if (id == layout::kActContentFlag)
                ran.flags.push_back(at);
            else if (contentsstate::handler_of(id))
                ran.others.push_back(at);
            return false;
        }, &stop);
        if (w != contentsactions::Walk::Ended) {
            NXLOG_I(kTag, "Co-op reconcile: save repair: content %u record %u's action list %s; this content's story talks and flags "
                    "are not looked at", content, r.id,
                    w == contentsactions::Walk::Unknown ? journal::fmt("stops at 0x%x (no known length)", stop).c_str()
                                                        : "could not be read");
            return false;
        }
        const uint64_t cond = guest::rd<uint64_t>(r.addr + layout::kContentsRecCond);
        contentslists::each_leaf(cond, layout::kCondRecordRan, kLeafBytes, [&](uint64_t at, uint64_t left) {
            if (left >= 12) ran.after.push_back(guest::rd<uint32_t>(at + 8));
            return false;
        });
        rs.push_back(std::move(ran));
    }
    return true;
}

// T: a spent record's story talk (0x7da) not in place in this save (0.22.2 and older: a member ran the record, the authority's copy
// was spent and never made its talk; ESCORT-WALK-RE.md 7). The game's own state only: the record's progress (spent: it ran, here or
// on a member: the claims' spend leaves the same), the talk record's scene and content, the content's record order from the
// conditions (leaf 0x1 "record R ran"). A talk is set to the last spent record's step only when the scene it holds now was set by
// a spent record of the same content that a later spent record replaced; a talk already there changes nothing.
// A waited talk (the character holds no talk of this content now): set when the spent records' last steps agree on a scene this
// save never played and a record of the content not spent waits on that scene's end (leaf 0x3fc), so the talk is the content's only
// way on, and the character holds no other talk still to play. The professor (stage data) is read and set too: the pool is this
// area's contents, and his block is this area's. Seen: content 276 (quest 207, Bleak Beach): record 5 sets the professor's scene 846,
// record 4 queues scene 869 (quest 207's close) once 846 ended; record 5 ran on a member, whose professor talk was never forwarded,
// so the group's save had no 846 and the story stopped there (two creatures left waiting at the creature center, request 100 never
// opened).
void waited_talk(::Ctx* c, uint16_t content, uint16_t who, uint16_t scene, uint16_t by, const std::vector<uint32_t>& finals,
                 int final_scene, bool agree, const std::vector<uint16_t>& ends, size_t& found, size_t& repaired) {
    if (final_scene <= 0 || std::find(ends.begin(), ends.end(), final_scene) == ends.end()) return;   // nothing waits on it
    if (!contents::scene_known(final_scene) || contents::scene_played(final_scene)) return;          // played: shape E's
    ++found;
    journal::Rec rec(journal::Area::Sync, "save repair");
    rec.in("shape T (waited talk): content %u character %u talks scene %u (content %u, %s); spent records with its talk steps: last %s "
           "(scene%s %d), never played here; a record of this content not spent waits on its end", content, who, scene, by,
           scene == 0 ? "none" : contents::scene_played(scene) ? "played" : "not played yet", ids_text(finals).c_str(),
           agree ? "" : "s differ, last read", final_scene);
    const uint64_t key = key_of('T', content, who);
    if (!agree)
        rec.refused("the last records do not agree on the talk: not repaired");
    else if (scene != 0 && contents::scene_known(scene) && !contents::scene_played(scene))
        rec.refused("the character holds another talk still to play: not replaced");
    else if (acted(key))
        rec.refused("already repaired this session: not again");
    else {
        mark(key);
        const bool ok = skits::set_story_talk(c, who, static_cast<uint16_t>(final_scene), content, true);
        uint16_t now = 0, now_by = 0;
        skits::story_talk(who, &now, &now_by, true);
        ++repaired;
        rec.out("record %s's talk step made: character %u scene %u -> %u (content %u)", ids_text(finals).c_str(), who, scene, now, now_by)
            .expect("the talk at the last spent record's scene")
            .ok(ok && now == final_scene);
        fixed('T', content, who, static_cast<uint32_t>(final_scene), now);
    }
}

void talks_of_content(::Ctx* c, const Pool& p, size_t from, size_t to, const std::vector<Ran>& rs, size_t& found, size_t& repaired) {
    const uint16_t content = p.recs[from].content;
    std::vector<uint16_t> whos, ends;   // ends: the scenes the records not spent wait on to end (leaf 0x3fc)
    for (const Ran& r : rs)
        for (const auto& [w, s] : r.talks)
            if (std::find(whos.begin(), whos.end(), w) == whos.end()) whos.push_back(w);
    for (size_t i = from; i < to; ++i)
        if (!p.recs[i].spent)
            contentslists::each_leaf(guest::rd<uint64_t>(p.recs[i].addr + layout::kContentsRecCond), layout::kCondSceneEnded, kLeafBytes,
                                     [&](uint64_t at, uint64_t) {
                ends.push_back(static_cast<uint16_t>(guest::rd<uint32_t>(at + 8)));
                return false;
            });
    for (const uint16_t who : whos) {
        uint16_t scene = 0, by = 0;
        if (!skits::story_talk(who, &scene, &by, true)) continue;
        // The last steps: records with a step for who that no other spent record with one ran after.
        std::vector<uint32_t> finals, setters;
        int final_scene = -1;
        bool agree = true;
        for (size_t i = 0; i < rs.size(); ++i) {
            const int s = last_talk(rs[i], who);
            if (s < 0) continue;
            bool superseded = false;
            for (size_t k = 0; k < rs.size() && !superseded; ++k)
                superseded = k != i && last_talk(rs[k], who) >= 0 && ran_after(rs, k, rs[i].id);
            if (!superseded) {
                finals.push_back(rs[i].id);
                if (final_scene >= 0 && final_scene != s) agree = false;
                final_scene = s;
            }
        }
        if (by != content || scene == 0) {   // not this content's talk now
            waited_talk(c, content, who, scene, by, finals, final_scene, agree, ends, found, repaired);
            continue;
        }
        for (const Ran& r : rs)
            for (const auto& [w, s] : r.talks)
                if (w == who && s == scene && std::find(setters.begin(), setters.end(), r.id) == setters.end()) setters.push_back(r.id);
        if (final_scene < 0 || (agree && final_scene == scene)) continue;   // in place: nothing to do, on every load
        ++found;
        journal::Rec rec(journal::Area::Sync, "save repair");
        rec.in("shape T: content %u character %u talks scene %u (content %u); spent records with its talk steps: last %s (scene%s %d), "
               "scene %u set by %s", content, who, scene, by, ids_text(finals).c_str(), agree ? "" : "s differ, last read", final_scene,
               scene, setters.empty() ? "none of them" : ids_text(setters).c_str());
        // Every record that set the scene now held must have a later spent record that set another: else this talk is not stale.
        bool stale = !setters.empty() && agree;
        for (const uint32_t s : setters) {
            bool before_a_final = false;
            for (size_t k = 0; k < rs.size() && !before_a_final; ++k)
                before_a_final = std::find(finals.begin(), finals.end(), rs[k].id) != finals.end() && ran_after(rs, k, s);
            stale = stale && before_a_final;
        }
        // The same records' request steps belong to the requests' sync (pkp_coop_requests.cpp): what they asked and what is here.
        for (const Ran& r : rs)
            if (std::find(finals.begin(), finals.end(), r.id) != finals.end())
                for (const uint64_t at : r.requests) {
                    const uint32_t q = guest::rd<uint32_t>(at + 4);
                    NXLOG_I(kTag, "Co-op reconcile: save repair: content %u record %u (spent) also has request step 0xbc1 [request %u, %u, "
                            "%u]; request %u is at state %u here: left to the requests' sync, not changed", content, r.id, q,
                            guest::rd<uint32_t>(at + 8), guest::rd<uint32_t>(at + 12), q, requests::request_state(q));
                }
        const uint64_t key = key_of('T', content, who);
        if (!agree)
            rec.refused("the last records do not agree on the talk: not repaired");
        else if (!stale)
            rec.refused("the scene held is not one a spent record's later step replaced: not repaired");
        else if (acted(key))
            rec.refused("already repaired this session: not again");
        else {
            mark(key);
            const bool ok = skits::set_story_talk(c, who, static_cast<uint16_t>(final_scene), content, true);
            uint16_t now = 0, now_by = 0;
            skits::story_talk(who, &now, &now_by, true);
            ++repaired;
            rec.out("record %s's talk step made: character %u scene %u -> %u (content %u)", ids_text(finals).c_str(), who, scene, now,
                    now_by)
                .expect("the talk at the last spent record's scene")
                .ok(ok && now == final_scene);
            fixed('T', content, who, static_cast<uint32_t>(final_scene), now);
        }
    }
}

// A record's last step for this flag ([0x1, flag, value] words), or 0.
uint64_t last_flag(const Ran& r, uint32_t flag) {
    uint64_t at = 0;
    for (const uint64_t a : r.flags)
        if (guest::rd<uint32_t>(a + 4) == flag) at = a;
    return at;
}

// F, one content: a flag whose last spent steps agree on a value this save does not hold, and that a record of the content not
// spent waits on at that value (leaf 0xa): the stuck shape, a record waiting on a state its own content's run already made. A flag
// no record waits on that way is logged and left. A flag that a mode-1 record of the content, or a mode-0 one midway through its
// run, also steps is left (its step may be later than the order read here). The content's flag word, its spent records' flag,
// counter and timer steps and its unspent records' flag steps and flag waits are logged at every scan, so a log shows the content's
// state either way.
void flags_of_content(::Ctx* c, uint64_t sc, const Pool& p, size_t from, size_t to, const std::vector<Ran>& rs, size_t& found,
                      size_t& repaired) {
    const uint16_t content = p.recs[from].content;
    const uint32_t index = guest::rd<uint32_t>(p.recs[from].addr + layout::kContentsRecEntry);
    std::vector<uint32_t> flags, repeat;
    std::vector<std::pair<uint32_t, uint32_t>> waits;   // (flag, value) a record not spent waits on
    std::string open;                                   // the records not spent: their flag steps and waits, for the line
    for (size_t i = from; i < to; ++i) {
        const Rec& r = p.recs[i];
        if (r.spent) continue;
        std::string what;
        contentsactions::each_action(sc, r.addr, [&](uint64_t at, uint32_t id, uint32_t) {
            if (id == layout::kActContentFlag) what += (what.empty() ? "steps " : ", ") + contentsstate::step_text(at);
            return false;
        });
        contentslists::each_leaf(guest::rd<uint64_t>(r.addr + layout::kContentsRecCond), layout::kCondContentFlag, 16,
                                 [&](uint64_t at, uint64_t left) {
            if (left < 16) return false;
            const uint32_t f = guest::rd<uint32_t>(at + 8), v = guest::rd<uint32_t>(at + 12);
            if (f >= layout::kContentFlagCount || (v != layout::kContentFlagSet && v != layout::kContentFlagClear)) return false;
            waits.emplace_back(f, v);
            what += std::string(what.empty() ? "waits on " : ", waits on ") + contentsstate::flag_text(f, v);
            return false;
        });
        if (!what.empty())
            open += journal::fmt("%s%u (mode %u, progress %s): %s", open.empty() ? "" : "; ", r.id, r.mode,
                                 r.progress ? journal::fmt("%u", guest::rd<uint8_t>(r.progress + layout::kContentsProgState)).c_str()
                                            : "none",
                                 what.c_str());
    }
    for (size_t i = from; i < to; ++i) {
        const Rec& r = p.recs[i];
        // A mode-1 record, or a mode-0 one in the middle of its run (progress state 1: a step done, the rest not), may have stepped
        // the flag after the spent records read here.
        const bool midway = r.mode != 1 && !r.spent && r.progress && guest::rd<uint8_t>(r.progress + layout::kContentsProgState) == 1;
        if (r.mode != 1 && !midway) continue;
        contentsactions::each_action(sc, r.addr, [&](uint64_t at, uint32_t id, uint32_t) {
            if (id == layout::kActContentFlag) repeat.push_back(guest::rd<uint32_t>(at + 4));
            return false;
        });
    }
    std::string steps, others;
    for (const Ran& r : rs) {
        for (const uint64_t at : r.flags) {
            const uint32_t f = guest::rd<uint32_t>(at + 4);
            if (std::find(flags.begin(), flags.end(), f) == flags.end()) flags.push_back(f);
            steps += journal::fmt("%s%u: %s", steps.empty() ? "" : "; ", r.id, contentsstate::step_text(at).c_str());
        }
        for (const uint64_t at : r.others)
            others += journal::fmt("%s%u: %s (now %s)", others.empty() ? "" : "; ", r.id, contentsstate::step_text(at).c_str(),
                                   contentsstate::slot_text(base(), sc, index, at).c_str());
    }
    if (flags.empty() && open.empty() && others.empty()) return;
    uint32_t word = 0;
    const bool have = contentsstate::flags(base(), sc, index, &word);
    NXLOG_I(kTag, "Co-op reconcile: content %u (entry %u) flags here %s; spent records' flag steps: %s; their counter and timer steps "
            "(logged only): %s; records not spent: %s%s", content, index, have ? journal::fmt("0x%08x", word).c_str() : "(not read)",
            steps.empty() ? "none" : steps.c_str(), others.empty() ? "none" : others.c_str(),
            open.empty() ? "none with a flag step or wait" : open.c_str(),
            repeat.empty() ? "" : journal::fmt("; mode-1 or running records step flag(s) %s too", ids_text(repeat).c_str()).c_str());
    for (const uint32_t flag : flags) {
        // The last steps: spent records with a step for this flag that no other spent record with one ran after.
        std::vector<uint32_t> finals;
        uint64_t final_at = 0;
        uint32_t final_value = 0;
        bool agree = true;
        for (size_t i = 0; i < rs.size(); ++i) {
            const uint64_t at = last_flag(rs[i], flag);
            if (!at) continue;
            bool superseded = false;
            for (size_t k = 0; k < rs.size() && !superseded; ++k)
                superseded = k != i && last_flag(rs[k], flag) && ran_after(rs, k, rs[i].id);
            if (superseded) continue;
            const uint32_t v = guest::rd<uint32_t>(at + 8);
            if (final_at && v != final_value) agree = false;
            finals.push_back(rs[i].id);
            final_at = at;
            final_value = v;
        }
        bool on = false;
        if (!final_at || !contentsstate::flag(base(), sc, index, flag, &on) || on == (final_value == layout::kContentFlagSet)) continue;
        ++found;
        journal::Rec rec(journal::Area::Sync, "save repair");
        rec.in("shape F: content %u (entry %u) flag %u is %s here; its last spent steps: record %s, %s", content, index, flag,
               on ? "set" : "clear", ids_text(finals).c_str(), contentsstate::flag_text(flag, final_value).c_str());
        const uint64_t key = key_of('F', content, flag);
        if (!agree)
            rec.refused("the last records do not agree on the flag: not repaired");
        else if (std::find(waits.begin(), waits.end(), std::make_pair(flag, final_value)) == waits.end())
            rec.refused("no record of this content that has not run waits on that value: not stuck, not repaired");
        else if (std::find(repeat.begin(), repeat.end(), flag) != repeat.end())
            rec.refused("a mode-1 or a running record of this content steps the flag too (it may have run since): not repaired");
        else if (acted(key))
            rec.refused("already repaired this session: not again");
        else {
            mark(key);
            contentsstate::run(c, base(), sc, final_at, index);
            bool now = false;
            const bool read = contentsstate::flag(base(), sc, index, flag, &now);
            uint32_t w = 0;
            contentsstate::flags(base(), sc, index, &w);
            ++repaired;
            rec.out("record %s's flag step run again through 0x12be94: flags now 0x%08x", ids_text(finals).c_str(), w)
                .expect("the flag at the last spent record's value")
                .ok(read && now == (final_value == layout::kContentFlagSet));
            fixed('F', content, flag, on ? 1u : 0u, now ? 1u : 0u);
        }
    }
}

// T and F: each content's spent records read once, then its talks and its flags.
void shape_steps(::Ctx* c, uint64_t sc, const Pool& p, size_t& talks, size_t& talks_made, size_t& flags, size_t& flags_made) {
    for (size_t i = 0; i < p.recs.size();) {
        size_t j = i;
        while (j < p.recs.size() && p.recs[j].content == p.recs[i].content) ++j;
        std::vector<Ran> rs;
        if (runs_of_content(sc, p, i, j, rs)) {
            talks_of_content(c, p, i, j, rs, talks, talks_made);
            flags_of_content(c, sc, p, i, j, rs, flags, flags_made);
        }
        i = j;
    }
}

// R: a done record whose progress lacks the ran bit (saves where a member ran the record and the authority's copy was spent before
// the claims' spend set the bit): every record waiting on it (leaf 0x1, 0x1266a0) never matched (content 694 record 29 on record 31).
// The game sets the bit whenever it queues a record and a record is done only after a run, so the bit is set as that queue would have.
void shape_ran(const Pool& p, size_t& checked, size_t& repaired) {
    for (const Rec& r : p.recs) {
        if (!r.done || !r.progress) continue;
        ++checked;
        const uint8_t flags = guest::rd<uint8_t>(r.progress + layout::kContentsProgFlags);
        if (flags & layout::kContentsProgRanBit) continue;
        guest::wr<uint8_t>(r.progress + layout::kContentsProgFlags, static_cast<uint8_t>(flags | layout::kContentsProgRanBit));
        const uint8_t now = guest::rd<uint8_t>(r.progress + layout::kContentsProgFlags);
        ++repaired;
        journal::Rec(journal::Area::Sync, "save repair")
            .in("shape R: content %u record %u (mode %u) is done (progress state %u, +0x2c 0x%04x, runs %u) without its ran bit",
                r.content, r.id, r.mode, guest::rd<uint8_t>(r.progress + layout::kContentsProgState),
                guest::rd<uint16_t>(r.addr + layout::kContentsRecState), guest::rd<uint16_t>(r.addr + layout::kContentsRecRuns))
            .out("progress +0xe flags 0x%02x -> 0x%02x", flags, now)
            .expect("the ran bit set")
            .ok((now & layout::kContentsProgRanBit) != 0);
        fixed('R', r.content, r.id, flags, now);
    }
}

enum class Kind : uint8_t { Entry, Slow, SlowMember };

// The slow pass leaves out every content with a record under an open Record claim or a queued record; their records leave the pool
// and the listed records of the content are not looked at. Each reason is a line.
void hold_claimed(Pool& p) {
    State& t = st();
    t.held.clear();
    size_t lines = 0, claims_open = 0, queued = 0;
    const auto hold = [&](uint16_t content, const std::string& why) {
        if (!held_back(content)) t.held.push_back(content);
        if (lines++ < kHeldLines) NXLOG_I(kTag, "Co-op reconcile: slow pass: content %u held back: %s", content, why.c_str());
    };
    for (const lease::Entry& e : lease::list(claims::detail::record_kind())) {
        ++claims_open;
        hold(static_cast<uint16_t>(e.key >> 48), journal::fmt("open Record claim on %s (node %d)", claims::record_name(e.key).c_str(), e.owner));
    }
    for (const Rec& r : p.recs)
        if (claims::detail::queued(r.addr)) {
            ++queued;
            hold(r.content, journal::fmt("record %u is queued (running or parked here)", r.id));
        }
    const size_t before = p.recs.size();
    p.recs.erase(std::remove_if(p.recs.begin(), p.recs.end(), [](const Rec& r) { return held_back(r.content); }), p.recs.end());
    NXLOG_I(kTag, "Co-op reconcile: slow pass: %zu open Record claims, %zu queued records: %zu contents held back (%zu records left out)%s",
            claims_open, queued, t.held.size(), before - p.recs.size(), lines > kHeldLines ? journal::fmt(", %zu lines not written", lines - kHeldLines).c_str() : "");
}

// One scan: the five shapes (a slow pass on a member: shape R only).
void scan(::Ctx* c, uint64_t sc, Kind kind) {
    State& t = st();
    t.slow = kind != Kind::Entry;
    t.fixes = t.held_hits = 0;
    t.held.clear();
    Pool pool = read_pool(sc);
    if (t.slow) hold_claimed(pool);
    size_t scenes = 0, notices = 0, posted = 0, walks = 0, talks = 0, talks_made = 0, ran = 0, ran_set = 0, flags = 0, flags_made = 0;
    shape_ran(pool, ran, ran_set);   // first: the other shapes' conditions read the bit
    if (kind != Kind::SlowMember) {
        shape_scenes(c, pool, scenes);
        shape_notices(c, sc, notices, posted);
        shape_walks(c, sc, pool, walks);
        shape_steps(c, sc, pool, talks, talks_made, flags, flags_made);
    }
    NXLOG_I(kTag,
            "Co-op reconcile: %s pass: read %zu records in %u active entries (%u not read: not as the layout says); stuck: %zu scenes, %zu "
            "notices (%zu posted), %zu walks, %zu story talks (%zu repaired), %zu content flags (%zu repaired), %zu done records (%zu "
            "given their ran bit); %zu fixes, %zu listed records of held-back contents left out",
            kind == Kind::Entry ? "entry" : kind == Kind::Slow ? "slow" : "slow (member: ran bits only)", pool.recs.size(), pool.entries,
            pool.unread, scenes, notices, posted, walks, talks, talks_made, flags, flags_made, ran, ran_set, t.fixes, t.held_hits);
    t.slow = false;
    t.held.clear();
}

// Every kSlow seconds in a session, on every process, once the area is settled and it is a safe moment.
void slow_tick(::Ctx* c, bool in_game, bool settled, bool auth) {
    State& s = st();
    if (!link::in_session()) {
        s.next_slow = 0.0;
        return;
    }
    const double now = qpc::seconds();
    if (s.next_slow == 0.0) {
        s.next_slow = now + kSlow;
        s.slow_due = s.next_slow;
        return;
    }
    if (now < s.next_slow) return;
    const char* why = !settled ? "the area is not settled" : entry::in_trip() ? "a trip window" : busy(c, in_game);
    if (why) {
        if (!s.slow_waited) {
            s.slow_waited = true;
            NXLOG_I(kTag, "Co-op reconcile: slow pass #%u is due and waits: %s", s.slow_n + 1, why);
        }
        return;
    }
    const uint64_t sc = scheduler();
    if (!sc) return;
    ++s.slow_n;
    NXLOG_I(kTag, "Co-op reconcile: slow pass #%u starts as %s, %.1f s after it was due", s.slow_n, auth ? "authority" : "member",
            now - s.slow_due);
    s.next_slow = now + kSlow;
    s.slow_due = s.next_slow;
    s.slow_waited = false;
    scan(c, sc, auth ? Kind::Slow : Kind::SlowMember);
}

}  // namespace

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    const bool auth = authority();
    if (!c || (!auth && !link::in_session())) {
        s = State{};
        return;
    }
    if (!local_player()) return;
    const uint8_t here = session::area_stage();
    const bool settled = session::area_settled(in_game);
    if (!auth) {   // a member: only the slow pass
        s.settled = settled;
        slow_tick(c, in_game, settled, false);
        return;
    }
    if (settled && !s.settled) {
        s.due = true;
        s.due_stage = here;
        s.due_at = qpc::seconds() + kAfter;
        s.scenes.clear();   // the last entry's queue and asks are not this one's
        s.current = 0;
        s.asked.clear();
    }
    s.settled = settled;
    if (s.due && (!settled || here != s.due_stage)) s.due = false;   // the next entry checks again
    if (s.due && qpc::seconds() >= s.due_at && !entry::in_trip() && !busy(c, in_game)) {
        const uint64_t sc = scheduler();
        if (sc) {
            s.due = false;
            scan(c, sc, Kind::Entry);
        }
    }
    slow_tick(c, in_game, settled, true);
    if (!entry::in_trip() && settled) drain_scenes(c);
}

void on_session_change() { st() = State{}; }   // the asks and the queue of the old session

void reset() { st() = State{}; }

}  // namespace nxrt::games::pkp::coop::reconcile
