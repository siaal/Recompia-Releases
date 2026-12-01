# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes the recomplauncher.json of an old-name copy (make-linux.sh, make-mac.sh; make-release.ps1 does the same for Windows).

RecompLauncher starts the first program in the list that is there, and its updates never remove a file its releases did not ship:
an install of the old-name copy can still hold an older Recompia launcher (the launcher's own update across the rename put one
there), so the copy's own launcher, under the old name, comes first. The rest of the file is game-build/release_b's as it is.

    python3 launcher/scripts/old-name-manifest.py <recomplauncher.json> <out>
"""
import json
import sys

src, out = sys.argv[1:3]
with open(src, encoding="utf-8") as f:
    manifest = json.load(f)
for part in ("start", "prepare"):
    if part in manifest:
        names = manifest[part]["program"]
        old = ["PokopiaLauncher" + n[len("Recompia"):] if n.startswith("Recompia") else n for n in names]
        manifest[part]["program"] = list(dict.fromkeys(old + names))
with open(out, "w", encoding="utf-8", newline="\n") as f:
    json.dump(manifest, f, indent=2, ensure_ascii=False)
    f.write("\n")
