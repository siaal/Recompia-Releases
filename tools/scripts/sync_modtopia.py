#!/usr/bin/env python3
"""Sync vendored Modtopia sources and game mappings from Dittobyte/modtopia.

Preserves Pokopia Recompia glue (`CMakeLists.txt`, `README.md`, `.gitattributes`,
`PIN`), performs 3-way merges when `runtime/third_party/modtopia/PIN` (or
`--base`) is available, verifies C/Rust build file lists against `core/src/*.c`,
and reports C ABI / FFI layout changes for `modtopia_ffi.rs` and `src/mods/`.
"""

from __future__ import annotations

import argparse
from dataclasses import dataclass
from pathlib import Path, PurePosixPath
import re
import shutil
import subprocess
import sys
import tempfile

DEFAULT_REPO = "https://github.com/Dittobyte/modtopia.git"
VENDORED_REL = Path("runtime/third_party/modtopia")
CMAKE_REL = VENDORED_REL / "CMakeLists.txt"
PIN_REL = VENDORED_REL / "PIN"
BUILD_RS_REL = Path("launcher/src-tauri/build.rs")

GLUE_FILES = frozenset({
    "CMakeLists.txt",
    "README.md",
    ".gitattributes",
    "PIN",
})

TRACKED_STRUCTS = ("MtBackend", "MtOptions", "MtModInfo", "MtSettingInfo")
HOST_FOLLOWUP_FILES = (
    "launcher/src-tauri/src/modtopia_ffi.rs",
    "runtime/src/mods/modtopia_backend.cpp",
    "runtime/src/mods/modtopia_host.cpp",
    "runtime/include/nxrt/mods.h",
)

EXIT_OK = 0
EXIT_DRIFT_OR_ERR = 1
EXIT_CONFLICT = 2


@dataclass(frozen=True)
class SyncOp:
    rel: str
    action: str  # add | update | delete | merge-clean | merge-conflict | keep-local | refused | delete-conflict | up-to-date
    content: bytes | None = None
    note: str = ""


@dataclass(frozen=True)
class AbiSnapshot:
    api_version: str
    core_version: str
    structs: dict[str, list[tuple[str, str]]]


def run_git(repo: Path, args: list[str], *, check: bool = True, text: bool = True) -> subprocess.CompletedProcess:
    cmd = ["git", "-C", str(repo), *args]
    res = subprocess.run(cmd, capture_output=True, text=text)
    if check and res.returncode != 0:
        stderr = res.stderr.strip() if text else res.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"git {' '.join(args)} failed in {repo}: {stderr}")
    return res


def normalize_lf(data: bytes) -> bytes:
    return data.replace(b"\r\n", b"\n")


def in_scope(rel: str, mappings_only: bool) -> bool:
    if rel in GLUE_FILES:
        return False
    p = PurePosixPath(rel)
    if len(p.parts) == 2 and p.parts[0] == "mappings" and p.suffix == ".toml":
        return True
    if mappings_only:
        return False
    if rel == "LICENSE":
        return True
    if rel.startswith("core/src/") and p.parent.as_posix() == "core/src" and p.suffix in {".c", ".h"}:
        return True
    if rel.startswith("sdk/include/modtopia/") and p.parent.as_posix() == "sdk/include/modtopia" and p.suffix == ".h":
        return True
    return False


