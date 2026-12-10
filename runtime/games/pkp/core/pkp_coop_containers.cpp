// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op, the keeper characters' containers kept in one world store (pkp_coop_internal.h containers; RE:
// modding-docs coop-v2/MEMBER-CONTAINERS-RE.md, design coop-q10.md).
//
// The game: a character with a container (species flag 6 / 7 / 0x1d -> types 5 / 8 / 0x18 in the common store, CMNDAT: DJ Rotom's
// five CD slots are 0x18; Cloud Island's 7 / 10 / 0x19 in the stage store) keeps its items through the pick 0x2876a4. Online, a
// character befriended by a member (its record's owner index, 0x2a18e4, is not the host's NM+0xb3380) gets that member's container
// R+0x1717528 + index * 0x3c0 instead, with first = 0 for every type. The host packs it into its CMNDAT by member index at the pre-save
// (0x5afd20), and flushes it into its own PC box when that member leaves (MemberDelete 0x535c80) or is absent at the next load
// (0x5c37c0); the member never saves its copy. So what a member put in the CD player came back in the host's PC box, or was gone.
// That design (a container per member index) fights the shared world (PROJECT.md 6.7), so it is switched off here:
//
// - The pick (midhook 0x287940, after both owner reads, before the type split), in a session only: w22 = the host's index and w8 = 1,
//   so both of its branches take the world store 0x5bc41c(0, 1, type, IsVisitor) (types 5 / 8 / 0x18 at 0x287990, Cloud Island's at
//   0x287974). Only where the game would give a member's container (owner index 0..3); its other answers stay. A member gets its visitor list R+0x170f658 there, as for a character the host befriended. No player's own store goes
//   through this pick (bags are not class-2 types). Logged per caller, type and owner, rate-limited.
// - The repair (once per area entry from the save repairs, pkp_coop_repairs.cpp, authority only): items still in a member's live
//   container (from before this build: the load's 0x5c37c0 has restored the saved copy of each present member by then) are moved
//   into free slots of the world slice of the one keeper character that member befriended in this area (the game's own pick, run
//   with the redirect held, names the container); a member with none or several here, and items with no free slot, stay where they
//   are for the game's own flush into the host's PC box. Each item moved is logged.
// - Log lines for the open points (6.8): every change of the world slices, the visitor list and the member containers on every
//   process (does a member's insert reach the host, what fills the member's visitor list), and the member index table (user id,
//   node, live and saved counts) when it changes, at each area entry before the load's flush and at each pre-save (0x5afd20 keys the
//   saved copies by index, not by user: another join order next session restores one member's copy to another).
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_charown.h"
#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "nxrt/log.h"
#include "nxrt/qpc.h"

