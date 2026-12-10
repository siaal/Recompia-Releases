"""`flight.py info`: what is in each .cofr file, before any comparison (header, record counts per type, digests per category,
markers, meta, warnings). Part of our tools/coop-flight; the format knows no game, the names come from the schema."""
import json

import cofr as C

MARKERS_SHOWN = 12


def summarize(tr):
    h = tr["header"]
    sch = tr["schema"]
    counts = {}
    cats = {}
    markers = []
    t_lo = t_hi = None
    for r in tr["records"]:
        counts[r["name"]] = counts.get(r["name"], 0) + 1
        t = r["mono_us"]
        t_lo = t if t_lo is None else min(t_lo, t)
        t_hi = t if t_hi is None else max(t_hi, t)
        if r["type"] == C.T_DIGEST and not r.get("malformed"):
            c = cats.setdefault(sch.category(r["category"]), {"digests": 0, "detail": 0, "last_hash": None})
            c["detail" if r["detail"] else "digests"] += 1
            if not r["detail"]:
                c["last_hash"] = "%016x" % r["hash"]
        elif r["type"] == C.T_MARKER and not r.get("malformed"):
            markers.append({"at_ms": round(t / 1000.0, 3), "kind": sch.marker_kind(r["kind"]), "text": r["text"]})
    nets = {"out": 0, "in": 0, "truncated": 0}
    for r in tr["records"]:
        if r["type"] in (C.T_NET_OUT, C.T_NET_IN) and not r.get("malformed"):
            nets["out" if r["type"] == C.T_NET_OUT else "in"] += 1
            nets["truncated"] += 1 if r["truncated"] else 0
    return {"name": tr["name"], "header": h, "label": h["instance"], "game": sch.game, "records": len(tr["records"]), "counts": counts,
            "span_ms": [None if t_lo is None else t_lo / 1000.0, None if t_hi is None else t_hi / 1000.0], "net": nets, "digests": cats,
            "markers": markers, "meta": tr["meta"], "warnings": tr["warnings"], "truncated": tr["truncated"]}


def format_info(traces):
    out = []
    for tr in traces:
        s = summarize(tr)
        out.append("# " + s["name"])
        out.append("  " + C.format_header(s["header"]))
        out.append("  game=%s records=%d span=%s ms%s" % (
            s["game"], s["records"], "-" if s["span_ms"][0] is None else "%.1f..%.1f" % tuple(s["span_ms"]),
            " (file ends mid-record)" if s["truncated"] else ""))
        out.append("  record types: " + (", ".join("%s %d" % kv for kv in sorted(s["counts"].items())) or "none"))
        out.append("  net: %(out)d out, %(in)d in, %(truncated)d cut at the recorder's byte limit" % s["net"])
        for name, c in sorted(s["digests"].items()):
            out.append("  digest %-16s %d (+%d detail), last hash %s" % (name, c["digests"], c["detail"], c["last_hash"] or "-"))
        for m in s["markers"][:MARKERS_SHOWN]:
            out.append("  marker %.1fms [%s] %s" % (m["at_ms"], m["kind"], m["text"]))
        if len(s["markers"]) > MARKERS_SHOWN:
            out.append("  ... and %d more markers" % (len(s["markers"]) - MARKERS_SHOWN))
        for k, v in sorted(s["meta"].items()):
            out.append("  meta %s = %s" % (k, v))
        for w in s["warnings"]:
            out.append("  warning: " + w)
    return "\n".join(out)


def format_json(traces):
    return json.dumps([summarize(tr) for tr in traces], indent=1, sort_keys=True, default=str)