def resolve_upstream_repo(
    src: str | None,
    repo_url: str,
    ref: str | None,
    base_override: str | None,
    pin_path: Path,
    mappings_only: bool,
    tmp_dir: Path,
) -> tuple[Path, str, str | None, str]:
    """Return (upstream_git_dir, target_sha, base_sha, base_label)."""
    pin_rev = pin_path.read_text(encoding="utf-8").strip() if pin_path.is_file() else ""
    requested_base = base_override or (pin_rev if pin_rev else None)

    if src:
        up = Path(src).resolve()
        run_git(up, ["rev-parse", "--git-dir"])
        target_ref = ref
        if not target_ref:
            probe = run_git(up, ["rev-parse", "--verify", "--quiet", "origin/main^{commit}"], check=False)
            target_ref = "origin/main" if probe.returncode == 0 else "HEAD"
        target_sha = run_git(up, ["rev-parse", "--verify", f"{target_ref}^{{commit}}"]).stdout.strip()
        base_sha: str | None = None
        base_label = ""
        if requested_base and not mappings_only:
            probe = run_git(up, ["rev-parse", "--verify", "--quiet", f"{requested_base}^{{commit}}"], check=False)
            if probe.returncode != 0:
                raise RuntimeError(
                    f"Merge base '{requested_base}' does not exist in {up}. "
                    "Fetch upstream commits or pass --base <rev>."
                )
            base_sha = probe.stdout.strip()
            base_label = "PIN" if not base_override else f"--base {base_override}"
        return up, target_sha, base_sha, base_label

    up = tmp_dir / "modtopia"
    target_ref = ref or "main"
    clone = subprocess.run(
        ["git", "clone", "--quiet", "--filter=blob:none", "--no-checkout", repo_url, str(up)],
        capture_output=True,
        text=True,
    )
    if clone.returncode != 0:
        if up.exists():
            shutil.rmtree(up, ignore_errors=True)
        fallback = subprocess.run(
            ["git", "clone", "--quiet", "--no-checkout", repo_url, str(up)],
            capture_output=True,
            text=True,
        )
        if fallback.returncode != 0:
            raise RuntimeError(f"Failed to clone {repo_url}: {fallback.stderr.strip()}")

    # Try resolving locally first; otherwise fetch explicit ref from origin.
    probe = run_git(up, ["rev-parse", "--verify", "--quiet", f"{target_ref}^{{commit}}"], check=False)
    if probe.returncode != 0:
        remote_probe = run_git(up, ["rev-parse", "--verify", "--quiet", f"origin/{target_ref}^{{commit}}"], check=False)
        if remote_probe.returncode == 0:
            target_sha = remote_probe.stdout.strip()
        else:
            run_git(up, ["fetch", "--quiet", "origin", target_ref])
            target_sha = run_git(up, ["rev-parse", "--verify", "FETCH_HEAD^{commit}"]).stdout.strip()
    else:
        target_sha = probe.stdout.strip()

    base_sha = None
    base_label = ""
    if requested_base and not mappings_only:
        probe_base = run_git(up, ["rev-parse", "--verify", "--quiet", f"{requested_base}^{{commit}}"], check=False)
        if probe_base.returncode != 0:
            fetch_base = run_git(up, ["fetch", "--quiet", "origin", requested_base], check=False)
            if fetch_base.returncode != 0:
                raise RuntimeError(
                    f"Merge base '{requested_base}' could not be fetched from {repo_url}. "
                    "Pass --base <rev> or --force."
                )
            probe_base = run_git(up, ["rev-parse", "--verify", "FETCH_HEAD^{commit}"])
        base_sha = probe_base.stdout.strip()
        base_label = "PIN" if not base_override else f"--base {base_override}"

    return up, target_sha, base_sha, base_label


def list_git_scope_files(up: Path, rev: str, mappings_only: bool) -> dict[str, bytes]:
    ls = run_git(up, ["ls-tree", "-r", "--name-only", rev])
    files: dict[str, bytes] = {}
    for line in ls.stdout.splitlines():
        rel = line.strip()
        if not rel or not in_scope(rel, mappings_only):
            continue
        blob = run_git(up, ["show", f"{rev}:{rel}"], text=False).stdout
        files[rel] = normalize_lf(blob)
    return files


