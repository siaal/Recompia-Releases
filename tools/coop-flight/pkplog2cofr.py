"""pkp.log -> .cofr: lets logs from before the flight recorder (and logs without a flight file) go through `flight.py diverge`.

    python pkplog2cofr.py pkp.log -o host.cofr [--date YYYY-MM-DD] [--node N] [--role host|member]

What it reads (the journal's lines, runtime/games/pkp/core/pkp_journal.cpp and pkp_coop_wirelog.cpp; every line is
`[ elapsed L tTID thread] tag: body`, a j.sync body is `n<node> <host|member> <what> | in: .. | out: .. | note`):
  j.sync send / recv / drop   -> NetOut / NetIn. The log shows the first 48 payload bytes, so a record holds the u32 message type
                                 and those bytes (flagged cut when the payload was longer); the private types (names, purchases,
                                 save bytes) show their size only. A send to every member becomes one NetOut per member node
                                 seen in this log. Payloads equal to the last one of their type and peer are not in the log
                                 ("N equal sends before"), so such repeats are missing here.
  j.sync digest (per domain)  -> the log writes a domain's hash only when it changes, so the hashes are sampled: at every
                                 --interval seconds of wall time, a domain whose hash was already unchanged for --settle seconds
                                 becomes a Digest record (category = the domain id, seq = the sample number). Two logs compare
                                 on the same samples. A hash still changing near a sample is left out (a change on its way).
  j.sync ... MISMATCH         -> a desync Marker with the line's text.
  pkp: Co-op trace: clock     -> the wall clock (UTC, second resolution) at that log time, to put the file on the wall clock;
                                 the median over all clock lines. The line has no date: --date gives it (default: the day that
                                 puts the last clock line just before the log file's modification time).
Names of message types and domains come from schemas/recompia.json (--schema to use another).
"""
import argparse
import datetime
import json
import os
import re
import statistics
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cofr as C  # noqa: E402
import schema as S  # noqa: E402

DEFAULT_SCHEMA = os.path.join(os.path.dirname(os.path.abspath(__file__)), "schemas", "recompia.json")
DEFAULT_INTERVAL = 30
DEFAULT_SETTLE = 10
ALL_PEERS = 0xFF

LINE_RE = re.compile(r"^\[\s*(?P<t>\d+\.\d+) (?P<lv>\w) t\d+ [^\]]*\] (?P<tag>[^:]+): (?P<msg>.*)$")
WHO_RE = re.compile(r"^(?:n(?P<node>\d+) (?P<role>host|member)|solo|host|member) (?P<body>.*)$")
CLOCK_RE = re.compile(r"^Co-op trace: clock (\d\d):(\d\d):(\d\d) UTC, node (\d+) \((.*)\)$")
PAYLOAD_RE = re.compile(r"^(\d+) bytes((?: [0-9a-f]{2})*)(?: \+(\d+))?$")
SEND_NOTE_RE = re.compile(r"^(\w+|\?) to (?:n(\d+)|every member)")
RECV_NOTE_RE = re.compile(r"^(\w+|\?) from n(\d+) origin n(\d+)")
DROP_NOTE_RE = re.compile(r"^(\w+|\?) from n(\d+)")
QUEUED_RE = re.compile(r"^queued for (\d+)")
DIGEST_OUT_RE = re.compile(r"^(\d+) set, hash ([0-9a-f]{8})$")


def parts_of(body):
    """The sections of a journal line: (what, {"in": .., "out": .., "expect": ..}, verdict, note)."""
    sections = body.split(" | ")
    what = sections[0]
    fields = {}
    verdict = ""
    notes = []
    for s in sections[1:]:
        key = s.split(": ", 1)[0]
        if key in ("in", "out", "expect") and ": " in s:
            fields[key] = s.split(": ", 1)[1]
        elif s.startswith("REFUSED") or s in ("ok", "MISMATCH"):
            verdict = s
        else:
            notes.append(s)
    return what, fields, verdict, " | ".join(notes)


def payload_of(text):
    """(shown bytes, payload length, cut) of a wirelog payload text, or None."""
    m = PAYLOAD_RE.match(text or "")
    if not m:
        return None
    shown = bytes.fromhex(m.group(2).replace(" ", ""))
    n = int(m.group(1))
    return shown, n, len(shown) < n


class Log:
    def __init__(self):
        self.sends = []      # (elapsed, type name, peer or None for every member, count, shown, n, cut)
        self.recvs = []      # (elapsed, type name, from node, shown, n, cut)
        self.drops = []      # (elapsed, text)
        self.digests = {}    # domain name -> [(elapsed, count, hash)]
        self.mismatches = []  # (elapsed, text)
        self.clocks = []     # (elapsed, seconds of day)
        self.who = {}        # (node, role) -> lines
        self.clock_who = None
        self.last = 0.0
        self.skipped = 0


