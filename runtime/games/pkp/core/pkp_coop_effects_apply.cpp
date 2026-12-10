// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: the authority applies a member's claimed record effects (pkp_coop_effects.h).
#include <string>
#include <vector>

#include "core/pkp_coop_acting.h"
#include "core/pkp_coop_claims.h"
#include "core/pkp_coop_effects.h"
#include "core/pkp_coop_epoch.h"
#include "core/pkp_coop_flight.h"
#include "core/pkp_coop_internal.h"
#include "core/pkp_coop_refuse.h"
#include "core/pkp_journal.h"
#include "core/pkp_layout.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp::coop::effects {

namespace {

constexpr const char* kTag = "pkp";
constexpr refuse::Reason kUnheld{"effects.unheld", journal::Area::Sync, 10.0};
constexpr refuse::Reason kStaleGen{"effects.stale_gen", journal::Area::Sync, 10.0};
constexpr uint16_t kBatchMax = 1024;
constexpr uint32_t kQuestStateMax = 4;                 // a quest's states 0..4 (story: listed, started, complete, closed)
constexpr uint32_t kRanBit = 0x200, kEdgeBit = 0x100, kDoneBit = 0x10000;   // ContentProgress value bits (pkp_coop_stores.h)

struct Item {
    uint8_t store;
    uint64_t key;
    uint32_t old_value, new_value;
};

struct Count {
    uint32_t applied = 0, same = 0, refused = 0, no_applier = 0;
};

struct Pass {
    ::Ctx* c;
    int from;
    Count n;
};

// The authority's own value of one key of a store (0: absent or the store is not readable now).
uint32_t host_value(::Ctx* c, stores::Store store, uint64_t key) {
    std::vector<stores::Entry> v;
    if (!stores::read(c, store, v)) return 0;
    for (const stores::Entry& e : v)
        if (e.key == key) return e.value;
    return 0;
}

std::string key_name(stores::Store store, uint64_t key) {
    return store == stores::Store::ContentProgress ? claims::record_name(key) : "key " + std::to_string(key);
}

void applied(Pass& x, stores::Store store, const Item& it, const std::string& what) {
    ++x.n.applied;
    NXLOG_I(kTag, "Co-op effects: applied %s %s 0x%x -> 0x%x from n%d: %s", stores::name(store), key_name(store, it.key).c_str(), it.old_value,
            it.new_value, x.from, what.c_str());
}

void same(Pass& x, stores::Store store, const Item& it, const std::string& what) {
    ++x.n.same;
    NXLOG_I(kTag, "Co-op effects: skipped %s %s 0x%x -> 0x%x from n%d: %s", stores::name(store), key_name(store, it.key).c_str(), it.old_value,
            it.new_value, x.from, what.c_str());
}

void refused(Pass& x, stores::Store store, const Item& it, const std::string& why) {
    ++x.n.refused;
    NXLOG_W(kTag, "Co-op effects: refused %s %s 0x%x -> 0x%x from n%d: %s", stores::name(store), key_name(store, it.key).c_str(), it.old_value,
            it.new_value, x.from, why.c_str());
}

void no_applier(Pass& x, stores::Store store, const Item& it, uint32_t host, const std::string& what) {
    ++x.n.no_applier;
    NXLOG_W(kTag, "Co-op effects: no applier for %s key %llu 0x%x->0x%x from n%d (%s; the authority has 0x%x, %s)", stores::name(store),
            static_cast<unsigned long long>(it.key), it.old_value, it.new_value, x.from, what.c_str(), host,
            key_name(store, it.key).c_str());
    flight::effect_unapplied(stores::category(store), it.key, host, it.new_value);
}

// QuestState: the state byte, up through the story step's setter (state alone: the sets, content post and lists are the authority's own
// pump's and the member steps').
void apply_quest(Pass& x, const Item& it, uint32_t host) {
    const stores::Store store = stores::Store::QuestState;
    const uint32_t id = static_cast<uint32_t>(it.key), to = it.new_value & 0xff;
    if (it.key - 1 >= layout::kQuestWordCount || to > kQuestStateMax) {
        refused(x, store, it, "the quest id or the state is out of range");
        return;
    }
    const int cur = story::quest_state(id);
    if (cur < 0) {
        refused(x, store, it, "the quest words are not readable here now");
        return;
    }
    if (static_cast<uint32_t>(cur) == to) {
        same(x, store, it, journal::fmt("the authority's state is %d already", cur));
        return;
    }
    if (to < static_cast<uint32_t>(cur)) {
        refused(x, store, it, journal::fmt("it would lower the authority's state %d to %u (a lower state is the digests' call)", cur, to));
        return;
    }
    if (story::write_state(x.c, id, static_cast<uint8_t>(to)))
        applied(x, store, it, journal::fmt("quest %u state %d -> %u through the story step's setter (state alone, no sets run)", id, cur, to));
    else
        refused(x, store, it, journal::fmt("the story setter did not take state %u (state %d, host value 0x%x)", to, story::quest_state(id), host));
}

// ContentProgress: the ran bit and the spent state, as claims spend() writes them; the rest has no applier.
void apply_content(Pass& x, const Item& it, uint32_t host) {
    const stores::Store store = stores::Store::ContentProgress;
    const uint32_t diff = it.old_value ^ it.new_value;
    const uint32_t lo_old = it.old_value & 0xff, lo_new = it.new_value & 0xff;
    const bool ran = (diff & kRanBit) && (it.new_value & kRanBit);
    const bool state = lo_old != lo_new && lo_new == 2;
    if ((diff & kRanBit) && !ran) no_applier(x, store, it, host, "the ran bit went down");
    if (diff & (kEdgeBit | kDoneBit)) no_applier(x, store, it, host, journal::fmt("bits 0x%x (edge done / done) changed", diff & (kEdgeBit | kDoneBit)));
    if (lo_old != lo_new && lo_new != 2 && !(lo_old <= 1 && lo_new <= 1))
        no_applier(x, store, it, host, journal::fmt("progress state %u -> %u", lo_old, lo_new));
    if (!ran && !state) {
        if (!(diff & ~0xffu) && lo_old <= 1 && lo_new <= 1) same(x, store, it, "only the member's own run state moved (0 or 1)");
        return;
    }
    std::string what;
    switch (claims::apply_progress(it.key, ran, state ? 2 : -1, &what)) {
    case claims::Apply::Done: applied(x, store, it, what); break;
    case claims::Apply::Same: same(x, store, it, what); break;
    case claims::Apply::Refused: refused(x, store, it, what); break;
    }
}

// BuildSlot: the record state (bits 0..7) 9 -> 0xc through the game's completer. Other rises have no applier: the states 8, 9, 0xa, 0xd
// and 0xe are entered by the building's own tick on the authority (0x86adb0, 0x86b3e0, 0x859540, 0x8739f8, 0x71ce30, 0x866924,
// 0x875a40), each wrapping SetBuildState 0x865da4 in the state's own entry calls (vt+0x888, vt+0x8c0, vt+0x8b8 ...), so a bare
// SetBuildState would skip them; 9 -> 0xc is the one entry with a single game call. The object state and the scaffold step follow the
// record state on the authority: a difference in them alone is logged.
void apply_build(Pass& x, const Item& it, uint32_t host) {
    const stores::Store store = stores::Store::BuildSlot;
    constexpr uint32_t kBuilt = 9, kDone = 0xc, kActive = 1u << 24;
    const uint32_t slot = static_cast<uint32_t>(it.key);
    const uint32_t to = it.new_value & 0xff, from = it.old_value & 0xff, cur = host & 0xff;
    const std::string have = journal::fmt("slot %u: member record state %u -> %u (object %u, step %u), authority record state %u (object %u, step %u)",
                                          slot, from, to, (it.new_value >> 8) & 0xff, (it.new_value >> 16) & 0xff, cur, (host >> 8) & 0xff,
                                          (host >> 16) & 0xff);
    if (it.key >= layout::kBuildRecordCount) {
        refused(x, store, it, "the build record slot is out of range (" + have + ")");
        return;
    }
    if (!(host & kActive)) {
        no_applier(x, store, it, host, "no active build record in that slot on the authority; " + have);
        return;
    }
    if (to == cur) {
        same(x, store, it, journal::fmt("the record state is %u on both; only the object state or the scaffold step differs, they follow the record "
                                        "state on the authority (not written); %s", cur, have.c_str()));
        return;
    }
    if (to < cur) {
        refused(x, store, it, journal::fmt("it would lower the authority's record state %u to %u (not applied upward only); %s", cur, to, have.c_str()));
        return;
    }
    if (to == kDone && cur == kBuilt) {
        const builddone::Confirmed r = builddone::confirm_build(x.c, slot, "effects");
        if (!r.called) {
            refused(x, store, it, journal::fmt("the completer was not called: %s; %s", r.why.c_str(), have.c_str()));
            return;
        }
        applied(x, store, it, journal::fmt("%s: the game's completer 0x863d48(obj) ran for type %d: object state %d -> %d at once; the state is read "
                                           "again next frame (build confirm backstop line, by effects)", have.c_str(), r.type, r.before, r.after));
        return;
    }
    no_applier(x, store, it, host,
               journal::fmt("a rise %u -> %u that the authority's own tick makes (the member is ahead of it); only 9 -> 0xc has a single game call; %s",
                            cur, to, have.c_str()));
}

void apply(Pass& x, const Item& it) {
    if (it.store >= stores::count()) {
        ++x.n.refused;
        NXLOG_W(kTag, "Co-op effects: refused store %u key %llu 0x%x -> 0x%x from n%d: no such store", it.store,
                static_cast<unsigned long long>(it.key), it.old_value, it.new_value, x.from);
        return;
    }
    const stores::Store store = static_cast<stores::Store>(it.store);
    const uint32_t host = host_value(x.c, store, it.key);
    if (host == it.new_value) {
        same(x, store, it, "the authority's value is the same");
        return;
    }
    switch (store) {
    case stores::Store::QuestState: apply_quest(x, it, host); break;
    case stores::Store::ContentProgress: apply_content(x, it, host); break;
    case stores::Store::BuildSlot: apply_build(x, it, host); break;
    }
}

}  // namespace

