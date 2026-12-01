// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: the closed caller tables of the two party predicates (pkp_coop_party_answers.cpp, pkp_coop_party_table.inc rows
// PKP_PARTY_PRED 0x284ef4 and PKP_PARTY_NEAR 0x1106f0). Every call site of both functions in the game (2.0.1a) is listed here with the
// answer it gets; a call from a return address that is in neither table is one `refuse` line (party.caller) and the default answer.
// REA xrefs of 2026-11-30 and the lifted code agree on the address sets (RE-Q5-Q6-Q26.md section 5): 0x1106f0 has 3 call sites, 0x284ef4
// has 47 (43 `bl`, 4 `b` tails). Checked against the image the first time a session is open (a row whose instruction is not the call it
// names is logged and left as it is).
//
// The rule that sorts a site (so a later one is classified without new RE):
//   Party  a read, a display, a talk offer or a condition: a member reads the group's town as its own, as the host does
//   Own    answering "yes" on a member would run a step a second time that the authority applies for the member, would start a local
//          event, or would dereference an actor that may not be loaded: the game's own answer stays
//   NR     not reached on a member in a session (an online or visitor test returns first, or the code runs offline or on the
//          authority only): the default answer, nothing to refuse
// For 0x1106f0 only the authority answers (a contents trigger); Party = the party's answer, Own = this player's.
//
//   PKP_NEAR_CALL(site, class, what)             a `bl 0x1106f0` at main+site (the hook sees x30 = site + 4)
//   PKP_OWNS_CALL(site, class, what)             a `bl 0x284ef4` at main+site
//   PKP_OWNS_VIA(from, class, what)              the return address `from` of a call to a function that tail-calls 0x284ef4 (its `b`
//                                                leaves x30 as its own caller's); the instruction before `from` is a bl / blr
//   PKP_OWNS_TAIL(site)                          a `b 0x284ef4` at main+site (a tail call: checked, never a key)

// ---- 0x1106f0(data id, radius): a creature is within a radius of the player ----
PKP_NEAR_CALL(0x1257dc, Party, "contents condition 0xc80 (0x1257cc): a creature of data id within r of the player")
PKP_NEAR_CALL(0x129f54, Party, "contents condition 0xc81 (0x129e90), after its busy gate")
PKP_NEAR_CALL(0x110488, Own, "story-line step tip 0x110448: a hint about this player's own place and bag")

