#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# The release fork's guards (FORK.md): checks that a commit still builds releases the way the fork promises, so that a merge from
# upstream, even one without conflicts, cannot quietly undo it. Fails on the first broken guard, with what to look at.
#
#   tools/fork/check-guards.sh <commit> <fork owner/name>
#
# Guards:
# - release.yml downloads no earlier release of this project (no base package); `gh release download` only from ALLOWED_DOWNLOADS
# - release.yml fetches the Windows tools with fetch-windows-tools.ps1, and make-release.ps1 takes no base package
# - release.yml publishes once, after every package job, and adds nothing to a published release
# - release.yml uploads every file SHA256SUMS.txt lists and checks they are all there before publishing
# - release.yml creates releases as drafts and attests them with attest-build-provenance at the commit the launcher was checked with
# - the launcher updates from the fork (releases.rs REPO) and verifies the attestation before installing (update.rs, attest.rs)
# - Zonith's setup is downloaded only from an immutable release whose attestation verifies (zonith.rs, zonith_cmds.rs)
# - Crest is off (crest.rs SUPPORTED, games.js), and nothing downloads from upstream's releases
# - Modtopia's background updates come only from the fork owner's Modtopia-Releases mirror, from an immutable release whose
#   attestation verifies, and no copy that was not verified against it is activated (modtopia_component.rs, components.rs)
# - the Android app updates from the fork (Releases.kt REPO) only to an APK signed with its own key (Updater.kt), and a published
#   APK is never debug-signed (release.yml)
set -euo pipefail

rev=${1:?usage: check-guards.sh <commit> <fork owner/name>}
fork=${2:?usage: check-guards.sh <commit> <fork owner/name>}
# third-party projects release.yml may download release assets from (checked by SHA-256 in the workflow)
ALLOWED_DOWNLOADS=("libsdl-org/SDL" "facebook/zstd")
ATTEST_PIN="actions/attest-build-provenance@4d101475d8b20a2381f78447822ac1eab6504dd8"

fail() {
    echo "guards.fail $rev: $1" >&2
    exit 1
}
file() {
    git show "$rev:$1" 2>/dev/null || fail "$1 is missing"
}

wf=$(file .github/workflows/release.yml)
mr=$(file game-build/scripts/make-release.ps1)
rel=$(file launcher/src-tauri/src/releases.rs)
upd=$(file launcher/src-tauri/src/update.rs)
att=$(file launcher/src-tauri/src/attest.rs)
# without whitespace, so rustfmt's line breaks do not matter
zon=$(file launcher/src-tauri/src/zonith.rs | tr -d ' \t\r\n')
zcmd=$(file launcher/src-tauri/src/zonith_cmds.rs | tr -d ' \t\r\n')
file game-build/scripts/fetch-windows-tools.ps1 >/dev/null
android=game-build/android/app/src/main/java/org/recompia/pkp/update
apk_rel=$(file "$android/Releases.kt")
apk_upd=$(file "$android/Updater.kt")

# no earlier release of this project as a base
if grep -niE 'dittobyte|featurejosh|BASE_RELEASE|BASE_REPO' <<<"$wf"; then
    fail "release.yml names upstream or a base release (lines above): the fork's packages are built from scratch"
fi
while IFS= read -r line; do
    repo=$(grep -oE '(-R|--repo)[ =]+[^ ]+' <<<"$line" | head -1 | sed -E 's/^(-R|--repo)[ =]+//' || true)
    ok=false
    for a in "${ALLOWED_DOWNLOADS[@]}"; do [ "$repo" = "$a" ] && ok=true; done
    if [ "$ok" != true ]; then
        echo "$line" >&2
        fail "release.yml downloads a release from '${repo:-this repository}': only ${ALLOWED_DOWNLOADS[*]} are allowed (check-guards.sh ALLOWED_DOWNLOADS)"
    fi
done < <(grep -E 'gh release download' <<<"$wf" || true)
grep -q 'fetch-windows-tools.ps1' <<<"$wf" || fail "release.yml no longer fetches the Windows tools with fetch-windows-tools.ps1"
grep -qE '[$]Base\b|-Base\b' <<<"$mr$wf" && fail "make-release.ps1 or release.yml takes a base package (-Base) again"

# drafts until complete, and attested with the action the launcher's verifier was checked against
grep -qE 'gh release create .*--draft' <<<"$wf" || fail "release.yml no longer creates the release as a draft"
grep -qF "$ATTEST_PIN" <<<"$wf" || fail "release.yml no longer attests with $ATTEST_PIN"
# One publish with every platform: an immutable release takes no archive or new SHA256SUMS.txt after it is published (upstream
# publishes after Windows and Linux x64 and adds the rest with add-* jobs and release-sums.sh, which git can merge in without a conflict)
pub_needs=$(sed -n '/^  publish:/,/^    steps:/p' <<<"$wf" | grep -E '^    needs:' || true)
for j in windows-package linux-package linux-arm64-package macos-package android-apk sources; do
    grep -qE "[[ ,]${j}[],]" <<<"$pub_needs" || fail "release.yml publish no longer waits for $j (needs: ${pub_needs:-none}): it would publish an incomplete immutable release"