void on_message(::Ctx* c, int from, uint8_t, wire::Reader& r) {
    const uint64_t claim = r.u64();
    const uint32_t gen = r.u32(), world = r.u32();
    const uint16_t n = r.u16();
    if (!r.ok() || !link::is_authority()) return;
    if (n > kBatchMax) {
        NXLOG_W(kTag, "Co-op effects: n%d's batch for claim 0x%llx names %u effects (more than %u): dropped", from,
                static_cast<unsigned long long>(claim), n, kBatchMax);
        return;
    }
    std::vector<Item> items;
    items.reserve(n);
    for (uint16_t i = 0; i < n; ++i) {
        Item it{};
        it.store = r.u8();
        it.key = r.u64();
        it.old_value = r.u32();
        it.new_value = r.u32();
        items.push_back(it);
    }
    const std::string name = claims::record_name(claim);
    if (!r.ok()) {
        NXLOG_W(kTag, "Co-op effects: n%d's batch for claim %s is truncated (%u effects named): dropped", from, name.c_str(), n);
        return;
    }
    NXLOG_I(kTag, "Co-op effects: batch received from n%d: claim %s (key 0x%llx) gen %u epoch %u, %u effect(s)", from, name.c_str(),
            static_cast<unsigned long long>(claim), gen, world, n);
    Pass x{c, from, {}};
    int owner = -1;
    uint32_t held_gen = 0;
    const char* why = nullptr;
    if (!claims::record_claim(claim, &owner, &held_gen)) {
        why = "no claim is held on that record here (it ended, was given up, or was never granted)";
        refuse::say(kUnheld, from, "record %s: %u effect(s) from n%d for a claim that is not held: not applied", name.c_str(), n, from);
    } else if (owner != from) {
        why = "the claim on that record is held by another node";
        refuse::say(kUnheld, from, "record %s: %u effect(s) from n%d, the claim is held by n%d: not applied", name.c_str(), n, from, owner);
    } else if (!gen || gen != held_gen) {
        why = "the claim generation differs (its claim was replaced, or it carries none)";
        flight::claim(static_cast<uint8_t>(lease::KindId::Record), claim, from, 4, 0);
        refuse::say(kStaleGen, from, "record %s: %u effect(s) from n%d for gen %u, the claim now is gen %u: not applied", name.c_str(), n, from,
                    gen, held_gen);
    }
    if (why) {
        for (const Item& it : items) {
            const stores::Store store = static_cast<stores::Store>(it.store < stores::count() ? it.store : 0);
            refused(x, store, it, journal::fmt("%s (held by n%d, gen %u; batch gen %u)", why, owner, held_gen, gen));
        }
    } else {
        if (world != epoch::world())
            NXLOG_W(kTag, "Co-op effects: claim %s: n%d's batch carries world epoch %u, this authority's is %u, but it holds the claim at gen %u: "
                    "accepted", name.c_str(), from, world, epoch::world(), gen);
        const acting::ActingAs acts(acting::player_index(from), "record effects", from);
        for (const Item& it : items) apply(x, it);
    }
    NXLOG_I(kTag, "Co-op effects: batch of %u from n%d for claim %s: applied %u, same %u, refused %u, no applier %u", n, from, name.c_str(),
            x.n.applied, x.n.same, x.n.refused, x.n.no_applier);
}

}  // namespace nxrt::games::pkp::coop::effects
