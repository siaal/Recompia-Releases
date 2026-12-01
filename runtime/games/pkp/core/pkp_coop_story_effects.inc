// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op story, the quest effect classes and the dispatcher check (included by pkp_coop_story.cpp inside its anonymous namespace).

// Quest effect kinds by what they write (RE-Q19, the dispatcher 0x11b214, kinds 1..0x39; the kind is the index). A member runs a kind
// itself iff its class is P, S, L or K; everything else is the authority's (the group record, kRecords and the game's replication
// carry it). A kind with two classes is listed by its primary one. kSkipReplay: a replayed step does not run it (popups whose bytes
// the union parts carry, the music).
enum Effect : uint8_t {
    None = 0,
    P,   // personal: the process's own player (own bytes, bag, popups)
    S,   // story byte: an idempotent bit write, the same value on every process
    L,   // local presentation (music, fade)
    K,   // a CMNDAT world field in no record that a member keeps by design: its own clock override
    G,   // group field: the group record carries it, a member's write is put back
    R,   // a field of a kRecords record
    W,   // the live world: the authority's run reaches members by the game's replication
    N,   // a CMNDAT world field in no record (a gap): stays with the authority
    Q,   // closes or touches another quest: the authority's (0x15's close is complete for state writes; 0x02's event is a P kind)
    U,   // no quest row uses it (0x23): not run on a member, harmless
    kSkipReplay = 0x80,
};
constexpr uint8_t kEffectClass[0x3a] = {
    None,   // 0 and 0x3a.. : none
    G, P | kSkipReplay, P | kSkipReplay, S, R, G, L | kSkipReplay, W, L, K,   // 0x01..0x0a
    W, W, W, W, W, G, W, None, R, S,                                         // 0x0b..0x14
    Q, W, R, W, G, W, R, R, R, P,                                            // 0x15..0x1e
    P, W, R, N, U, W, W, G, S, W,                                            // 0x1f..0x28
    S, R, W, W, G, R, G, P | kSkipReplay, R, R,                              // 0x29..0x32
    R, W, W, W, G, G, W,                                                     // 0x33..0x39
};
constexpr uint8_t kEffectBranch[0x39] = {   // main + 0x2805c68: the dispatcher's byte table, kind - 1 (sha1 prefix f2dcd9164782)
    0x00, 0x01, 0x0c, 0x0d, 0x1d, 0x1e, 0x30, 0x31, 0x32, 0x34, 0x35, 0x36, 0x37, 0x39, 0x3a, 0x3b, 0xd0, 0xd9, 0x3c,
    0x3d, 0x50, 0xda, 0x51, 0x52, 0x53, 0x54, 0x56, 0xdb, 0xdc, 0x57, 0x61, 0x71, 0x72, 0xdd, 0x81, 0x82, 0xde, 0x83,
    0x84, 0x85, 0x86, 0x8c, 0x98, 0xe3, 0x99, 0xae, 0xaf, 0xb0, 0xe4, 0xba, 0xbb, 0xbc, 0xe5, 0xe6, 0xbd, 0xcf, 0xe7};
constexpr uint64_t kEffectBranchTable = 0x2805c68;

// The dispatcher's byte table is read once and compared with the one the classes were derived from. A kind whose byte differs may be
// another handler now: it is not run on a member and not guessed at; the others keep their class.
bool effect_trusted(uint8_t kind) {
    static bool read = false;
    static bool same[sizeof kEffectBranch] = {};
    if (!read) {
        read = true;
        unsigned differ = 0;
        const bool mapped = guest::ok(base() + kEffectBranchTable, sizeof kEffectBranch);
        for (unsigned i = 0; i < sizeof kEffectBranch; ++i) {
            same[i] = mapped && guest::rd<uint8_t>(base() + kEffectBranchTable + i) == kEffectBranch[i];
            if (!same[i]) {
                ++differ;
                NXLOG_W(kTag, "Co-op story: quest effect kind 0x%02x: the dispatcher's branch byte is not the one its class was derived from "
                              "(not run on a member)", i + 1);
            }
        }
        if (!differ) NXLOG_I(kTag, "Co-op story: the quest effect dispatcher's table (main+0x%llx) is the one the effect classes came from",
                             static_cast<unsigned long long>(kEffectBranchTable));
    }
    return kind >= 1 && kind <= sizeof kEffectBranch && same[kind - 1];
}

constexpr uint8_t kQuestMusicEffect = 0x07, kTimeZoneEffect = 0x09;   // 0x09 (L) runs on a member for zone 0 (u8 +2) only
constexpr uint8_t kEffectLast = 0x39;
constexpr uint64_t kWildPopEffectFn = 0x123008;   // effect 0x33's handler: the command's fields -> the call 0x1240dc
constexpr uint8_t kWildPopEffect = 0x33;