def parse(lines):
    log = Log()
    for raw in lines:
        m = LINE_RE.match(raw.rstrip("\r\n"))
        if not m:
            continue
        t = float(m.group("t"))
        log.last = max(log.last, t)
        tag, msg = m.group("tag"), m.group("msg")
        if tag == "pkp":
            c = CLOCK_RE.match(msg)
            if c:
                log.clocks.append((t, int(c.group(1)) * 3600 + int(c.group(2)) * 60 + int(c.group(3))))
                log.clock_who = (int(c.group(4)), "host" if "authority" in c.group(5) else "member")
            continue
        if tag != "j.sync":
            continue
        w = WHO_RE.match(msg)
        if not w:
            continue
        if w.group("node") is not None:
            key = (int(w.group("node")), w.group("role"))
            log.who[key] = log.who.get(key, 0) + 1
        what, fields, verdict, note = parts_of(w.group("body"))
        if what == "send":
            pl = payload_of(fields.get("in"))
            s = SEND_NOTE_RE.match(note)
            if not pl or not s or not fields.get("out", "").startswith("queued"):
                log.skipped += 1
                continue
            q = QUEUED_RE.match(fields["out"])
            peer = int(s.group(2)) if s.group(2) is not None else None
            log.sends.append((t, s.group(1), peer, int(q.group(1)) if q else 1, pl[0], pl[1], pl[2]))
        elif what == "recv":
            pl = payload_of(fields.get("in"))
            r = RECV_NOTE_RE.match(note)
            if not pl or not r:
                log.skipped += 1
                continue
            log.recvs.append((t, r.group(1), int(r.group(2)), pl[0], pl[1], pl[2]))
        elif what == "drop":
            pl = payload_of(fields.get("in"))
            d = DROP_NOTE_RE.match(note)
            if pl and d:
                log.recvs.append((t, d.group(1), int(d.group(2)), pl[0], pl[1], pl[2]))
            log.drops.append((t, "dropped %s: %s" % (note, verdict)))
        elif what == "digest":
            o = DIGEST_OUT_RE.match(fields.get("out", ""))
            if o and note.endswith(" here") and not verdict:
                log.digests.setdefault(note[:-5], []).append((t, int(o.group(1)), int(o.group(2), 16)))
            elif verdict == "MISMATCH":
                log.mismatches.append((t, "digest MISMATCH %s: in %s; out %s" % (note, fields.get("in", "?"), fields.get("out", "?"))))
    return log