done
grep -qE '^[^#]*scripts/release-sums\.sh|^  add-[a-z0-9-]+:' <<<"$wf" && fail "release.yml adds archives after publishing (add-* jobs or release-sums.sh): an immutable release refuses them"
# Upload sends exactly what Checksums listed, and checks it is all there before Publish locks the release (v0.19.0 shipped no APK)
grep -qF 'mapfile -t archives < <(sed -E' <<<"$wf" || fail "release.yml Upload no longer takes its files from SHA256SUMS.txt"
grep -qF '::error::not on the release:' <<<"$wf" || fail "release.yml no longer checks every file is on the release before publishing"

# the launcher: the fork's releases, verified
repo=$(grep -oE '^pub const REPO: &str = "[^"]+"' <<<"$rel" | sed -E 's/.*"([^"]+)"/\1/' || true)
lower() { tr '[:upper:]' '[:lower:]' <<<"$1"; }
[ "$(lower "$repo")" = "$(lower "$fork")" ] || fail "the launcher updates from '${repo:-?}' (releases.rs REPO), not the fork $fork"
grep -qF 'verify_origin(t, &want' <<<"$upd" || fail "update.rs no longer verifies the release before downloading it"
grep -qF 'pub fn verify_release' <<<"$att" || fail "attest.rs no longer has verify_release"

# Zonith, the launcher's second download: the same proof before its setup is fetched
grep -qF 'pubfnverify_origin' <<<"$zon" || fail "zonith.rs no longer has verify_origin"
grep -qF 'if!l.immutable' <<<"$zon" || fail "zonith.rs verify_origin no longer refuses a release that is not immutable"
grep -qF 'zonith::verify_origin(l,|sum|crate::attest::verify_release(&agent,zonith::REPO' <<<"$zcmd" ||
    fail "zonith_cmds.rs no longer verifies the Zonith setup's attestation before downloading it"
grep -qF 'RELEASES_URL:&str=concat!("https://api.github.com/repos/",zonith_repo!()' <<<"$zon" ||
    fail "zonith.rs RELEASES_URL is no longer the attested repository's (zonith_repo!)"

# No other game installed from upstream's releases: Crest stays off (its releases are neither immutable nor attested), and a game
# upstream adds later that downloads from its own releases stops the sync here until the fork decides about it
if git cat-file -e "$rev:launcher/src-tauri/src/crest.rs" 2>/dev/null; then
    grep -qE '^pub const SUPPORTED: bool = false;' <<<"$(file launcher/src-tauri/src/crest.rs)" || fail "crest.rs SUPPORTED is no longer false: the launcher would download Crest from upstream's releases"
    grep -qE "^ *id: 'crest'" <<<"$(file launcher/src/games.js)" && fail "games.js shows Crest again"
fi
# Modtopia's background updates (components.rs): only from the fork owner's mirror, checked before the download, and only a
# download verified against it is activated
if git cat-file -e "$rev:launcher/src-tauri/src/components.rs" 2>/dev/null; then
    comp=$(file launcher/src-tauri/src/components.rs | tr -d ' \t\r\n')
    modc=$(file launcher/src-tauri/src/modtopia_component.rs)
    mirror=$(grep -A2 '^macro_rules! modtopia_repo' <<<"$modc" | grep -oE '"[^"]+"' | tr -d '"' || true)
    [ "$(lower "$mirror")" = "$(lower "${fork%%/*}/Modtopia-Releases")" ] ||
        fail "Modtopia updates from '${mirror:-?}' (modtopia_component.rs modtopia_repo!), not ${fork%%/*}/Modtopia-Releases"
    grep -qF 'latest_release_url:concat!("https://api.github.com/repos/",modtopia_repo!()' <<<"$(tr -d ' \t\r\n' <<<"$modc")" ||
        fail "modtopia_component.rs latest_release_url is no longer the mirror's (modtopia_repo!)"
    grep -qF 'verify_origin(spec,&picked,|sum|crate::attest::verify_release(&agent,spec.repo' <<<"$comp" ||
        fail "components.rs no longer verifies a component's attestation before downloading it"
    grep -qF 'if!l.immutable' <<<"$comp" || fail "components.rs verify_origin no longer refuses a release that is not immutable"
    grep -qF 's.repo.eq_ignore_ascii_case(&rec.origin)' <<<"$comp" ||
        fail "components.rs would activate a component download that was not verified against its repository"
fi
upstream_dl=$(git grep -n -iE 'api\.github\.com/repos/dittobyte/[^/"]+/releases' "$rev" -- 'launcher/src-tauri/src/*.rs' 'launcher/src/*.js' |
    grep -vE "^$rev:launcher/src-tauri/src/crest\.rs:" || true)
[ -z "$upstream_dl" ] || fail "the launcher downloads from upstream's releases: ${upstream_dl#"$rev:"}"

# Android: the fork's releases, signed with the fork's key
repo=$(grep -oE '^ *const val REPO = "[^"]+"' <<<"$apk_rel" | sed -E 's/.*"([^"]+)"/\1/' || true)
[ "$(lower "$repo")" = "$(lower "$fork")" ] || fail "the Android app updates from '${repo:-?}' (Releases.kt REPO), not the fork $fork"
grep -qF 'apkContentsSigners' <<<"$apk_upd" || fail "Updater.kt no longer checks the update's signing key against the installed app's"
grep -qF 'a published APK is never signed with the debug key' <<<"$wf" ||
    fail "release.yml no longer refuses to publish an APK without the fork's signing secrets"

echo "guards.ok $rev"
