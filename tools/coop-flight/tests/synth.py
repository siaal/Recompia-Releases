"""Synthetic pkp.log text for the tests: the real line shapes (pkp_journal.cpp, pkp_coop_wirelog.cpp, pkp_coop_trace.cpp,
pkp_coop_digest.cpp), invented content. No names, no addresses."""

DOMAINS = ["quests", "abilities", "dex", "habitats", "recipes", "unlocks", "scenes", "area levels", "gates", "trainer level",
           "open areas", "story flags", "homes", "tutorials", "areas"]
DAY_START_SOD = 12 * 3600   # a multiple of the default sample interval


def hexb(b):
    return " ".join("%02x" % x for x in b)


class Synth:
    """One process's log. `shift` is how many seconds after the other process this one started (its elapsed = wall - shift)."""

    def __init__(self, node, role, shift=0.0):
        self.node, self.role, self.shift = node, role, shift
        self.rows = []

    def _t(self, wall):
        return wall - self.shift

    def raw(self, wall, tag, msg, level="I"):
        self.rows.append((self._t(wall), "[%10.6f %s t100 guest-1] %s: %s" % (self._t(wall), level, tag, msg)))

    def sync(self, wall, body, level="I"):
        self.raw(wall, "j.sync", "n%d %s %s" % (self.node, self.role, body), level)

    def clock(self, wall):
        sod = DAY_START_SOD + int(wall)
        self.raw(wall, "pkp", "Co-op trace: clock %02d:%02d:%02d UTC, node %d (%s)" % (
            sod // 3600, sod // 60 % 60, sod % 60, self.node, "the authority" if self.role == "host" else "a member"))

    def send(self, wall, type_name, payload, to=None, count=1, private=False):
        text = "%d bytes" % len(payload) + ("" if private else " " + hexb(payload[:48]) + (" +%d" % (len(payload) - 48) if len(payload) > 48 else ""))
        if to is None:
            self.sync(wall, "send | in: %s | out: queued for %d | %s to every member" % (text, count, type_name))
        else:
            self.sync(wall, "send | in: %s | out: queued | %s to n%d" % (text, type_name, to))

    def recv(self, wall, type_name, payload, frm, origin=None, outcome="applied here"):
        text = "%d bytes %s" % (len(payload), hexb(payload[:48]))
        self.sync(wall, "recv | in: %s | out: %s | %s from n%d origin n%d" % (text, outcome, type_name, frm, frm if origin is None else origin))

    def drop(self, wall, type_name, size, frm, why):
        self.sync(wall, "drop | in: %d bytes | REFUSED: %s | %s from n%d" % (size, why, type_name, frm), "W")

    def digest(self, wall, domain, count, h):
        self.sync(wall, "digest | out: %d set, hash %08x | %s here" % (count, h, domain))

    def mismatch(self, wall, domain, host_hash, here_hash):
        self.sync(wall, "digest | in: host 5 set, hash %08x | out: here 4 set, hash %08x | expect: the host's | MISMATCH | %s; 2 digests in a row" % (
            host_hash, here_hash, domain), "W")

    def lines(self):
        return [r[1] for r in sorted(self.rows, key=lambda r: r[0])]

    def text(self):
        return "\n".join(self.lines()) + "\n"


def session(dex_diverges=False, mismatch_line=False):
    """(host log, member log) of one session of 200 s. The member started 7 s later. With dex_diverges the host's dex hash
    changes at 100 s and the member never gets it. Quests change on both at about 115 s (a change on its way at a sample)."""
    host, member = Synth(0, "host"), Synth(1, "member", shift=7.0)
    host.raw(0.5, "runtime", "nxrt starting")
    for s, w in ((host, 10), (host, 70), (member, 10), (member, 70)):
        s.clock(w)
    for i, d in enumerate(DOMAINS):
        host.digest(5.0 + i * 0.001, d, 10 + i, 0x1000 + i)
        member.digest(8.0 + i * 0.001, d, 10 + i, 0x1000 + i)
    host.send(20.0, "StoryStates", bytes([0x22, 0, 1, 2, 3]), to=1)
    member.recv(20.05, "StoryStates", bytes([0x22, 0, 1, 2, 3]), frm=0)
    host.send(30.0, "AreaMusic", bytes([0x22, 0, 5, 0, 1]), count=1)
    member.recv(30.04, "AreaMusic", bytes([0x22, 0, 5, 0, 1]), frm=0)
    member.send(40.0, "DexKnown", bytes([0x22, 0, 9, 8, 7, 6]) + bytes(60), to=0)
    host.recv(40.06, "DexKnown", bytes([0x22, 0, 9, 8, 7, 6]) + bytes(60), frm=1)
    member.send(41.0, "MemberName", bytes(12), to=0, private=True)
    host.drop(41.07, "MemberName", 12, frm=1, why="not this build")
    host.recv(50.0, "Intent", bytes([0x22, 0, 77]), frm=0, outcome="this player's own (applied already), passing on")
    host.send(50.0, "Intent", bytes([0x22, 0, 77]), to=0)
    host.digest(115.0, "quests", 11, 0x2000)
    member.digest(118.0, "quests", 11, 0x2000)
    if dex_diverges:
        host.digest(100.0, "dex", 13, 0x3333)
        if mismatch_line:
            member.mismatch(130.0, "dex", 0x3333, 0x1002)
    host.raw(200.0, "runtime", "still here")
    member.raw(200.0, "runtime", "still here")
    return host, member