def list_local_scope_files(vendored_dir: Path, mappings_only: bool) -> dict[str, bytes]:
    files: dict[str, bytes] = {}
    if not vendored_dir.is_dir():
        return files
    for path in sorted(vendored_dir.rglob("*")):
        if not path.is_file():
            continue
        rel = path.relative_to(vendored_dir).as_posix()
        if not in_scope(rel, mappings_only):
            continue
        files[rel] = normalize_lf(path.read_bytes())
    return files


def git_merge_file(local_bytes: bytes, base_bytes: bytes, upstream_bytes: bytes) -> tuple[bool, bytes]:
    with tempfile.TemporaryDirectory() as d:
        td = Path(d)
        lp, bp, up = td / "local", td / "base", td / "upstream"
        lp.write_bytes(local_bytes)
        bp.write_bytes(base_bytes)
        up.write_bytes(upstream_bytes)
        res = subprocess.run(
            ["git", "merge-file", "-p", "-L", "local", "-L", "base", "-L", "upstream", str(lp), str(bp), str(up)],
            capture_output=True,
        )
        if res.returncode < 0 or res.returncode > 127:
            err = res.stderr.decode("utf-8", errors="replace").strip()
            raise RuntimeError(f"git merge-file failed ({res.returncode}): {err}")
        return res.returncode == 0, normalize_lf(res.stdout)


def plan_sync(
    local_files: dict[str, bytes],
    target_files: dict[str, bytes],
    base_files: dict[str, bytes] | None,
    *,
    mappings_only: bool,
    force: bool,
) -> list[SyncOp]:
    ops: list[SyncOp] = []
    all_paths = sorted(set(local_files) | set(target_files))
    for rel in all_paths:
        loc = local_files.get(rel)
        tgt = target_files.get(rel)
        base = base_files.get(rel) if base_files is not None else None

        if tgt is None:
            if loc is None:
                continue
            if base_files is None or base is None:
                ops.append(SyncOp(rel, "keep-local", loc, "local-only file kept"))
            elif loc == base:
                ops.append(SyncOp(rel, "delete", None, "removed upstream"))
            else:
                ops.append(SyncOp(rel, "delete-conflict", loc, "removed upstream, modified locally (kept)"))
            continue

        if loc is None:
            ops.append(SyncOp(rel, "add", tgt))
            continue

        if loc == tgt:
            ops.append(SyncOp(rel, "up-to-date", loc))
            continue

        if base_files is None:
            if mappings_only or force:
                ops.append(SyncOp(rel, "update", tgt, "overwritten (--force)" if force and not mappings_only else ""))
            else:
                ops.append(SyncOp(rel, "refused", loc, "differs locally and no PIN/--base merge base is set"))
            continue

        if base is not None and loc == base:
            ops.append(SyncOp(rel, "update", tgt))
        elif base is not None and base == tgt:
            ops.append(SyncOp(rel, "keep-local", loc, "local-only change preserved (upstream unchanged since base)"))
        else:
            clean, merged = git_merge_file(loc, base if base is not None else b"", tgt)
            if merged == loc and clean:
                ops.append(SyncOp(rel, "keep-local", loc, "3-way merge kept local state"))
            elif clean:
                ops.append(SyncOp(rel, "merge-clean", merged, "3-way merged cleanly"))
            else:
                ops.append(SyncOp(rel, "merge-conflict", merged, "3-way merge conflict markers written"))
    return ops


def projected_file_map(
    local_files: dict[str, bytes],
    target_files: dict[str, bytes],
    ops: list[SyncOp],
    *,
    include_refused: bool,
) -> dict[str, bytes]:
    out = dict(local_files)
    for op in ops:
        if op.action in {"add", "update", "merge-clean", "merge-conflict"} and op.content is not None:
            out[op.rel] = op.content
        elif include_refused and op.action == "refused" and op.rel in target_files:
            out[op.rel] = target_files[op.rel]
        elif op.action == "delete":
            out.pop(op.rel, None)
    return out


# ------------------------------------------------------------------ build lists