def wall_start_ms(log, day_ms, mtime_ms):
    """Unix ms of the log's time zero, and how it was found."""
    if log.clocks:
        d0 = log.clocks[0][1] - log.clocks[0][0]
        offsets = []
        for el, sod in log.clocks:
            d = sod - el
            d += round((d0 - d) / 86400.0) * 86400
            offsets.append(d)
        start_sod = statistics.median(offsets)
        if day_ms is None:
            day_ms = 0
            if mtime_ms is not None:
                day_ms = int(mtime_ms // 86400000) * 86400000
                last_wall = day_ms + (start_sod + log.clocks[-1][0]) * 1000
                while last_wall > mtime_ms + 3600000:
                    day_ms -= 86400000
                    last_wall -= 86400000
        return int(day_ms + start_sod * 1000), "%d clock lines" % len(log.clocks)
    if mtime_ms is not None:
        return int(mtime_ms - log.last * 1000), "file modification time (no clock lines)"
    return 0, "none (no clock lines, no file time)"


def sample_digests(log, domain_ids, start_s, interval, settle):
    """[(boundary number, elapsed seconds of it, domain id, count, hash)] of the settled domain hashes at wall-clock boundaries."""
    events = {}
    for name, rows in log.digests.items():
        if name in domain_ids:
            events[domain_ids[name]] = rows
    if not events:
        return []
    first = min(rows[0][0] for rows in events.values()) + start_s
    k_lo = int(-(-first // interval))
    k_hi = int((log.last + start_s) // interval)
    out = []
    for dom, rows in sorted(events.items()):
        i = 0
        for k in range(k_lo, k_hi + 1):
            b = k * interval - start_s
            while i + 1 < len(rows) and rows[i + 1][0] <= b:
                i += 1
            if rows[i][0] > b or b - rows[i][0] < settle:
                continue
            out.append((k, b, dom, rows[i][1], rows[i][2]))
    return out


def convert(lines, schema, node=None, role=None, day_ms=None, mtime_ms=None, interval=DEFAULT_INTERVAL, settle=DEFAULT_SETTLE, label=None):
    """(.cofr bytes, stats dict) of a pkp.log given as lines."""
    log = parse(lines)
    ident = max(log.who, key=log.who.get) if log.who else log.clock_who
    if node is None:
        if ident is None:
            raise ValueError("no node found in the log (no j.sync line of a session, no clock line); give --node")
        node = ident[0]
    if role is None:
        role = ident[1] if ident else "member"
    ids = {name: n for n, name in schema.message_types.items()}
    domain_ids = {name: n for n, name in schema.digest_categories.items() if not name.startswith(("digest.", "store.")) and name != "fields"}
    start_ms, how = wall_start_ms(log, day_ms, mtime_ms)
    start_s = start_ms / 1000.0

    peers = sorted({p for _, _, p, *_ in log.sends if p is not None and p != node} | {f for _, _, f, *_ in log.recvs if f != node})
    recs = []

    def net(kind, t, peer, name, shown, n, cut):
        mt = ids.get(name, 0)
        raw = struct.pack("<I", mt) + shown
        recs.append({"type": kind, "mono_us": int(round(t * 1e6)), "frame": 0, "peer": peer, "channel": 0 if kind == C.T_NET_OUT else 0xFF,
                     "mux": raw[0], "msg_type": mt, "decode": C.DECODED if mt else C.NOT_DECODED, "raw": raw, "raw_len": 4 + n,
                     "truncated": cut})

    stats = {"net_out": 0, "net_in": 0, "digests": 0, "markers": 0, "skipped_lines": log.skipped, "clock": how, "node": node, "role": role}
    for t, name, peer, count, shown, n, cut in log.sends:
        if peer is not None:
            targets = [peer]
        elif count == len(peers):
            targets = peers
        else:
            targets = [ALL_PEERS] if count else []
        for p in targets:
            net(C.T_NET_OUT, t, p, name, shown, n, cut)
            stats["net_out"] += 1
    for t, name, frm, shown, n, cut in log.recvs:
        net(C.T_NET_IN, t, frm, name, shown, n, cut)
        stats["net_in"] += 1
    for k, b, dom, count, h in sample_digests(log, domain_ids, start_s, interval, settle):
        recs.append({"type": C.T_DIGEST, "mono_us": int(round(b * 1e6)), "frame": 0, "category": dom, "epoch": 0, "seq": k, "hash": h,
                     "item_count": count, "shards": [], "keys": {}})
        stats["digests"] += 1
    for t, text in log.mismatches:
        recs.append({"type": C.T_MARKER, "mono_us": int(round(t * 1e6)), "frame": 0, "kind": C.MARKER_DESYNC, "text": text})
        stats["markers"] += 1
    for t, text in log.drops:
        recs.append({"type": C.T_MARKER, "mono_us": int(round(t * 1e6)), "frame": 0, "kind": 0, "text": text})
        stats["markers"] += 1
    recs.sort(key=lambda r: r["mono_us"])
    head = [{"type": C.T_META, "mono_us": 0, "frame": 0,
             "meta": {"label": label or "n%d %s" % (node, role), "source": "pkplog2cofr", "wall_clock": how}},
            {"type": C.T_SCHEMA, "mono_us": 0, "frame": 0, "json": json.dumps(schema.to_dict())}]
    header = {"slot": node, "role": 0 if role == "host" else 1, "reason": 0, "wall_unix_ms": start_ms, "dump_t_us": int(round(log.last * 1e6))}
    return C.dumps(header, head + recs, schema), stats


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("log")
    ap.add_argument("-o", required=True)
    ap.add_argument("--date", help="UTC date of the log's clock lines, YYYY-MM-DD (default: from the file's modification time)")
    ap.add_argument("--node", type=int, help="this process's node (default: the one in its j.sync lines)")
    ap.add_argument("--role", choices=("host", "member"))
    ap.add_argument("--interval", type=float, default=DEFAULT_INTERVAL, help="seconds between digest samples")
    ap.add_argument("--settle", type=float, default=DEFAULT_SETTLE, help="seconds a domain hash must stand before it is sampled")
    ap.add_argument("--label", help="the machine's name in reports (default: n<node> <role>)")
    ap.add_argument("--schema", default=DEFAULT_SCHEMA)
    a = ap.parse_args(argv)
    try:
        schema = S.load(a.schema)
        day_ms = None
        if a.date:
            day_ms = int(datetime.datetime.strptime(a.date, "%Y-%m-%d").replace(tzinfo=datetime.timezone.utc).timestamp() * 1000)
        with open(a.log, encoding="utf-8", errors="replace") as f:
            lines = f.readlines()
        data, stats = convert(lines, schema, a.node, a.role, day_ms, os.path.getmtime(a.log) * 1000, a.interval, a.settle, a.label)
    except (OSError, ValueError, S.SchemaError) as ex:
        print("pkplog2cofr: %s" % ex, file=sys.stderr)
        return 2
    with open(a.o, "wb") as f:
        f.write(data)
    print("wrote %s: node %d (%s), %d sent, %d received, %d digest samples, %d markers; %d send/recv lines skipped; wall clock from %s" % (
        a.o, stats["node"], stats["role"], stats["net_out"], stats["net_in"], stats["digests"], stats["markers"], stats["skipped_lines"],
        stats["clock"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
