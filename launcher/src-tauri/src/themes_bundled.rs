// SPDX-License-Identifier: GPL-3.0-or-later
//! The theme packs the launcher carries itself: community submissions built into the launcher (`launcher/src-tauri/community-themes/`),
//! offered beside the player's own packs as "Community" themes. They are ordinary packs (theme.json and its pictures, checked by
//! themes.rs like any other), written at start into a folder of their own beside the player's themes folder (`put_in_place`), so the
//! listing, the `theme-data` protocol and the icon and Steam art (branding.rs) all read them from disk exactly as a player's pack. The
//! player cannot remove them; a launcher without one of them removes its folder at the next start.
//!
//! Their folder names start with `community-`, so a key (`<pack folder>/<theme id>`) says which folder it lives in (themes.rs `root_of`).

use std::fs;
use std::path::Path;

use crate::fsutil::{self, AtomicFail};

/// One pack the launcher carries: its folder name and its files (name, bytes).
pub struct Bundled {
    pub folder: &'static str,
    files: &'static [(&'static str, &'static [u8])],
}

macro_rules! pack_file {
    ($folder:literal, $name:literal) => {
        ($name, include_bytes!(concat!("../community-themes/", $folder, "/", $name)) as &[u8])
    };
}

pub const PACKS: &[Bundled] = &[
    Bundled {
        folder: "community-cute-pastel",
        files: &[
            pack_file!("community-cute-pastel", "theme.json"),
            pack_file!("community-cute-pastel", "bg.webp"),
            pack_file!("community-cute-pastel", "logo.webp"),
            pack_file!("community-cute-pastel", "icon.png"),
        ],
    },
    Bundled {
        folder: "community-high-voltage",
        files: &[
            pack_file!("community-high-voltage", "theme.json"),
            pack_file!("community-high-voltage", "bg.webp"),
            pack_file!("community-high-voltage", "logo.webp"),
        ],
    },
];

/// The folder is one of the packs the launcher carries.
pub fn is_bundled(folder: &str) -> bool {
    PACKS.iter().any(|p| p.folder == folder)
}

/// Writes every carried pack into `root` (`<root>/<folder>/`): a file that is missing or differs is written whole (atomic), one the
/// same is left alone, so a start with nothing new writes nothing. A folder in `root` that is no carried pack (one an older launcher
/// carried) is removed. A failure is returned after the rest were tried; what was written stays usable.
pub fn put_in_place(root: &Path) -> Result<(), String> {
    let mut errors = Vec::new();
    for pack in PACKS {
        let dir = root.join(pack.folder);
        if let Err(e) = fs::create_dir_all(&dir) {
            errors.push(format!("cannot create {}: {e}", dir.display()));
            continue;
        }
        for (name, bytes) in pack.files {
            let path = dir.join(name);
            if fs::read(&path).is_ok_and(|have| have == *bytes) {
                continue;
            }
            if let Err(e) = fsutil::write_atomic(&path, bytes) {
                errors.push(match e {
                    AtomicFail::Write { tmp, error } => format!("cannot write {}: {error}", tmp.display()),
                    AtomicFail::Replace { error } => format!("cannot put {} in place: {error}", path.display()),
                });
            }
        }
    }
    for e in fs::read_dir(root).into_iter().flatten().flatten() {
        let name = e.file_name();
        if e.file_type().is_ok_and(|t| t.is_dir()) && !name.to_str().is_some_and(is_bundled) {
            let _ = fs::remove_dir_all(e.path());
        }
    }
    if errors.is_empty() { Ok(()) } else { Err(errors.join("; ")) }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn put_in_place_writes_each_pack_once_and_drops_a_folder_no_longer_carried() {
        let root = std::env::temp_dir().join(format!("pkp-themes-bundled-{}", std::process::id()));
        let _ = fs::remove_dir_all(&root);
        fs::create_dir_all(root.join("community-gone")).unwrap();
        put_in_place(&root).unwrap();
        for pack in PACKS {
            for (name, bytes) in pack.files {
                assert_eq!(fs::read(root.join(pack.folder).join(name)).unwrap(), *bytes, "{}/{name}", pack.folder);
            }
        }
        assert!(!root.join("community-gone").exists());
        // a changed file is put back; an unchanged one is not written again
        let theme = root.join(PACKS[0].folder).join("theme.json");
        fs::write(&theme, b"{}").unwrap();
        put_in_place(&root).unwrap();
        assert_eq!(fs::read(&theme).unwrap(), PACKS[0].files[0].1);
        let _ = fs::remove_dir_all(&root);
    }

    #[test]
    fn carried_folders_are_marked_community() {
        assert!(PACKS.iter().all(|p| p.folder.starts_with("community-")));
        assert!(is_bundled("community-cute-pastel") && !is_bundled("cute-pastel"));
    }
}