CMAKE_LIB_RE = re.compile(r"(add_library\s*\(\s*nxrt_modtopia\s+STATIC\s*\n)([\s\S]*?)(\))")
BUILD_RS_RE = re.compile(r"(for\s+name\s+in\s*\[)([^\]]*)(\])")


def parse_cmake_sources(text: str) -> list[str]:
    m = CMAKE_LIB_RE.search(text)
    if not m:
        raise RuntimeError(f"Could not find 'add_library(nxrt_modtopia STATIC ...)' in {CMAKE_REL}")
    stems: list[str] = []
    for tok in m.group(2).split():
        p = PurePosixPath(tok)
        if p.suffix == ".c":
            stems.append(p.stem)
    return stems


def format_cmake_sources(text: str, stems: list[str]) -> str:
    m = CMAKE_LIB_RE.search(text)
    if not m:
        raise RuntimeError(f"Could not find 'add_library(nxrt_modtopia STATIC ...)' in {CMAKE_REL}")
    lines: list[str] = []
    cur = "   "
    for stem in stems:
        item = f"core/src/{stem}.c"
        if len(cur) + 1 + len(item) > 120 and cur.strip():
            lines.append(cur)
            cur = "   "
        cur += f" {item}"
    if cur.strip():
        lines.append(cur)
    body = "\n".join(lines)
    return text[:m.start(2)] + body + text[m.end(2):]


def parse_build_rs_sources(text: str) -> list[str]:
    m = BUILD_RS_RE.search(text)
    if not m:
        raise RuntimeError(f"Could not find 'for name in [...]' in {BUILD_RS_REL}")
    return re.findall(r'"([^"]+)"', m.group(2))


def format_build_rs_sources(text: str, stems: list[str]) -> str:
    m = BUILD_RS_RE.search(text)
    if not m:
        raise RuntimeError(f"Could not find 'for name in [...]' in {BUILD_RS_REL}")
    joined = ", ".join(f'"{s}"' for s in stems)
    return text[:m.start(2)] + joined + text[m.end(2):]


def ordered_c_stems(existing: list[str], available: set[str]) -> list[str]:
    kept = [s for s in existing if s in available]
    added = sorted(available - set(kept))
    return kept + added


def check_build_lists(
    cmake_text: str,
    build_rs_text: str,
    c_files: dict[str, bytes],
) -> tuple[set[str], set[str], set[str], set[str], set[str]]:
    expected = {PurePosixPath(rel).stem for rel in c_files if rel.startswith("core/src/") and rel.endswith(".c")}
    cm_set = set(parse_cmake_sources(cmake_text))
    rs_set = set(parse_build_rs_sources(build_rs_text))
    return (
        expected,
        expected - cm_set,
        cm_set - expected,
        expected - rs_set,
        rs_set - expected,
    )


# ------------------------------------------------------------------ C ABI parser

_COMMENT_RE = re.compile(r"/\*[\s\S]*?\*/|//[^\n]*")


def strip_c_comments(text: str) -> str:
    return _COMMENT_RE.sub(" ", text)


def split_top_level_decls(body: str) -> list[str]:
    decls: list[str] = []
    cur: list[str] = []
    paren = 0
    brace = 0
    for ch in body:
        if ch == "(":
            paren += 1
        elif ch == ")":
            paren = max(0, paren - 1)
        elif ch == "{":
            brace += 1
        elif ch == "}":
            brace = max(0, brace - 1)
        if ch == ";" and paren == 0 and brace == 0:
            s = re.sub(r"\s+", " ", "".join(cur)).strip()
            if s:
                decls.append(s)
            cur = []
        else:
            cur.append(ch)
    return decls


