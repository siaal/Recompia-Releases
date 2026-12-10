// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: the journal's room watcher (pkp_journal_watch.h): a house / the Center entered and left through its door (#1220).
// The door's passage 0x7adc60 blacks the screen (j.travel "fade out ... from=0x7ae17c") and leaves the reopen to the room sequence
// (pkp_layout.h kRoomSeq). The game's visitor path asks the host (AccessRoom_Request, sent by the entry 0x7b25a0 / exit 0x7b3ca0) and
// its sequence waits for AccessRoom_Response (0x54e0ac -> 0x95d120 sets the answer); in a co-op session a member takes the host's
// local path instead (role rows "room", pkp_coop_role_table.inc), so no request should be sent by this build. Recorded: each entry
// and exit (player, room, session bits), each request a host handles and each answer a member applies (an older build's member still
// asks), and every change of each local player's sequence state / answer (a poll, written only on change).
#include <cinttypes>

#include "core/pkp_guest.h"
#include "core/pkp_journal.h"
#include "core/pkp_journal_watch.h"
#include "core/pkp_layout.h"

namespace nxrt::games::pkp::journal {

namespace {

constexpr Area kArea = Area::Travel;
constexpr uint8_t kPlayers = 2;

struct State {
    int64_t seen[kPlayers][2] = {{-2, -2}, {-2, -2}};   // last state / answer written per player (-2: none yet)
};
State& st() {
    static State s;
    return s;
}

uint64_t lr(::Ctx* c) { return c->x[30] - base(); }

uint8_t session_byte() {
    const uint64_t g = guest::rd<uint64_t>(base() + layout::kGameState);
    return g && guest::ok(g + layout::kStateSession, 1) ? guest::rd<uint8_t>(g + layout::kStateSession) : 0;
}

uint64_t seq_of(uint8_t player) {
    const uint64_t mgr = guest::rd<uint64_t>(base() + layout::kRoomMgr);
    const uint64_t seq = mgr ? mgr + layout::kRoomSeq + player * layout::kRoomSeqSize : 0;
    return seq && guest::ok(seq, layout::kRoomSeqTimer + 4) ? seq : 0;
}

std::string seq_text(uint8_t player) {
    const uint64_t seq = player < kPlayers ? seq_of(player) : 0;
    if (!seq) return "sequence unreadable";
    return fmt("sequence state %d answer %d room 0x%x timer %.2f s", static_cast<int32_t>(guest::rd<uint32_t>(seq + layout::kRoomSeqState)),
               static_cast<int32_t>(guest::rd<uint32_t>(seq + layout::kRoomSeqAnswer)), guest::rd<uint32_t>(seq + layout::kRoomSeqKey),
               static_cast<double>(guest::rd<float>(seq + layout::kRoomSeqTimer)));
}

// 0x7b25a0(mgr, w1 player, x2 record): the game's visitor arm (session bit 2, no role row) sends AccessRoom_Request and waits.
void room_enter(::Ctx* c) {
    const uint64_t r = c->x[2];
    const uint8_t player = static_cast<uint8_t>(c->x[1]);
    const uint8_t sess = session_byte();
    Rec rec(kArea, "room entry 0x7b25a0");
    if (guest::ok(r, 0x13))
        rec.in("player=%u room id=%u +0xc=0x%x kind=%u +0x12=%u", player, guest::rd<uint32_t>(r + 8), guest::rd<uint32_t>(r + 0xc),
               guest::rd<uint8_t>(r + 0x10), guest::rd<uint8_t>(r + 0x12));
    else
        rec.in("player=%u record=0x%" PRIx64 " unreadable", player, r);
    rec.in("session=0x%02x; %s; from=0x%" PRIx64, sess, seq_text(player).c_str(), lr(c));
    rec.out("%s", sess ? "in a session: entered locally as the host does when the role row 0x7b2694 is armed (no AccessRoom request)"
                       : "offline: entered locally");
    rec.step();
}

// 0x7b3ca0(mgr, w1 player, w2 room index + 1, s0, ...): the same split on the way out.
void room_leave(::Ctx* c) {
    const uint8_t player = static_cast<uint8_t>(c->x[1]);
    Rec rec(kArea, "room exit 0x7b3ca0");
    rec.in("player=%u room=%u s0=%.3f session=0x%02x; %s; from=0x%" PRIx64, player, static_cast<uint32_t>(c->x[2]),
           static_cast<double>(c->v[0].f[0]), session_byte(), seq_text(player).c_str(), lr(c));
    rec.out("left locally as the host does when the role row 0x7b3db0 is armed (no AccessRoom request)");
    rec.step();
}

// 0x54dde4(msg): AccessRoom_Request reached this process; only the host (IsHost) handles it, by kind.
void ask_host(::Ctx* c) {
    const uint64_t m = c->x[0];
    Rec rec(kArea, "AccessRoom_Request in 0x54dde4");
    if (guest::ok(m, 0x41))
        rec.in("member=%u room=%u kind=%u (0 enter, 1 leave) session=0x%02x", guest::rd<uint8_t>(m + 0x34), guest::rd<uint32_t>(m + 0x38),
               guest::rd<uint8_t>(m + 0x40), session_byte());
    else
        rec.in("msg=0x%" PRIx64 " unreadable session=0x%02x", m, session_byte());
    rec.out("the host answers by kind (0x966320 / 0x9667c0 / 0x966660); a member's request means an older build asked");
    rec.step();
}

// 0x54e0ac(msg): AccessRoom_Response reached this process; a visitor applies it (granted 0x966a00, refused 0x966b40).
void answer(::Ctx* c) {
    const uint64_t m = c->x[0];
    Rec rec(kArea, "AccessRoom_Response in 0x54e0ac");
    if (guest::ok(m, 0x3b)) {
        const uint8_t granted = guest::rd<uint8_t>(m + 0x3a);
        rec.in("room=%u result=%u +0x39=%u granted=%u session=0x%02x; player 0 %s", guest::rd<uint32_t>(m + 0x34), guest::rd<uint8_t>(m + 0x38),
               guest::rd<uint8_t>(m + 0x39), granted, session_byte(), seq_text(0).c_str());
        rec.out("%s", granted ? "granted: 0x966a00 sets the sequence's answer 1" : "refused: 0x966b40");
    } else {
        rec.in("msg=0x%" PRIx64 " unreadable", m);
    }
    rec.step();
}

// 0x95d120(seq, w1, w2): the answer setter (only while the sequence state is 0..19).
void answer_set(::Ctx* c) {
    const uint64_t seq = c->x[0];
    Rec rec(kArea, "room answer set 0x95d120");
    rec.in("seq=0x%" PRIx64 " w1=0x%x w2=%u", seq, static_cast<uint32_t>(c->x[1]), static_cast<uint32_t>(c->x[2]));
    if (guest::ok(seq, layout::kRoomSeqTimer + 4))
        rec.in("state before %d answer before %d", static_cast<int32_t>(guest::rd<uint32_t>(seq + layout::kRoomSeqState)),
               static_cast<int32_t>(guest::rd<uint32_t>(seq + layout::kRoomSeqAnswer)));
    rec.out("answer 1 if the state is below 20");
    rec.step();
}

// Each local player's room sequence: a line whenever its state or answer changes.
void poll(::Ctx*, bool in_game) {
    State& s = st();
    if (!in_game) return;
    for (uint8_t p = 0; p < kPlayers; ++p) {
        const uint64_t seq = seq_of(p);
        if (!seq) continue;
        const int64_t state = static_cast<int32_t>(guest::rd<uint32_t>(seq + layout::kRoomSeqState));
        const int64_t ans = static_cast<int32_t>(guest::rd<uint32_t>(seq + layout::kRoomSeqAnswer));
        if (state == s.seen[p][0] && ans == s.seen[p][1]) continue;
        const bool first = s.seen[p][0] == -2;
        s.seen[p][0] = state;
        s.seen[p][1] = ans;
        if (first && (state < 0 || state >= layout::kRoomSeqIdle)) continue;   // idle at the start: nothing to say
        step(kArea, "room sequence", "player %u: %s (%s); session=0x%02x", p, seq_text(p).c_str(),
             state >= 0 && state < 10 ? "entering" : state >= 10 && state < static_cast<int64_t>(layout::kRoomSeqIdle) ? "leaving" : "idle",
             session_byte());
    }
}

void reset() { st() = State{}; }

constexpr WatchSite kSites[] = {
    {{layout::kRoomEnter, 0xb9400008u, true}, &room_enter, "room entry 0x7b25a0"},   // ldr w8, [x0]
    {{layout::kRoomLeave, kPacibsp, true}, &room_leave, "room exit 0x7b3ca0"},
    {{layout::kRoomAskHost, kPacibsp, true}, &ask_host, "AccessRoom_Request handler 0x54dde4"},
    {{layout::kRoomAnswer, kPacibsp, true}, &answer, "AccessRoom_Response apply 0x54e0ac"},
    {{layout::kRoomAnswerSet, kPacibsp, true}, &answer_set, "room answer setter 0x95d120"},
};

}  // namespace

const Watcher kRoomsWatcher = {"rooms", kSites, sizeof kSites / sizeof kSites[0], &poll, &reset};

}  // namespace nxrt::games::pkp::journal
