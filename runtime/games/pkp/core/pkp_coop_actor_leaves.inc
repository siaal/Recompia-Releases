// SPDX-License-Identifier: GPL-3.0-or-later
// Game layer: seamless co-op's actor, the leaf table (included by pkp_coop_actor_ledger.cpp only). RE: modding-docs
// coop-v2/robustness/RE-Q1-Q25.md Q1 (all 101 leaf kinds of the contents evaluator 0x12483c: these 17 in, 84 out with the reason).
// One row per condition leaf kind that names an id of shared state the authority writes for a member:
//   {kind, size (the evaluator's pointer advance), domain, id offset, id width (2 / 4 bytes; 0: no id, key 0), id mask, id min,
//    id max, key, wild}
// key: Id (the id), Entry (the polled record's own content entry), EntryId (that entry << 32 | the id). wild: an id outside
// min..max matches the newest credit of the domain (0x87a: "any follower").
// Credited today (actor::credit callers): Request (requests), StoryFlag (story flags), Skill and Item (unlocks), Purchase
// (purchases), Record and Content (actor::on_record_run). Resident, Follower and Counter have no writer yet (RE-Q1-Q25 Q1 item 3:
// the friendship apply keys by chara, not data id; the escort adopt is slice R4's; the counter's writer is open, O5): their rows
// match nothing until one credits them.
{0x9c4, 16, Domain::Request, 8, 4, 0xff, 1, 200, Key::Id, false},
{0x32, 16, Domain::StoryFlag, 8, 4, 0xff, 1, 20, Key::Id, false},
{0x898, 12, Domain::Skill, 8, 4, 0xff, 1, 0x3b, Key::Id, false},
{0x8ac, 20, Domain::Skill, 8, 4, 0xffffffff, 1, 0x3b, Key::Id, false},
{0x7e9, 12, Domain::Item, 8, 2, 0xffff, 1, 0x11f6, Key::Id, false},
{0x9d3, 12, Domain::Purchase, 8, 2, 0xffff, 1, 0x7ff, Key::Id, false},
{0x884, 20, Domain::Resident, 8, 4, 0xffff, 1, 0x3ff, Key::Id, false},
{0x870, 12, Domain::Resident, 8, 4, 0xffff, 1, 0x3ff, Key::Id, false},
{0xa1e, 16, Domain::Resident, 8, 2, 0xffff, 1, 0x3ff, Key::Id, false},
{0x8ed, 12, Domain::Resident, 8, 4, 0xffff, 1, 0x3ff, Key::Id, false},
{0x87a, 12, Domain::Follower, 8, 4, 0xffff, 1, 0x3ff, Key::Id, true},
{0x1, 12, Domain::Record, 8, 4, 0x7fffffff, 0, 0x7fffffff, Key::EntryId, false},
{0xa, 16, Domain::Content, 8, 4, 0xffffffff, 0, 0xffffffff, Key::Entry, false},
{0x1e, 20, Domain::Content, 8, 4, 0xffffffff, 0, 0xffffffff, Key::Entry, false},
{0x14, 24, Domain::Content, 8, 4, 0xffffffff, 0, 0xffffffff, Key::Entry, false},
{0x1f, 20, Domain::Content, 8, 4, 0xffffffff, 0, 0xffffffff, Key::Entry, false},
{0xaf0, 16, Domain::Counter, 0, 0, 0, 0, 0, Key::Id, false},
