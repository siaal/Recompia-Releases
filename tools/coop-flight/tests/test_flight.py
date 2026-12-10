"""python -m unittest, from tools/coop-flight. Converts synthetic pkp.log text and runs the analyzer on it."""
import io
import json
import os
import re
import tempfile
import unittest
from contextlib import redirect_stdout

import analyze
import cofr
import flight
import pkplog2cofr
import schema as S
import shrink

from . import synth

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.dirname(HERE)
SCHEMA_PATH = os.path.join(TOOL, "schemas", "recompia.json")
REPO = os.path.dirname(os.path.dirname(TOOL))
DAY_MS = 1_800_000_000_000 // 86400000 * 86400000
JAN15 = 1_799_971_200 + synth.DAY_START_SOD   # 2027-01-15 00:00 UTC plus the session start
SAMPLE0 = (DAY_MS // 1000 + synth.DAY_START_SOD) // 30   # sample number of the session's first boundary (wall time 0 of the host)


def convert(text, **kw):
    return pkplog2cofr.convert(text.splitlines(True), S.load(SCHEMA_PATH), day_ms=DAY_MS, **kw)


def load_pair(dex_diverges=False, mismatch_line=False):
    host, member = synth.session(dex_diverges, mismatch_line)
    h, hs = convert(host.text())
    m, ms = convert(member.text())
    return [cofr.loads(h, "host"), cofr.loads(m, "member")], hs, ms


class SchemaFile(unittest.TestCase):
    def setUp(self):
        self.s = S.load(SCHEMA_PATH)

    def test_categories(self):
        c = self.s.digest_categories
        self.assertEqual(sorted(c), list(range(1, 80)))
        self.assertEqual(c[1], "quests")
        self.assertEqual(c[15], "areas")
        self.assertEqual(c[16], "digest.16")
        self.assertEqual(c[64], "fields")
        self.assertEqual(c[65], "store.65")
        self.assertEqual(c[79], "store.79")

    def test_custom_records(self):
        r = self.s.custom_records
        self.assertEqual({k: v["name"] for k, v in r.items()},
                         {32: "LocalWrite", 33: "RecordWrite", 34: "Intent", 35: "Claim", 36: "Repair", 37: "HookFire"})
        self.assertEqual([f["type"] for f in r[32]["fields"]], ["u8", "u64", "u32", "u32", "u32"])
        self.assertEqual([f["type"] for f in r[33]["fields"]], ["u8", "u64", "u32", "u32", "u32", "u16", "u16"])
        self.assertIn("seq", [f["name"] for f in r[34]["fields"]])   # a field called seq ties an Intent to its txn in the causal chain

    def test_custom_records_round_trip(self):
        values = {32: {"store": 3, "key": 1 << 40, "old": 1, "new": 2, "frame": 9},
                  34: {"kind": 2, "seq": 77, "phase": 1, "verdict": 0},
                  35: {"lease_kind": 1, "key": 5, "owner": 2, "op": 0, "ttl_ms": 1500},
                  37: {"n": 1, "counts": b"\x01\x00\x05\x00\x00\x00"}}
        recs = [{"type": t, "mono_us": 10 + t, "frame": 1, "fields": v} for t, v in values.items()]
        tr = cofr.loads(cofr.dumps({"slot": 0}, recs, self.s), schema=self.s)
        self.assertEqual({r["type"]: r["fields"] for r in tr["records"]}, values)

    def test_digest_names_match_the_game_table(self):
        path = os.path.join(REPO, "runtime", "games", "pkp", "core", "pkp_coop_digest.cpp")
        if not os.path.exists(path):
            self.skipTest("game source not next to the tool")
        with open(path, encoding="utf-8") as f:
            table = re.findall(r'\{(\d+), "([^"]+)", Mode::', f.read())
        self.assertTrue(table)
        for i, name in table:
            self.assertEqual(self.s.digest_categories[int(i)], name)

    def test_message_names_match_the_wire_header(self):
        path = os.path.join(REPO, "runtime", "games", "pkp", "core", "pkp_coop_wire.h")
        if not os.path.exists(path):
            self.skipTest("game source not next to the tool")
        with open(path, encoding="utf-8") as f:
            body = re.search(r"enum class Type : uint32_t \{(.*?)\n\};", f.read(), re.S).group(1)
        for name, n in re.findall(r"^\s*(\w+)\s*=\s*(\d+),", body, re.M):
            self.assertEqual(self.s.message_types[int(n)], name)


class Parsing(unittest.TestCase):
    def test_real_line_shapes(self):
        with open(os.path.join(HERE, "fixtures", "pkp-lines.log"), encoding="utf-8") as f:
            log = pkplog2cofr.parse(f.readlines())
        self.assertEqual(set(log.who), {(0, "host")})
        self.assertEqual(log.clocks, [(42.03167, 15 * 3600 + 45 * 60)])
        self.assertEqual([s[1:3] for s in log.sends], [("StoryStates", 0), ("StoryDigest", None), ("UnlockKnown", 1), ("MemberName", 1)])
        digest = log.sends[1]
        self.assertEqual((digest[3], len(digest[4]), digest[5], digest[6]), (2, 48, 1004, True))   # queued for 2; 48 bytes shown of 1004
        self.assertEqual(log.sends[3][4:], (b"", 12, True))                                          # private: size only
        self.assertEqual([(r[1], r[2]) for r in log.recvs], [("LinkHealth", 0), ("ReqUnique", 1), ("Items", 1)])   # the drop is a receive too
        self.assertEqual(len(log.drops), 1)
        self.assertEqual(log.digests["quests"], [(44.234413, 1000, 0x49F1CB29)])
        self.assertEqual(log.digests["area levels"], [(44.234444, 5, 0x50374562)])

    def test_conversion_of_the_shapes(self):
        with open(os.path.join(HERE, "fixtures", "pkp-lines.log"), encoding="utf-8") as f:
            data, stats = convert(f.read(), settle=0, interval=1)
        tr = cofr.loads(data)
        self.assertEqual(tr["header"]["slot"], 0)
        self.assertEqual(tr["header"]["role_name"], "host")
        self.assertEqual(tr["meta"]["label"], "n0 host")
        outs = [r for r in tr["records"] if r["type"] == cofr.T_NET_OUT]
        self.assertEqual(len(outs), 4)   # "to every member" for 2 members with one other node seen: one record to all (0xFF)
        ids = {v: k for k, v in tr["schema"].message_types.items()}
        first = outs[0]
        self.assertEqual((first["msg_type"], first["peer"], first["raw_len"], first["truncated"]), (ids["StoryStates"], 0, 13, False))
        self.assertEqual(first["raw"], (ids["StoryStates"]).to_bytes(4, "little") + bytes.fromhex("2200050201000402" "00"))
        cut = [r for r in outs if r["msg_type"] == ids["StoryDigest"]][0]
        self.assertEqual((cut["peer"], cut["raw_len"], len(cut["raw"]), cut["truncated"]), (0xFF, 1008, 52, True))
        self.assertEqual(stats["net_in"], 3)

    def test_wall_clock_from_clock_lines(self):
        host, member = synth.session()
        h, hs = convert(host.text())
        m, ms = convert(member.text())
        hh, mh = cofr.parse_header(h), cofr.parse_header(m)
        self.assertEqual(hh["wall_unix_ms"], DAY_MS + synth.DAY_START_SOD * 1000)
        self.assertEqual(mh["wall_unix_ms"] - hh["wall_unix_ms"], 7000)
        self.assertEqual((hh["slot"], hh["role_name"], mh["slot"], mh["role_name"]), (0, "host", 1, "client"))

    def test_clock_across_midnight(self):
        lines = ["[  1.000000 I t1 g] pkp: Co-op trace: clock 23:59:59 UTC, node 0 (the authority)",
                 "[ 61.000000 I t1 g] pkp: Co-op trace: clock 00:00:59 UTC, node 0 (the authority)"]
        log = pkplog2cofr.parse(lines)
        start, how = pkplog2cofr.wall_start_ms(log, 0, None)
        self.assertEqual(start, 86398 * 1000)

    def test_digest_samples_wait_for_the_hash_to_settle(self):
        host, _ = synth.session(dex_diverges=True)
        log = pkplog2cofr.parse(host.lines())
        samples = pkplog2cofr.sample_digests(log, {"quests": 1, "dex": 3}, synth.DAY_START_SOD, 30, 10)
        quests = {k: h for k, b, d, c, h in samples if d == 1}
        base = synth.DAY_START_SOD // 30
        self.assertNotIn(base + 4, quests)         # 120 s: the quests hash changed 5 s before
        self.assertEqual(quests[base + 5], 0x2000)  # 150 s
        self.assertEqual(quests[base + 3], 0x1000)  # 90 s


class Diverge(unittest.TestCase):
    def test_equal_sessions_do_not_diverge(self):
        traces, hs, ms = load_pair()
        al = analyze.align(traces)
        self.assertIsNone(analyze.find_divergence(al))
        self.assertEqual(hs["digests"], ms["digests"])
        self.assertGreater(hs["digests"], 0)

    def test_messages_pair_up(self):
        traces, hs, ms = load_pair()
        al = analyze.align(traces)
        self.assertEqual(len(al.messages), 5)    # StoryStates, AreaMusic (to every member), DexKnown, MemberName, the loopback Intent
        self.assertEqual((al.lost, al.orphans), ([], []))
        self.assertLess(abs(al.offset_us[1]), 1_000_000)
        self.assertEqual((hs["net_out"], hs["net_in"], ms["net_out"], ms["net_in"]), (3, 3, 2, 2))

    def test_one_domain_diverging_is_named(self):
        traces, _, _ = load_pair(dex_diverges=True)
        al = analyze.align(traces)
        d = analyze.find_divergence(al)
        self.assertIsNotNone(d)
        self.assertEqual(d["kind"], "digest")
        self.assertEqual(d["category"], 3)
        self.assertEqual(al.schema.category(d["category"]), "dex")
        self.assertEqual(d["digest_seq"], SAMPLE0 + 4)
        self.assertEqual(d["values"], {0: "0000000000003333", 1: "0000000000001002"})
        text = analyze.format_divergence(al, d)
        self.assertIn("dex", text)
        self.assertIn("slot(s) [0] = 0000000000003333", text)
        self.assertIn("slot(s) [1] = 0000000000001002", text)

    def test_cli_diverge_json_and_check(self):
        host, member = synth.session(dex_diverges=True)
        with tempfile.TemporaryDirectory() as tmp:
            paths = []
            for name, log in (("host", host), ("member", member)):
                src = os.path.join(tmp, name + ".log")
                with open(src, "w") as f:
                    f.write(log.text())
                out = os.path.join(tmp, name + ".cofr")
                with redirect_stdout(io.StringIO()):
                    self.assertEqual(pkplog2cofr.main([src, "-o", out, "--date", "2027-01-15"]), 0)
                paths.append(out)
            buf = io.StringIO()
            with redirect_stdout(buf):
                self.assertEqual(flight.main(["diverge"] + paths + ["--json", "--check"]), 1)
            self.assertEqual(json.loads(buf.getvalue())["key"], "dex:seq:%d" % (JAN15 // 30 + 4))

    def test_member_mismatch_line_becomes_a_desync_marker(self):
        traces, _, ms = load_pair(dex_diverges=True, mismatch_line=True)
        self.assertEqual(ms["markers"], 1)
        marks = [r for r in traces[1]["records"] if r["type"] == cofr.T_MARKER]
        self.assertEqual(marks[0]["kind"], cofr.MARKER_DESYNC)
        self.assertIn("digest MISMATCH dex", marks[0]["text"])
        kinds = {c["kind"] for c in analyze.find_all(analyze.align(traces))}
        self.assertEqual(kinds, {"digest", "desync-marker"})


class Tools(unittest.TestCase):
    def run_flight(self, *argv):
        buf = io.StringIO()
        with redirect_stdout(buf):
            code = flight.main(list(argv))
        return code, buf.getvalue()

    def files(self, tmp):
        paths = []
        host, member = synth.session(True, True)
        for name, log in (("host", host), ("member", member)):
            data, _ = convert(log.text())
            p = os.path.join(tmp, name + ".cofr")
            with open(p, "wb") as f:
                f.write(data)
            paths.append(p)
        return paths

    def test_info(self):
        with tempfile.TemporaryDirectory() as tmp:
            paths = self.files(tmp)
            code, out = self.run_flight("info", paths[1])
            self.assertEqual(code, 0)
            self.assertIn("role=client", out)
            self.assertIn("digest dex ", out)
            self.assertIn("[desync] digest MISMATCH dex", out)
            code, out = self.run_flight("info", "--json", *paths)
            data = json.loads(out)
            self.assertEqual([d["header"]["slot"] for d in data], [0, 1])
            self.assertEqual(data[0]["net"]["out"], 3)

    def test_report(self):
        with tempfile.TemporaryDirectory() as tmp:
            paths = self.files(tmp)
            html = os.path.join(tmp, "r.html")
            code, out = self.run_flight("report", *paths, "-o", html)
            self.assertEqual(code, 0)
            with open(html, encoding="utf-8") as f:
                text = f.read()
            self.assertIn("dex", text)
            self.assertIn("<html", text.lower())

    def test_fixture_and_shrink(self):
        with tempfile.TemporaryDirectory() as tmp:
            paths = self.files(tmp)
            fx = os.path.join(tmp, "fx.json")
            code, out = self.run_flight("fixture", *paths, "-o", fx)
            self.assertEqual(code, 0)
            with open(fx) as f:
                fixture = json.load(f)
            marker = next(s["hex"] for s in fixture["steps"] if s["op"] == "deliver" and s["to"] == 1)

            def hook(fx):
                bad = any(s.get("hex") == marker for s in fx["steps"])
                return {"diverged": bad, "violations": ["VIOLATION lost-update"] if bad else []}

            out = shrink.shrink_fixture(fixture, hook)
            self.assertEqual([s["op"] for s in out["steps"]], ["deliver", "quiesce"])
            self.assertEqual(out["steps"][0]["hex"], marker)


if __name__ == "__main__":
    unittest.main()
