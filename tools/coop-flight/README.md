# coop-flight: the co-op flight record analyzer

Reads the `.cofr` files the co-op flight recorder writes (one per machine per dump) and finds where two or more machines'
worlds first disagreed and why. Python 3, standard library only. `FORMAT.md` is the file format.

Vendored from the coop-anything project's `tools/flight` (MIT, `LICENSE`, commit 836ec31): `cofr.py`, `schema.py`,
`analyze.py`, `report.py`, `shrink.py`, `flight.py`, `FORMAT.md`, unchanged but for `flight.py`, which drops the `gentest`,
`regress` and `from-failure` commands (their files are not vendored) and gains `info`. Ours: `info.py`, `pkplog2cofr.py`,
`schemas/recompia.json`, `tests/`.

## Where the files are

The game writes them to `flight\` next to `pkp.log` (same folder as the log, `<utc stamp>-n<node>-<reason>.cofr`; at most 20 are
kept). The log bundle (Settings, then Send logs) carries that folder. A desync dump is written on every machine at about the same
time, so ask each tester for the newest file named `...-desync.cofr` (reason `desync`) of the same session, node numbers differ.

## Running it

From this folder (`python -I` ignores the environment, `python` works as well):

    python -I flight.py info host.cofr member.cofr             what is in each file (header, record counts, markers, schema)
    python -I flight.py diverge host.cofr member.cofr          first divergence plus the causal chain (add --json, or --check for exit 1)
    python -I flight.py report host.cofr member.cofr -o r.html self-contained HTML report
    python -I flight.py align host.cofr member.cofr            clock offsets, lost or duplicated messages
    python -I flight.py print member.cofr --type Digest,Marker one file, record by record
    python -I flight.py fixture a.cofr b.cofr -o fx.json       replay fixture from the received messages
    python -I flight.py shrink fx.json --replay-cmd "tool {fixture}" -o small.json   (hook: FORMAT.md section 7)

Two to four files, one per machine; node numbers must differ (the header's slot is the node: host 0). Names of digest
categories, message types and our custom record types (LocalWrite, RecordWrite, Intent, Claim, Repair, HookFire) come from the
schema the game stores in the file; `--schema schemas/recompia.json` makes the tools use ours instead, which reads files that were
written before a rename. The schema must match the game side (`core/pkp_coop_flight_schema.*`): digest categories 1..63 are the
domains of `pkp_coop_digest.cpp` in table order (1 quests ... 15 areas, then `digest.<n>`), 64 `fields`, 65..79 `store.<n>`.
`tests/` checks the names against the game's table and the wire header when the sources are next to the tool.

## Old tester logs: pkplog2cofr.py

A `pkp.log` (also `pkp.log.prev`) from a build without the recorder can go through the same analysis:

    python pkplog2cofr.py host/pkp.log -o host.cofr --date 2026-12-06
    python pkplog2cofr.py member/pkp.log -o member.cofr --date 2026-12-06
    python -I flight.py diverge host.cofr member.cofr

- `--date` (UTC date of the clock lines) matters when the two logs' file times are not trustworthy (a log from a zip often has
  none); both logs must be given the same date unless the session crossed midnight.
- It reads `j.sync send / recv / drop` lines (NetOut / NetIn, from the first 48 payload bytes the log shows), `j.sync digest`
  lines, `MISMATCH` lines (desync markers) and `Co-op trace: clock` lines (wall clock). Details are in the script's header.
- Digests are sampled, not exact: the log writes a domain's hash when it changes, so each domain's settled hash is taken at
  wall-clock boundaries (`--interval 30`, `--settle 10` seconds). A domain that really differs for longer than that is found, one
  that differs for less is not. Domains where a member legitimately differs (a member's own entries in a union domain) can show up.
- No per-key detail exists in a log, so the answer is the category and the two hashes, not the key.
- The log skips payloads equal to the previous one ("N equal sends before"), so repeats of periodic messages are missing, and
  the log's message hex is cut at 48 bytes: matching a send to its receive uses those bytes only.

## Tests

    python -m unittest

from this folder. Synthetic host and member logs (`tests/synth.py`, no real names or addresses) are converted, and `diverge`
must name the one domain that differs; `tests/fixtures/pkp-lines.log` holds the real line shapes. Never put a tester's log in
this folder.