// ---- 0x284ef4(comp): this process's player befriended the creature (47 sites) ----
// Party
PKP_OWNS_CALL(0x4dbaf8, Party, "talk option 'Wanna move in here?' (0x4db9f4, slot 9)")
PKP_OWNS_CALL(0x4be050, Party, "option 'Come hang out with me next time!' and its notice (0x4bdde8)")
PKP_OWNS_CALL(0x4a1b3c, Party, "Star Piece reply (script callback 119, 0x4a1814), idempotent with midhook 0x4a1adc")
PKP_OWNS_CALL(0x4d35c0, Party, "talk 0x1b3 offer (cond 0x52, 0x4d3368), idempotent with midhook 0x4d35f8")
PKP_OWNS_VIA(0x4cc2c0, Party, "cond 0x26 'own creature' (0x4d0624, tails 0x4d0698 / 0x4d06b4) from the talk dispatcher 0x4cc1a8")
PKP_OWNS_VIA(0x4cc338, Party, "cond 0x26 from the talk dispatcher 0x4cc1a8")
PKP_OWNS_VIA(0x4cd630, Party, "cond 0x26 from the talk dispatcher 0x4cd518")
PKP_OWNS_VIA(0x4cd6a8, Party, "cond 0x26 from the talk dispatcher 0x4cd518")
PKP_OWNS_VIA(0x4cd6f8, Party, "cond 0x26 from the talk dispatcher 0x4cd518")
PKP_OWNS_TAIL(0x4d0698)
PKP_OWNS_TAIL(0x4d06b4)
PKP_OWNS_CALL(0x4d072c, Party, "cond 0x27 'not its parent' (0x4d06b8)")
PKP_OWNS_CALL(0x4cead0, Party, "cond 0x7: another own resident is present (0x4cea40)")
PKP_OWNS_CALL(0x4ceb54, Party, "cond 0x7 (0x4cea40)")
PKP_OWNS_CALL(0x4d2a60, Party, "cond 0x46: own resident count >= 4 (0x4d2980)")
PKP_OWNS_CALL(0x4d2a70, Party, "cond 0x46 (0x4d2980)")
PKP_OWNS_CALL(0x4d2ba0, Party, "cond 0x47: own resident count >= 0x13 (0x4d2ac0)")
PKP_OWNS_CALL(0x4d2bb0, Party, "cond 0x47 (0x4d2ac0)")
PKP_OWNS_CALL(0x4d8084, Party, "script condition 49 (0x4d801c)")
PKP_OWNS_CALL(0x4d809c, Party, "script condition 49 (0x4d801c)")
PKP_OWNS_CALL(0x4d80c8, Party, "script condition 49 (0x4d801c)")
PKP_OWNS_CALL(0x4d8148, Party, "script condition 50 (0x4d80e0)")
PKP_OWNS_CALL(0x4d8160, Party, "script condition 50 (0x4d80e0)")
PKP_OWNS_CALL(0x4d818c, Party, "script condition 50 (0x4d80e0)")
PKP_OWNS_CALL(0x31fb18, Party, "friendship points getter (0x31fb00)")
PKP_OWNS_CALL(0x31fb84, Party, "friendship points getter (0x31fb00)")
PKP_OWNS_CALL(0x3b7f00, Party, "friendship meter getter (0x3b7ee8)")
PKP_OWNS_CALL(0x3b7f6c, Party, "friendship meter getter (0x3b7ee8)")
PKP_OWNS_CALL(0x4ab2e0, Party, "'creature seen' counter (script callback 175, 0x4ab268): switches the co-op midhook 0x4ab358 on")
PKP_OWNS_CALL(0x4ab2f8, Party, "'creature seen' counter (0x4ab268)")
PKP_OWNS_CALL(0x4ab31c, Party, "'creature seen' counter (0x4ab268)")
PKP_OWNS_CALL(0x3bd1d8, Party, "UI twin of the 'creature seen' callback (0x3bd1bc)")
PKP_OWNS_CALL(0x3bd04c, Party, "creature availability for a UI list (0x3bcf9c)")
PKP_OWNS_CALL(0x3af410, Party, "'has something to say' balloon (0x3af3ec)")
PKP_OWNS_CALL(0x39ff10, Party, "HUD of the current target (0x39fd20)")
PKP_OWNS_CALL(0x4ea2f8, Party, "builds the ring-only list (0x4e9d60)")
// Own
PKP_OWNS_CALL(0x23f2c4, Own, "per-frame actor scan 0x23f000: queues events on the local runner")
PKP_OWNS_CALL(0x3b8ee4, Own, "talk-end step 0x3b88b4 (second site): the authority applies it from the talk-end record")
PKP_OWNS_CALL(0x3b94fc, Own, "talk-end step 0x3b91c0: the authority applies it from the talk-end record")
PKP_OWNS_CALL(0x3bb740, Own, "friendship store 0x3bb660: loads through an actor that may not be loaded")
PKP_OWNS_CALL(0x3bc114, Own, "meter store 0x3bc034: returns on a visitor, no effect either way")
// NR
PKP_OWNS_CALL(0x29b280, NR, "general request cool-time tick (0x29b1cc): an online visitor returns first")
PKP_OWNS_CALL(0x29b298, NR, "general request cool-time tick (0x29b1cc)")
PKP_OWNS_CALL(0x29b2f4, NR, "general request cool-time tick (0x29b1cc)")
PKP_OWNS_CALL(0x2a1210, NR, "follower scan of the player update (0x2a0b40): a member takes the visitor branch first")
PKP_OWNS_CALL(0x3afae4, NR, "own test for data ids 0xd7 / 0xce (0x3af938): online returns first")
PKP_OWNS_CALL(0x3b8b98, NR, "talk-end step 0x3b88b4 (first site): an online non-host skips")
PKP_OWNS_VIA(0x1c0304, NR, "wrapper 0x23fb4c (tails 0x23fbc4 / 0x23fbe0) from the population driver 0x1bfec0: a member skips it")
PKP_OWNS_VIA(0x29dd04, NR, "wrapper 0x23fb4c from the interaction availability 0x29d910 (split-screen player 2 only)")
PKP_OWNS_TAIL(0x23fbc4)
PKP_OWNS_TAIL(0x23fbe0)
PKP_OWNS_CALL(0x6259a0, NR, "daily request fill (0x625668): offline or on the authority only")
PKP_OWNS_CALL(0x627448, NR, "daily request fill (0x6272e0)")
PKP_OWNS_CALL(0x627464, NR, "daily request fill (0x6272e0)")
