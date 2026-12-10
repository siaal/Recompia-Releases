#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Two-process split-screen co-op test (rough prototype). Run by hand: it starts two games.

Starts two pkp.exe processes the way the launcher's split screen co-op does (launcher/src-tauri/src/coop_launch.rs build_split: same
environment, 127.0.0.1, window 1 hosts) from an existing split screen save made in the launcher, each with a test bridge port
(runtime/games/pkp/test/pkp_test_bridge.cpp, a testtools build only). Waits until both are synced, then every --interval seconds reads
both processes' co-op stores and diffs them; a difference that is still there after a re-read is a failure. Prints and writes a log of
every step to <out>/run2.log, and on FAIL each differing store key with both values to <out>/diff-<round>.txt.
Exit 0 and "RESULT PASS", or exit 1 and "RESULT FAIL: <why>".

  python tools/coop-test/run2.py --exe <testtools pkp.exe> --game-dir <folder with pkp.ini> --coop-dir <saves>/<group id>
      [--out DIR] [--interval 30] [--duration 600] [--sync-timeout 900] [--ports 47631,47632] [--pads 0,0]

--coop-dir: window 1's save folder, which holds coop.json (a split screen profile with 2 or more members; only the first 2 start).
"""
import argparse
import json
import os
import socket
import subprocess
import sys
import time

SPLIT_PORT = 47620
RELAY_ONLY = ("NXRT_NET_RELAY", "NXRT_NET_PRIVATE_ROOM")
LOG = None


def say(msg):
    line = time.strftime("%H:%M:%S ") + msg
    print(line, flush=True)
    if LOG:
        LOG.write(line + "\n")
        LOG.flush()


class Bridge:
    def __init__(self, name, port):
        self.name, self.port, self.sock, self.buf, self.next_id = name, port, None, b"", 0

    def connect(self, timeout, alive):
        end = time.time() + timeout
        while time.time() < end:
            if not alive():
                raise RuntimeError(f"{self.name}: the game exited before its bridge was up")
            try:
                self.sock = socket.create_connection(("127.0.0.1", self.port), timeout=5)
                self.sock.settimeout(30)
                say(f"{self.name}: bridge connected on port {self.port}")
                return
            except OSError:
                time.sleep(1)
        raise RuntimeError(f"{self.name}: no bridge on port {self.port} after {timeout:.0f} s")

    def call(self, method, **params):
        self.next_id += 1
        req = json.dumps({"id": self.next_id, "method": method, **params}) + "\n"
        self.sock.sendall(req.encode())
        while b"\n" not in self.buf:
            chunk = self.sock.recv(1 << 20)
            if not chunk:
                raise RuntimeError(f"{self.name}: bridge closed during {method}")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        reply = json.loads(line)
        if not reply.get("ok"):
            raise RuntimeError(f"{self.name}: {method} failed: {reply.get('error')}")
        return reply["result"]


def load_profile(coop_dir):
    with open(os.path.join(coop_dir, "coop.json"), encoding="utf-8") as f:
        p = json.load(f)
    if len(p["members"]) < 2:
        raise SystemExit("coop.json has fewer than 2 members")
    return p


def window_env(p, w, dirs, bridge_port, pad):
    m = p["members"][w]
    nick = m["name"].encode("utf-8")[:32].decode("utf-8", "ignore")
    if not nick or not nick.isascii():
        nick = f"Player {w + 1}"
    env = dict(os.environ)
    for k in RELAY_ONLY:
        env.pop(k, None)
    env.update({
        "NXRT_PKP_COOP": "1",
        "NXRT_PKP_COOP_ROLE": "host" if w == 0 else "visit",
        "NXRT_PKP_COOP_GROUP": p["id"],
        "NXRT_PKP_COOP_MEMBER": m["id"],
        "NXRT_FS_SAVE_DIR": dirs[w],
        "NXRT_ACCOUNT_UID": p["account_uid"],
        "NXRT_ACCOUNT_NICKNAME": nick,
        "NXRT_NET_PROTOCOL": "native",
        "NXRT_NET_UID": m["id"],
        "NXRT_PKP_LINK_INTERACT_EVERYWHERE": "0",
        "NXRT_NET_MODE": f"auto:{SPLIT_PORT}" if w == 0 else f"join:127.0.0.1:{SPLIT_PORT}",
        "NXRT_NET_INTERNET": "false",
        "NXRT_SPLIT_WINDOW": str(w + 1),
        "NXRT_SPLIT_COUNT": "2",
        "NXRT_SPLIT_LAYOUT": "stacked",
        "NXRT_SPLIT_DISPLAYS": "",
        "NXRT_SPLIT_PAD": str(pad),
        "NXRT_SPLIT_MUTE": "false" if w == 0 else "true",
        "NXRT_TEST_BRIDGE_PORT": str(bridge_port),
    })
    if w > 0:
        env["NXRT_PLAY_CONTROLS"] = "split/2/controls.ini"
        env["NXRT_PLAY_PLAYER_CONTROLS"] = "split/2/controls.ini"
        env["NXRT_NVN_PIPELINE_CACHE_SAVE"] = "off"
    return env


def diff_stores(a, b):
    """{store: [(key, value in window 1 or None, value in window 2 or None)]} for the stores both read."""
    out = {}
    for name in sorted(set(a) & set(b)):
        if not (a[name]["readable"] and b[name]["readable"]):
            continue
        ma = {k: v for k, v in a[name]["entries"]}
        mb = {k: v for k, v in b[name]["entries"]}
        rows = [(k, ma.get(k), mb.get(k)) for k in sorted(set(ma) | set(mb)) if ma.get(k) != mb.get(k)]
        if rows:
            out[name] = rows
    return out


def read_both(bridges):
    return [b.call("stores") for b in bridges]


def describe(d):
    return "; ".join(f"{n}: {len(r)} keys" for n, r in d.items())


def write_diff(path, rnd, d, st):
    with open(path, "w", encoding="utf-8") as f:
        f.write(f"round {rnd}\nstatus w1 {json.dumps(st[0])}\nstatus w2 {json.dumps(st[1])}\n")
        for name, rows in d.items():
            f.write(f"\n{name}: {len(rows)} keys differ (key  window1  window2; - = absent)\n")
            for k, va, vb in rows:
                f.write(f"  {k}  {'-' if va is None else '0x%x' % va}  {'-' if vb is None else '0x%x' % vb}\n")
    say(f"wrote {path}")


def main():
    global LOG
    ap = argparse.ArgumentParser()
    ap.add_argument("--exe", required=True)
    ap.add_argument("--game-dir", required=True)
    ap.add_argument("--coop-dir", required=True)
    ap.add_argument("--out")
    ap.add_argument("--interval", type=float, default=30)
    ap.add_argument("--duration", type=float, default=600, help="seconds of diffing after both are synced")
    ap.add_argument("--sync-timeout", type=float, default=900)
    ap.add_argument("--ports", default="47631,47632")
    ap.add_argument("--pads", default="0,0")
    a = ap.parse_args()
    out = a.out or os.path.join(a.game_dir, time.strftime("coop-test-%Y%m%d-%H%M%S"))
    os.makedirs(out, exist_ok=True)
    LOG = open(os.path.join(out, "run2.log"), "a", encoding="utf-8")
    ports = [int(x) for x in a.ports.split(",")]
    pads = [int(x) for x in a.pads.split(",")]
    say(f"run2: out {out}, bridge ports {ports}, interval {a.interval}s, duration {a.duration}s, sync timeout {a.sync_timeout}s")
    p = load_profile(a.coop_dir)
    dirs = [a.coop_dir, os.path.join(a.coop_dir, "split", p["members"][1]["id"])]
    os.makedirs(os.path.join(a.game_dir, "split", "2"), exist_ok=True)
    say(f"group {p['id']}: window 1 member {p['members'][0]['id']} (host), window 2 member {p['members'][1]['id']}")

    procs, bridges = [], [Bridge("w1", ports[0]), Bridge("w2", ports[1])]
    logs = ["pkp.log", "split/2/pkp.log"]
    verdict = "PASS"
    try:
        for w in range(2):
            env = window_env(p, w, dirs, ports[w], pads[w])
            procs.append(subprocess.Popen([a.exe, "--log", logs[w]], cwd=a.game_dir, env=env))
            say(f"w{w + 1}: started process {procs[w].pid}, game log {os.path.join(a.game_dir, logs[w])}")
        for w in range(2):
            bridges[w].connect(120, lambda w=w: procs[w].poll() is None)

        end = time.time() + a.sync_timeout
        last, st = None, None
        while True:
            for w in range(2):
                if procs[w].poll() is not None:
                    raise RuntimeError(f"w{w + 1} exited with code {procs[w].returncode} before both were synced")
            st = [b.call("status") for b in bridges]
            brief = [(s["standing"], s["synced"], s["members"]) for s in st]
            if brief != last:
                say(f"waiting for sync: w1 {json.dumps(st[0])} | w2 {json.dumps(st[1])}")
                last = brief
            if st[0]["standing"] == "Authority" and st[1]["standing"] == "Member" and all(s["synced"] for s in st):
                break
            if time.time() > end:
                raise RuntimeError(f"not both synced after {a.sync_timeout:.0f} s: {json.dumps(st)}")
            time.sleep(2)
        say("both synced: " + json.dumps(st))

        stop = time.time() + a.duration
        rnd = 0
        while time.time() < stop:
            time.sleep(a.interval)
            rnd += 1
            for w in range(2):
                if procs[w].poll() is not None:
                    raise RuntimeError(f"w{w + 1} exited with code {procs[w].returncode} in round {rnd}")
            for b in bridges:
                b.call("log", text=f"run2 round {rnd}")
            st = [b.call("status") for b in bridges]
            d = diff_stores(*read_both(bridges))
            if d:
                say(f"round {rnd}: stores differ ({describe(d)}); re-reading in 3 s")
                time.sleep(3)
                st = [b.call("status") for b in bridges]
                d = diff_stores(*read_both(bridges))
            if d:
                verdict = "FAIL"
                say(f"round {rnd}: FAIL, still differing: {describe(d)}")
                for name, rows in d.items():
                    for k, va, vb in rows[:20]:
                        say(f"  {name} key {k}: w1 {va} w2 {vb}")
                write_diff(os.path.join(out, f"diff-{rnd}.txt"), rnd, d, st)
            else:
                say(f"round {rnd}: stores match; w1 {json.dumps(st[0])} | w2 {json.dumps(st[1])}")
        why = "" if verdict == "PASS" else "stores differed in at least one round (see diff-*.txt)"
    except Exception as e:
        verdict, why = "FAIL", str(e)
        say(f"error: {e!r}")
    finally:
        for w, pr in enumerate(procs):
            if pr.poll() is None:
                say(f"w{w + 1}: stopping process {pr.pid}")
                pr.kill()
        for pr in procs:
            pr.wait()
    say(f"RESULT {verdict}" + (f": {why}" if verdict == "FAIL" else ""))
    return 0 if verdict == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