def parse_field_names(decl: str) -> list[tuple[str, str]]:
    """Split a C struct declaration (possibly multi-declarator like `int a, b`) into [(name, decl)]."""
    parts: list[str] = []
    cur: list[str] = []
    paren = 0
    bracket = 0
    for ch in decl:
        if ch == "(":
            paren += 1
        elif ch == ")":
            paren = max(0, paren - 1)
        elif ch == "[":
            bracket += 1
        elif ch == "]":
            bracket = max(0, bracket - 1)
        if ch == "," and paren == 0 and bracket == 0:
            parts.append("".join(cur).strip())
            cur = []
        else:
            cur.append(ch)
    if cur:
        parts.append("".join(cur).strip())
    out: list[tuple[str, str]] = []
    for i, part in enumerate(parts):
        fp = re.search(r"\(\s*\*\s*([A-Za-z_]\w*)\s*\)", part)
        if fp:
            name = fp.group(1)
        else:
            m = re.search(r"([A-Za-z_]\w*)(?:\s*\[[^\]]*\])?\s*$", part)
            if not m:
                continue
            name = m.group(1)
        norm = decl if len(parts) == 1 else (part if i == 0 else f"<multi> {part}")
        out.append((name, norm))
    return out


def parse_struct_fields(header_text: str, struct_name: str) -> list[tuple[str, str]]:
    clean = strip_c_comments(header_text)
    pat = re.compile(rf"typedef\s+struct\s+{re.escape(struct_name)}\s*\{{([\s\S]*?)\}}\s*{re.escape(struct_name)}\s*;")
    m = pat.search(clean)
    if not m:
        return []
    fields: list[tuple[str, str]] = []
    for decl in split_top_level_decls(m.group(1)):
        fields.extend(parse_field_names(decl))
    return fields


def snapshot_abi(files: dict[str, bytes]) -> AbiSnapshot:
    mt_h = files.get("sdk/include/modtopia/modtopia.h", b"").decode("utf-8", errors="replace")
    host_h = files.get("sdk/include/modtopia/modtopia_host.h", b"").decode("utf-8", errors="replace")

    maj = re.search(r"#define\s+MT_API_VERSION_MAJOR\s+(\d+)", mt_h)
    min_ = re.search(r"#define\s+MT_API_VERSION_MINOR\s+(\d+)", mt_h)
    api_ver = f"{maj.group(1)}.{min_.group(1)}" if maj and min_ else "?"

    core_m = re.search(r'#define\s+MT_CORE_VERSION\s+"([^"]+)"', host_h)
    core_ver = core_m.group(1) if core_m else "?"

    structs = {name: parse_struct_fields(host_h, name) for name in TRACKED_STRUCTS}
    return AbiSnapshot(api_ver, core_ver, structs)


def format_abi_report(before: AbiSnapshot, after: AbiSnapshot) -> list[str]:
    notes: list[str] = []
    if before.api_version != after.api_version:
        notes.append(f"MT_API_VERSION: {before.api_version} -> {after.api_version}")
    if before.core_version != after.core_version:
        notes.append(f"MT_CORE_VERSION: {before.core_version} -> {after.core_version}")

    for name in TRACKED_STRUCTS:
        b_list = before.structs.get(name, [])
        a_list = after.structs.get(name, [])
        b_map = {k: (idx, sig) for idx, (k, sig) in enumerate(b_list)}
        a_map = {k: (idx, sig) for idx, (k, sig) in enumerate(a_list)}
        removed = [k for k, _ in b_list if k not in a_map]
        added = [k for k, _ in a_list if k not in b_map]
        moved = [
            f"{k} ({b_map[k][0]} -> {a_map[k][0]})"
            for k, _ in a_list
            if k in b_map and b_map[k][0] != a_map[k][0]
        ]
        changed_sig = [
            k
            for k, _ in a_list
            if k in b_map and "<multi>" not in b_map[k][1] and "<multi>" not in a_map[k][1] and b_map[k][1] != a_map[k][1]
        ]
        if removed or added or moved or changed_sig:
            parts = []
            if added:
                parts.append(f"+{added}")
            if removed:
                parts.append(f"-{removed}")
            if moved:
                parts.append(f"reordered={moved}")
            if changed_sig:
                parts.append(f"signature={changed_sig}")
            notes.append(f"struct {name}: " + "; ".join(parts))
    return notes


