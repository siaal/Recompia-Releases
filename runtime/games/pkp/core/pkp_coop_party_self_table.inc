// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's party identity table (pkp_coop_party_self.cpp): the places where the game compares a world stamp
// (a user id it wrote into the world: a creature's parents, a job's user, a request owner's record) with this process's user id
// (save root + 0x13d3a89) and so asks "is this stamp mine". In a session every such stamp is the party's: a stamp that is any
// session player's user id (party::is_self) reads as this player's. Outside a session the game's own compare runs.
// RE and the census of every reader: modding-docs coop-v2/IDENTITY-CENSUS-RE.md (Q9 of the authority rework, step 3).
//
// What is a row and what is not. Only compares the census classes PARTY. The own id at save root + 0x13d3a89 itself is never
// changed, and nothing that stays per player gets a row: the stamp writers (0x2cfc88, 0x25adec, 0x31d3a0, the befriend and job
// owner writers), the session protocol (join, the duplicate-user check 0x547c94), the poll's busy routing 0x581da0, the player's own
// bag, UI and notices. The rows write nothing to the world: they answer.
//
// One row per site (pkp_coop_party_self.cpp sorts them at compile time and refuses a site listed twice). The kinds:
//   PKP_PARTY_SELF(site, stamp_lo, stamp_hi, own_lo, own_hi, word, tag, what)  an inline 16-byte compare of a stamp with an id
//     site       main offset of the compare's first instruction (`cmp` of the two low halves, or the first `eor`); a midhook, so
//                both ids are still in registers
//     stamp_lo/hi  the registers holding the stamp's two u64 halves
//     own_lo/hi    the registers holding the id it is compared with (this player's, or a player slot's); when both are session
//                  players' ids, the stamp is written into them, so the game's own compare reads "equal". Only where nothing reads
//                  own_lo / own_hi after the compare as anything but its operand (checked at every row, below)
//   PKP_PARTY_SELF_GROUP(site, stamp_lo, stamp_hi, own_lo, own_hi, row_reg, data_off, word, tag, what)  the same compare where the
//     game reads the stamp from this process's own save records (no visitor select): on a member, outside Cloud Island, the stamp
//     is taken from the group's record of the same character instead (the member's copy of the host's, save root + 0x14c2d28 +
//     (data id + 4) * 0x180 + 8), as the talk rows 0x4d35f8 / 0x4a1adc do
//     row_reg, data_off  the u16 data id is at [row_reg + data_off] (1..0x3ff, the game's own bound)
//   PKP_PARTY_SELF_FN(entry, id_reg, word, tag, what)  a function that compares a creature's stamps with an id passed by pointer,
//     answered by caller (an entry hook: x30 the caller; id_reg the register holding the &u16[8] id). For a Party caller in a session
//     whose id is a session player's, the answer is the game's own for that id or, when false, true when the game answers true for
//     any other session player's id (the function itself is asked, once per id; the hook lets those calls through)
//   PKP_PARTY_SELF_CALL(site, cls, what)  one call site of the FN row (`bl` at site; return address site + 4), every one listed:
//     Party    gets the party's answer
//     Talk     keeps the game's answer: a midhook of its own answers it (pkp_coop_talk.cpp)
//     Unknown  keeps the game's answer (census UNKNOWN, no behaviour change); the party's answer is computed and logged where it
//              would differ, a bounded number of lines per caller and session, so a tester log can settle the class
//     A call from a return address in no row is one `refuse` line (party.self_caller) and keeps the game's answer.
//   word      the instruction word at the site, checked with every co-op site before the hooks are armed
//   tag       the system, short (shown in the answer lines)
//   what      what changes for the players
// Every row needs its `entryhook` / `midhook 0x71<site>` line in recomp/games/pkp/main.sites (the co-op party identity block).
//
// The pkp_coop.cpp site table includes this file too (each SELF / SELF_GROUP row one Site::PartySelf midhook, the FN row one
// Site::PartySelfFn entry hook; CALL rows are no site).

