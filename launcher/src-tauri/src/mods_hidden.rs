// SPDX-License-Identifier: GPL-3.0-or-later
//! The mods Recompia never shows, even when the community mod hub lists them (for legal reasons). The hub lists every submission
//! without review (mods_catalog.rs), so this list is the launcher's own say: an entry it names is dropped where the hub's list is read
//! (`mods_catalog::parse`), so Browse, Install, the update by itself and ratings never see it. A mod already in the mods folder stays
//! the player's (the Installed tab lists the folder, not the hub).
//!
//! An entry names a hub repo (`owner/name`, compared without case: every mod it lists) or a mod id (the package's own, exact).

/// Hub repos whose every listing is hidden.
const REPOS: &[&str] = &[];

/// Mod ids that are hidden whichever repo lists them.
pub(crate) const IDS: &[&str] = &[
    "pokemon_voice_library", // third-party voice clips
];

/// Whether the hub's entry for `repo` with mod id `id` ("" while it has no release) is one Recompia never shows.
pub fn hidden(repo: &str, id: &str) -> bool {
    named(REPOS, IDS, repo, id)
}

fn named(repos: &[&str], ids: &[&str], repo: &str, id: &str) -> bool {
    repos.iter().any(|r| r.eq_ignore_ascii_case(repo)) || (!id.is_empty() && ids.contains(&id))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_listed_id_is_hidden_from_any_repo_and_nothing_else_is() {
        assert!(hidden("someone/voices", IDS[0]) && hidden("Other/Repo", IDS[0]));
        assert!(!hidden("someone/voices", "auto_run") && !hidden("someone/voices", ""));
    }

    #[test]
    fn a_listed_repo_hides_every_mod_it_lists_whatever_its_case() {
        let repos = ["Someone/Voices"];
        assert!(named(&repos, &[], "someone/voices", "a") && named(&repos, &[], "SOMEONE/VOICES", ""));
        assert!(!named(&repos, &[], "someone/voices2", "a") && !named(&repos, &[], "other/voices", "a"));
    }
}