# ------------------------------------------------------------------ main CLI

def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    p = argparse.ArgumentParser(description="Sync vendored Modtopia sources and mappings from Dittobyte/modtopia.")
    p.add_argument("--src", help="Use an existing local Modtopia git checkout instead of cloning.")
    p.add_argument("--repo", default=DEFAULT_REPO, help=f"Upstream git URL (default: {DEFAULT_REPO}).")
    p.add_argument("--ref", help="Upstream branch, tag, or commit (default: origin/main or HEAD for --src, main otherwise).")
    p.add_argument("--mappings-only", action="store_true", help="Only sync mappings/*.toml (does not touch core/, sdk/, or PIN).")
    p.add_argument("--check", action="store_true", help="Report drift without writing files; exit non-zero if out of date.")
    p.add_argument("--base", help="Override merge base commit/ref instead of reading runtime/third_party/modtopia/PIN.")
    p.add_argument("--force", action="store_true", help="Allow overwriting locally differing files when no PIN/--base exists.")
    p.add_argument(
        "--update-build-lists",
        action="store_true",
        help="Update core/src/*.c lists in runtime/third_party/modtopia/CMakeLists.txt and launcher/src-tauri/build.rs.",
    )
    return p.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    repo_root = Path(__file__).resolve().parents[2]
    vendored_dir = repo_root / VENDORED_REL
    cmake_path = repo_root / CMAKE_REL
    build_rs_path = repo_root / BUILD_RS_REL
    pin_path = repo_root / PIN_REL

    if not vendored_dir.is_dir() or not cmake_path.is_file() or not build_rs_path.is_file():
        print(f"error: expected pokopia-recomp layout under {repo_root}", file=sys.stderr)
        return EXIT_DRIFT_OR_ERR

    with tempfile.TemporaryDirectory() as tmp_name:
        try:
            up_dir, target_sha, base_sha, base_label = resolve_upstream_repo(
                args.src, args.repo, args.ref, args.base, pin_path, args.mappings_only, Path(tmp_name)
            )
            target_files = list_git_scope_files(up_dir, target_sha, args.mappings_only)
            base_files = list_git_scope_files(up_dir, base_sha, args.mappings_only) if base_sha else None
        except RuntimeError as exc:
            print(f"error: {exc}", file=sys.stderr)
            return EXIT_DRIFT_OR_ERR

        local_files = list_local_scope_files(vendored_dir, args.mappings_only)
        ops = plan_sync(local_files, target_files, base_files, mappings_only=args.mappings_only, force=args.force)

        mode_label = "mappings-only" if args.mappings_only else "full"
        print(f"Upstream target: {target_sha[:12]} ({mode_label})")
        if base_sha:
            print(f"Merge base:      {base_sha[:12]} ({base_label})")
        else:
            print("Merge base:      none (no runtime/third_party/modtopia/PIN)")

        changed_ops = [op for op in ops if op.action != "up-to-date"]
        conflicts = [op for op in ops if op.action in {"merge-conflict", "delete-conflict"}]
        refused = [op for op in ops if op.action == "refused"]

        if not changed_ops:
            print("Files:           up to date.")
        else:
            print(f"Files ({len(changed_ops)} change(s)):")
            for op in changed_ops:
                note = f"  ({op.note})" if op.note else ""
                print(f"  [{op.action}] {op.rel}{note}")

        proj = projected_file_map(local_files, target_files, ops, include_refused=args.check)
        build_drift = False
        cm_missing: set[str] = set()
        cm_extra: set[str] = set()
        rs_missing: set[str] = set()
        rs_extra: set[str] = set()
        abi_notes: list[str] = []

        if not args.mappings_only:
            cmake_text = cmake_path.read_text(encoding="utf-8")
            build_rs_text = build_rs_path.read_text(encoding="utf-8")
            expected_stems, cm_missing, cm_extra, rs_missing, rs_extra = check_build_lists(
                cmake_text, build_rs_text, proj
            )
            if cm_missing or cm_extra or rs_missing or rs_extra:
                build_drift = True
                print("Build lists:     drift detected:")
                if cm_missing or cm_extra:
                    print(f"  {CMAKE_REL}: missing={sorted(cm_missing)} extra={sorted(cm_extra)}")
                if rs_missing or rs_extra:
                    print(f"  {BUILD_RS_REL}: missing={sorted(rs_missing)} extra={sorted(rs_extra)}")
            else:
                print("Build lists:     in sync.")

            abi_notes = format_abi_report(snapshot_abi(local_files), snapshot_abi(proj))
            if abi_notes:
                print("ABI / FFI report:")
                for line in abi_notes:
                    print(f"  - {line}")
                print("  Review host/FFI bindings in:")
                for f in HOST_FOLLOWUP_FILES:
                    print(f"    * {f}")
            else:
                print("ABI / FFI report: no tracked version/struct layout changes.")

        pin_needs_update = not args.mappings_only and (
            not pin_path.is_file() or pin_path.read_text(encoding="utf-8").strip() != target_sha
        )

        if args.check:
            has_drift = bool(changed_ops or build_drift or pin_needs_update)
            if args.mappings_only:
                has_drift = any(op.action != "keep-local" for op in changed_ops)
            return EXIT_DRIFT_OR_ERR if has_drift else EXIT_OK

        if refused and not args.force:
            print(
                f"\nRefused to overwrite {len(refused)} locally modified file(s) without a merge base.\n"
                "Provide --base <upstream-sha> for a 3-way merge, --force to overwrite, or --mappings-only.",
                file=sys.stderr,
            )
            return EXIT_DRIFT_OR_ERR

        for op in ops:
            dst = vendored_dir / op.rel
            if op.action in {"add", "update", "merge-clean", "merge-conflict"} and op.content is not None:
                dst.parent.mkdir(parents=True, exist_ok=True)
                dst.write_bytes(op.content)
            elif op.action == "delete" and dst.exists():
                dst.unlink()

        if args.update_build_lists and build_drift and not args.mappings_only:
            cmake_raw = cmake_path.read_bytes()
            cmake_nl = "\r\n" if b"\r\n" in cmake_raw else "\n"
            cmake_lf = cmake_raw.replace(b"\r\n", b"\n").decode("utf-8")
            cm_next = ordered_c_stems(parse_cmake_sources(cmake_lf), expected_stems)
            cmake_path.write_bytes(format_cmake_sources(cmake_lf, cm_next).replace("\n", cmake_nl).encode("utf-8"))

            rs_raw = build_rs_path.read_bytes()
            rs_nl = "\r\n" if b"\r\n" in rs_raw else "\n"
            rs_lf = rs_raw.replace(b"\r\n", b"\n").decode("utf-8")
            rs_next = ordered_c_stems(parse_build_rs_sources(rs_lf), expected_stems)
            build_rs_path.write_bytes(format_build_rs_sources(rs_lf, rs_next).replace("\n", rs_nl).encode("utf-8"))
            print(f"Updated build lists in {CMAKE_REL} and {BUILD_RS_REL}.")

        if conflicts:
            print(
                f"\nSync wrote {len(conflicts)} conflict file(s). Resolve conflicts before committing; PIN was not updated.",
                file=sys.stderr,
            )
            return EXIT_CONFLICT

        if not args.mappings_only:
            pin_path.write_bytes(f"{target_sha}\n".encode("utf-8"))
            print(f"Recorded {target_sha} in {PIN_REL}.")

    return EXIT_OK


if __name__ == "__main__":
    raise SystemExit(main())