namespace nxrt::games::pkp::coop::containers {

namespace {

constexpr const char* kTag = "pkp";

// main +
constexpr uint64_t kPick = 0x2876a4;        // (&u16 actor id, &u32 first, &u32 count) -> the container (slot i at + i * 0x10)
constexpr uint64_t kTypeOf = 0x5b35f4;      // (&u16 actor id) -> the container type, 0 for none
constexpr uint64_t kActorOf = 0x281360;     // (actors, &u16 actor id) -> the actor, or 0
constexpr uint64_t kActors = 0x3561928;     // -> the actor manager (the pick's own read)
constexpr uint64_t kPresent = 0x5342d4;     // (NM, member index) -> bit 0: that member is in the session (0x5c37c0's test)
constexpr uint64_t kSliceCount = 0x280baf0, kSliceFirst = 0x280bb2e;   // u16 by type: a world slice's slots and first slot
// save root +
constexpr uint64_t kLive = 0x1717528;       // a member's live container: + index * kStride, slot i at + i * kSlot
constexpr uint64_t kSavedTown = 0x6ceed0, kSavedCloud = 0xfe87f8;   // the saved copies (CMNDAT / STGDAT 0x11): + index * kStride,
constexpr uint64_t kSavedWord = 0x10;                               // slot i's word at + kSavedWord + i * kSlot
constexpr uint64_t kCommon = 0x13d5970;     // the common store (CMNDAT): types 5 / 8 / 0x18
constexpr uint64_t kVisitorList = 0x170f658;   // a member's visitor list for the same types (unsaved)
constexpr uint64_t kStride = 0x3c0, kSlot = 0x10, kWord = 8, kCount = 0xc;   // slot: u32 word (item id bits 0..12, bit 31 kept), u8
constexpr uint32_t kSlots = 60, kMembers = 4;                                 // count
constexpr uint64_t kCountAt = kCount - kWord;   // the count byte from a slot's word
constexpr uint32_t kIdMask = 0x1fff, kIdMax = 0x11f7, kKeep = 0x80000000u;
constexpr uint32_t kTownTypes = 0x1000120, kCloudTypes = 0x2000480;          // bits 5 / 8 / 0x18 and 7 / 10 / 0x19 (the pick's masks)
constexpr uint8_t kTypeTop = 0x19;
constexpr uint16_t kIdKinds = 4, kIdLow = 0x800;   // actor ids: kind (id >> 12) 1..4, bit 11 clear
// midhook 0x287940
constexpr uint64_t kPickCallerAt = 8;       // x29 + : the pick's saved return address

constexpr double kPickLogEvery = 60.0;      // a pick key seen again: its count, at most this often
constexpr double kWatchEvery = 1.0;         // the slices are compared this often
constexpr size_t kChangeLines = 24;         // per slice and compare; the rest is counted

bool town_type(uint32_t t) { return t <= kTypeTop && ((1u << t) & kTownTypes); }
bool cloud_type(uint32_t t) { return t <= kTypeTop && ((1u << t) & kCloudTypes); }
bool used(uint32_t word) { return (word & kIdMask) - 1u < kIdMax; }

struct PickSeen {
    uint64_t count = 0, logged = 0;
    double at = 0.0;
};

struct Watch {
    std::string name;
    uint64_t word = 0;   // the first slot's word
    uint64_t stride = kSlot;
    uint32_t n = 0;
    std::vector<uint64_t> was;   // word | count << 32 per slot
};

struct State {
    std::mutex pick_lock;
    std::unordered_map<uint64_t, PickSeen> picks;   // caller << 24 | type << 16 | owner << 8 | flag
    std::vector<Watch> watches;
    uint8_t watch_stage = 0xff;
    double next_watch = 0.0;
    std::string members;   // the last member index table line
    uint64_t redirects = 0;
};
State& st() {
    static State s;
    return s;
}

thread_local bool t_bypass = false;   // the repair's own pick: the game's answer, not ours

uint64_t save_root() { return guest::rd<uint64_t>(base() + layout::kSaveRoot); }
uint64_t member_manager() { return guest::deref(guest::deref(base() + layout::kOwnMemberIndexRef)); }

uint8_t host_index() {
    const uint64_t nm = member_manager();
    uint8_t v = 0xff;
    return nm && guest::read(nm + layout::kOwnMirrorIndex, v) ? v : 0xff;
}

uint32_t word_at(uint64_t a) { return guest::ok(a, 8) ? guest::rd<uint32_t>(a) : 0; }
uint8_t count_at(uint64_t word) { return guest::ok(word + kCountAt, 1) ? guest::rd<uint8_t>(word + kCountAt) : 0; }

uint16_t slice_first(uint32_t type) { return guest::rd<uint16_t>(base() + kSliceFirst + type * 2u); }
uint16_t slice_count(uint32_t type) { return guest::rd<uint16_t>(base() + kSliceCount + type * 2u); }

uint32_t used_slots(uint64_t word, uint64_t stride, uint32_t n) {
    uint32_t k = 0;
    for (uint32_t i = 0; i < n; ++i) k += used(word_at(word + i * stride));
    return k;
}

// "slot:id xN" of each used slot.
std::string items(uint64_t word, uint64_t stride, uint32_t n) {
    std::string out;
    for (uint32_t i = 0; i < n; ++i) {
        const uint64_t a = word + i * stride;
        const uint32_t w = word_at(a);
        if (!used(w)) continue;
        out += journal::fmt("%s%u:%u x%u", out.empty() ? "" : ", ", i, w & kIdMask, count_at(a));
    }
    return out.empty() ? std::string("empty") : out;
}

std::string user_id(uint64_t root, uint32_t index) {
    uint8_t b[layout::kUserIdSize] = {};
    if (!guest::read(root + layout::kMemberTable + index * layout::kMemberSize + layout::kMemberUserId, b, sizeof b))
        return "unreadable";
    return journal::fmt("%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x%02x", b[0], b[1], b[2], b[3], b[4], b[5], b[6],
                        b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
}

uint64_t saved_base(uint64_t root) { return root + (session::area_stage() == layout::kCloudStage ? kSavedCloud : kSavedTown); }

// One line per member index: its user id, our node for it (the authority's, from the claim asks), its live and saved containers.
std::string member_table(uint64_t root) {
    std::string out;
    const uint8_t host = host_index();
    for (uint32_t i = 0; i < kMembers; ++i) {
        const uint64_t live = root + kLive + i * kStride + kWord, saved = saved_base(root) + i * kStride + kSavedWord;
        const int node = charown::node_of(static_cast<uint8_t>(i));
        out += journal::fmt("%s[%u%s user %s node %s live %u saved %u]", i ? " " : "", i, i == host ? " host" : "",
                            user_id(root, i).c_str(), node >= 0 ? journal::fmt("n%d", node).c_str() : "-",
                            used_slots(live, kSlot, kSlots), used_slots(saved, kSlot, kSlots));
    }
    return out;
}

void add_watch(std::vector<Watch>& v, std::string name, uint64_t word, uint32_t n) {
    Watch w;
    w.name = std::move(name);
    w.word = word;
    w.n = n;
    v.push_back(std::move(w));
}

std::vector<Watch> watches_here(uint64_t root, uint8_t stage) {
    std::vector<Watch> v;
    for (uint32_t t = 0; t <= kTypeTop; ++t) {
        if (!town_type(t) && !(cloud_type(t) && stage == layout::kCloudStage)) continue;
        const uint16_t first = slice_first(t), n = slice_count(t);
        if (town_type(t)) {
            add_watch(v, journal::fmt("world type 0x%x (common store)", t), root + kCommon + first * kSlot + kWord, n);
            add_watch(v, journal::fmt("visitor list type 0x%x", t), root + kVisitorList + first * kSlot + kWord, n);
        } else {
            add_watch(v, journal::fmt("world type 0x%x (stage store)", t), root + layout::kStageContainerStore + first * kSlot + kWord,
                      n);
        }
    }
    for (uint32_t i = 0; i < kMembers; ++i)
        add_watch(v, journal::fmt("member %u container", i), root + kLive + i * kStride + kWord, kSlots);
    return v;
}

uint64_t snap(uint64_t word) { return word_at(word) | uint64_t{count_at(word)} << 32; }

}  // namespace

int on_pick(::Ctx* c) {
    if (t_bypass || !link::in_session()) return 0;
    const uint32_t type = static_cast<uint32_t>(c->x[20]) & 0xff;
    if (!town_type(type) && !cloud_type(type)) return 0;   // the pick returns no container for it
    const uint8_t host = host_index();
    if (host == 0xff) return 0;
    const uint8_t owner = static_cast<uint8_t>(c->x[22]), flag = static_cast<uint8_t>(c->x[8] & 1);
    // Only where the game would give a member's container: the world store's own picks stay as they are, and an owner index past 3
    // (no member's) keeps the game's "no container".
    if ((town_type(type) ? owner == host : flag != 0) || owner >= kMembers) return 0;
    const uint64_t ret = guest::ok(c->x[29] + kPickCallerAt, 8) ? guest::rd<uint64_t>(c->x[29] + kPickCallerAt) : 0;
    const uint64_t caller = ret >= base() ? ret - base() : ret;
    c->x[22] = host;
    c->x[8] = 1;
    State& s = st();
    std::lock_guard<std::mutex> lock(s.pick_lock);
    ++s.redirects;
    const uint64_t key = (caller & 0xffffffffffull) << 24 | uint64_t{type} << 16 | uint64_t{owner} << 8 | flag;
    PickSeen& p = s.picks[key];
    ++p.count;
    const double now = qpc::seconds();
    if (p.logged && now - p.at < kPickLogEvery) return 0;
    std::string store;
    if (town_type(type)) {
        const uint64_t root = save_root();
        const bool member = !link::is_authority();
        const uint64_t word = root + (member ? kVisitorList : kCommon) + slice_first(type) * kSlot + kWord;
        store = journal::fmt("%s, %u of %u slots used", member ? "the visitor list (a member: 0x5bc41c's temp)" : "the common store",
                             used_slots(word, kSlot, slice_count(type)), slice_count(type));
    } else {
        store = "the stage store";
    }
    NXLOG_I(kTag, "Co-op containers: pick from 0x%llx type 0x%x, owner index %u (host %u)%s: world store (%s) instead of member %u's "
            "container%s", static_cast<unsigned long long>(caller), type, owner, host,
            cloud_type(type) ? journal::fmt(", record +0x178 %u", flag).c_str() : "", store.c_str(), owner,
            p.logged ? journal::fmt("; %llu picks of this kind so far", static_cast<unsigned long long>(p.count)).c_str() : "");
    p.logged = p.count;
    p.at = now;
    return 0;
}

void on_play_start(::Ctx* c) {
    if (!c || !link::acting_authority()) return;
    const uint64_t root = save_root(), nm = member_manager();
    if (!root || !nm) return;
    std::string present;
    for (uint32_t i = 0; i < kMembers; ++i)
        present += journal::fmt("%s%u=%s", i ? " " : "", i, guest::call(c, base() + kPresent, nm, i) & 1 ? "present" : "absent");
    journal::Rec(journal::Area::Sync, "member containers")
        .in("area entry (stage %u), before the load's 0x5c37c0 (present: saved -> live; absent: saved -> the host's PC box): %s",
            session::area_stage(), present.c_str())
        .out("%s", member_table(root).c_str());
}

void on_presave() {
    if (!link::acting_authority()) return;
    const uint64_t root = save_root();
    if (!root) return;
    journal::Rec(journal::Area::Sync, "member containers")
        .in("pre-save: 0x5afd20 packs each live container into the saved copy of the same member index (%s)",
            session::area_stage() == layout::kCloudStage ? "STGDAT 0x11" : "CMNDAT")
        .out("%s", member_table(root).c_str());
}

void repair(::Ctx* c, uint64_t root) {
    if (!c || !root || !link::in_session() || !link::is_authority()) return;
    uint32_t live[kMembers] = {}, total = 0;
    for (uint32_t i = 0; i < kMembers; ++i) total += live[i] = used_slots(root + kLive + i * kStride + kWord, kSlot, kSlots);
    if (!total) return;
    const uint64_t actors = guest::rd<uint64_t>(base() + kActors);
    if (!actors) return;
    // The keeper characters in this area and whose container the game's own pick gives them.
    struct Keeper {
        uint16_t id;
        uint32_t type;
    };
    std::vector<Keeper> of[kMembers];
    const uint64_t sp = guest::scratch(c);
    const uint64_t id_at = sp + 0x10, first_at = sp + 0x18, n_at = sp + 0x1c;
    const uint64_t live_base = root + kLive;
    t_bypass = true;
    for (uint16_t kind = 1; kind <= kIdKinds; ++kind)
        for (uint16_t low = 0; low < kIdLow; ++low) {
            const uint16_t id = static_cast<uint16_t>(kind << 12 | low);
            guest::wr<uint16_t>(id_at, id);
            if (!guest::call(c, base() + kActorOf, actors, id_at, 0, 0, 0, sp)) continue;
            const uint32_t type = static_cast<uint32_t>(guest::call(c, base() + kTypeOf, id_at, 0, 0, 0, 0, sp)) & 0xff;
            if (!town_type(type) && !cloud_type(type)) continue;
            const uint64_t got = guest::call(c, base() + kPick, id_at, first_at, n_at, 0, 0, sp);
            if (got < live_base || got >= live_base + kMembers * kStride || (got - live_base) % kStride) continue;
            of[(got - live_base) / kStride].push_back(Keeper{id, type});
        }
    t_bypass = false;
    uint32_t moved_all = 0;
    for (uint32_t i = 0; i < kMembers; ++i) {
        if (!live[i]) continue;
        const uint64_t from = root + kLive + i * kStride + kWord;
        std::string keepers;
        uint32_t type = 0;
        bool one = true;
        for (const Keeper& k : of[i]) {
            keepers += journal::fmt("%s0x%04x type 0x%x", keepers.empty() ? "" : ", ", k.id, k.type);
            if (type && k.type != type) one = false;
            type = k.type;
        }
        const std::string before = items(from, kSlot, kSlots);
        if (!type || !one) {
            journal::Rec(journal::Area::Sync, "save repair")
                .in("member %u's container (user %s): %u item(s) %s; its keeper characters here: %s", i, user_id(root, i).c_str(),
                    live[i], before.c_str(), keepers.empty() ? "none" : keepers.c_str())
                .out("left as it is: %s; the game moves it to the host's PC box when that member leaves or is absent at a load",
                     type ? "several container types share these slots (first 0 for every type), not told apart" : "no keeper here");
            continue;
        }
        const uint64_t to = (town_type(type) ? root + kCommon : root + layout::kStageContainerStore) + slice_first(type) * kSlot + kWord;
        const uint32_t n = slice_count(type);
        uint32_t moved = 0, next = 0;
        for (uint32_t j = 0; j < kSlots; ++j) {
            const uint64_t src = from + j * kSlot;
            const uint32_t w = word_at(src);
            if (!used(w)) continue;
            while (next < n && used(word_at(to + next * kSlot))) ++next;
            if (next >= n) break;
            const uint64_t dst = to + next * kSlot;
            const uint8_t cnt = count_at(src);
            guest::wr<uint32_t>(dst, (word_at(dst) & kKeep) | (w & ~kKeep));
            guest::wr<uint8_t>(dst + kCountAt, cnt);
            guest::wr<uint32_t>(src, w & kKeep);   // as the game's own flush clears it (0x535f0c)
            guest::wr<uint8_t>(src + kCountAt, 0);
            NXLOG_I(kTag, "Co-op containers: member %u's slot %u item %u x%u -> world type 0x%x slot %u (store slot %u)", i, j,
                    w & kIdMask, cnt, type, next, slice_first(type) + next);
            ++moved;
            ++next;
        }
        moved_all += moved;
        const uint32_t left = used_slots(from, kSlot, kSlots);
        journal::Rec(journal::Area::Sync, "save repair")
            .in("member %u's container (user %s): %u item(s) %s; its keeper character(s) here: %s", i, user_id(root, i).c_str(), live[i],
                before.c_str(), keepers.c_str())
            .out("%u moved into world type 0x%x (%u slots, now %s); %u left for the game's flush to the host's PC box", moved, type, n,
                 items(to, kSlot, n).c_str(), left)
            .expect("%u left", live[i] - moved)
            .ok(left == live[i] - moved);
    }
    if (moved_all) savenow::owe();
}

void tick(::Ctx* c, bool in_game) {
    State& s = st();
    if (!c || !link::in_session() || !session::area_settled(in_game)) return;
    const double now = qpc::seconds();
    if (now < s.next_watch) return;
    s.next_watch = now + kWatchEvery;
    const uint64_t root = save_root();
    if (!root) return;
    const std::string table = member_table(root);
    if (table != s.members) {
        NXLOG_I(kTag, "Co-op containers: member index table (%s, host index %u): %s", link::is_authority() ? "the authority" : "a member",
                host_index(), table.c_str());
        s.members = table;
    }
    const uint8_t stage = session::area_stage();
    if (stage != s.watch_stage) {   // another area: its stage store is another one; every slice starts again from a baseline
        s.watches = watches_here(root, stage);
        s.watch_stage = stage;
        for (Watch& w : s.watches) {
            w.was.resize(w.n);
            for (uint32_t i = 0; i < w.n; ++i) w.was[i] = snap(w.word + i * w.stride);
            NXLOG_I(kTag, "Co-op containers: stage %u baseline, %s (%u slots): %s", stage, w.name.c_str(), w.n,
                    items(w.word, w.stride, w.n).c_str());
        }
        return;
    }
    for (Watch& w : s.watches) {
        size_t changed = 0;
        for (uint32_t i = 0; i < w.n; ++i) {
            const uint64_t v = snap(w.word + i * w.stride);
            if (v == w.was[i]) continue;
            if (changed++ < kChangeLines)
                NXLOG_I(kTag, "Co-op containers: %s slot %u: item %u x%u -> item %u x%u (%s)", w.name.c_str(), i,
                        used(static_cast<uint32_t>(w.was[i])) ? static_cast<uint32_t>(w.was[i]) & kIdMask : 0,
                        static_cast<uint32_t>(w.was[i] >> 32), used(static_cast<uint32_t>(v)) ? static_cast<uint32_t>(v) & kIdMask : 0,
                        static_cast<uint32_t>(v >> 32), link::is_authority() ? "the authority" : "a member");
            w.was[i] = v;
        }
        if (changed > kChangeLines)
            NXLOG_I(kTag, "Co-op containers: %s: %zu more slot change(s) not listed", w.name.c_str(), changed - kChangeLines);
    }
}

void on_session_change(bool joined) {
    State& s = st();
    {
        std::lock_guard<std::mutex> lock(s.pick_lock);
        if (s.redirects)
            NXLOG_I(kTag, "Co-op containers: session %s; %llu pick(s) redirected to the world store in the last one", joined ? "joined"
                    : "left", static_cast<unsigned long long>(s.redirects));
        s.picks.clear();
        s.redirects = 0;
    }
    s.watches.clear();
    s.watch_stage = 0xff;
    s.members.clear();
}

void reset() {
    State& s = st();
    {
        std::lock_guard<std::mutex> lock(s.pick_lock);
        s.picks.clear();
        s.redirects = 0;
    }
    s.watches.clear();
    s.watch_stage = 0xff;
    s.members.clear();
    s.next_watch = 0.0;
}

}  // namespace nxrt::games::pkp::coop::containers