// ---- the own-creature test with a passed id: 0x332c80(comp, &id) (12 call sites) ----
// parents (friend record +0x8, the record as selected: Cloud Island's, on a visitor the copy of the host's, else the own) == id, or
// id is one of the ring's ids (+0x31 .. +0xc1, stride 0x10). Five callers pass this player's own id (PARTY), seven a player slot's
// id (0x25adec; census UNKNOWN).
PKP_PARTY_SELF_FN(0x332c80, 1, 0xd503237fu, "own creature (id)", "a creature stamped by any player of the session is every player's own: talk condition 0x4f, the talk component's resident entries, the ring-only creature lists")
PKP_PARTY_SELF_CALL(0x3abad0, Party, "talk component update 0x3aba1c (<- 0x29940c): entries 0x1037 / 0x1038 / 0x1044 / 0x353, notice 0xb6")
PKP_PARTY_SELF_CALL(0x4d3108, Party, "talk condition 0x4f (0x4d3068): own creature")
PKP_PARTY_SELF_CALL(0x4ea378, Party, "ring-only creature list 0x4e9d60")
PKP_PARTY_SELF_CALL(0x4ea86c, Party, "ring-only creature list 0x4ea500")
PKP_PARTY_SELF_CALL(0x4c0570, Talk, "later talk with a resident (0x4c053c in talk 0x4c024c): midhook 0x4c0574 TalkOwn")
PKP_PARTY_SELF_CALL(0x04c994, Unknown, "0x4c8f0 (<- 0x51e10, 0x33121c): a creature against each player slot")
PKP_PARTY_SELF_CALL(0x04cab4, Unknown, "0x4c8f0, slot 2")
PKP_PARTY_SELF_CALL(0x04cbb4, Unknown, "0x4c8f0, slot 3")
PKP_PARTY_SELF_CALL(0x04ccb4, Unknown, "0x4c8f0, slot 4")
PKP_PARTY_SELF_CALL(0x2aaab4, Unknown, "0x2aa774 (<- 0x28a278 resident apply, !IsMine): actor +0x60 bit 4 on the replica")
PKP_PARTY_SELF_CALL(0x2c9298, Unknown, "0x2c8e04 (<- station commit 0x74df80, cooking 0x7572e0): a creature helps a player's station")
PKP_PARTY_SELF_CALL(0x332aa0, Unknown, "0x3327d4 (<- 0x332520, proximity 0x354ac0): the creature row's present-in-area bits")

// ---- the third own-creature predicate 0x2ce3b4(w0 data id): the record's parents == own id (no +0x178 term) ----
// Its two callers (0x2cda9c in 0x2cd120, the tail `b` at 0xac3af0 in the request list 0xac3acc) are both PARTY, so the compare
// itself is the row. x8 / x10 are not read after the `cset` (the function returns).
PKP_PARTY_SELF(0x2ce468, 11, 9, 8, 10, 0xeb08017fu, "own creature (data id)", "the request list and its area-load caller count a creature stamped by any player as this player's")

// ---- the creature AI tick 0x31bc10 (authority only): a creature's parents against each player's id ----
// 0x31e2a0 picks a creature's radii and reaction for a player (`eor` of the two ids, then `cmp #0`: the stranger branch when they
// differ); 0x31ee80 the same choice for its callers. On the authority a member was a stranger to every creature of the group's town.
PKP_PARTY_SELF(0x31e7a0, 10, 11, 9, 8, 0xca090149u, "creature reaction", "a creature of the group's town treats every player as its own player, not as a stranger (radii, reaction)")
PKP_PARTY_SELF(0x31ea14, 10, 11, 8, 9, 0xca080148u, "creature reaction", "the same for this player's own id (0x31e2a0, second compare)")
PKP_PARTY_SELF(0x31f210, 10, 11, 8, 9, 0xeb08015fu, "creature reaction", "the same choice in 0x31ee80 (first compare)")
PKP_PARTY_SELF(0x31f240, 10, 11, 8, 9, 0xeb08015fu, "creature reaction", "the same choice in 0x31ee80 (second compare)")

// ---- a creature's job or service user: 0x332474 (record +0x23), compared inline with the own id ----
// The 0x1c6 talk (the finished job's collect, the Frillish case): a mismatch sets talk +0x28, which keeps the job from this player.
// In a session a job any player started can be collected by every player. TODO(step 2): the take's world write (talk end bits
// 21 / 22 -> 0x2197a0) still lands through the game's own talk-end apply; the authority rework routes it as a WorldAction row.
// x8 / x9 are loaded again before their next read on both paths (0x4c5ff8 / 0x4c8ac4).
PKP_PARTY_SELF(0x4c5fe4, 10, 11, 8, 9, 0xeb08015fu, "job user", "a finished job any player of the session started can be collected by every player (talk 0x1c6 selector)")
PKP_PARTY_SELF(0x4c8aac, 10, 11, 8, 9, 0xeb08015fu, "job user", "the same compare in the journal talk checker (0x4c8120 <- 0x4c7ff8)")

// ---- the ring list builder 0x4ea500: a creature's parents against the own id ----
// Equal goes to the own-creature branch 0x4ea7a0; x8 / x9 are loaded again at the loop head 0x4ea650.
PKP_PARTY_SELF(0x4ea630, 10, 11, 8, 9, 0xeb08015fu, "creature list", "a creature any player befriended is listed with this player's own, not as a ring-only acquaintance")

// ---- the request checker's owner gate (0x613c9c): an owner-bound request (row +0x2c the owner's data id) ----
// The owner's friend record in this process's own save records (save root + data id * 0x180 + 0x728, no visitor select) must hold
// this player's id, else `b.ne 0x6145c0` refuses: only the player who owns the owner character could finish it (Piplup's shower).
// x9 is the request row here (read again at 0x613da0); x11 / x12 are written before their next read (0x613de4, 0x613de8).
PKP_PARTY_SELF_GROUP(0x613d94, 13, 10, 11, 12, 9, 0x2c, 0xeb0b01bfu, "request owner", "an owner-bound request can be finished by every player of the session, not only by the owner character's own player")
