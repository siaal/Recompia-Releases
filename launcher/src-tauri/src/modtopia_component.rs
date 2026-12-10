// SPDX-License-Identifier: GPL-3.0-or-later
//! Modtopia background-updated component (`Dittobyte/modtopia` latest GitHub Release).
//!
//! Each downloaded package holds `manifest.json`, `mappings/*.toml`, `hub/tags.json`, and (on Windows/Linux/macOS binary releases) the
//! shared library (`modtopia.dll`, `libmodtopia.so`, or `libmodtopia.dylib`). When `core_version` is at least as new as this launcher's
//! statically built-in core, activation updates `<game_dir>/modtopia/mappings/` (marked with `.managed` so embedded fallbacks do not
//! overwrite newer mappings) and, when `host_abi` matches `modtopia_ffi::HOST_ABI_VERSION`, stages the shared library + `runtime.json`
//! for the game runtime and hot-reloads the launcher's FFI dispatch table immediately.

use serde::{Deserialize, Serialize};
use std::cmp::Ordering;
use std::fs;
use std::path::{Path, PathBuf};

use crate::components::ComponentSpec;
use crate::modtopia_ffi::{self as ffi, HOST_ABI_VERSION};

const PLATFORM_ASSET_SUFFIX: &str = if cfg!(windows) {
    "-windows-x64.zip"
} else if cfg!(target_os = "macos") {
    "-macos-arm64.tar.gz"
} else {
    "-linux-x64.tar.gz"
};

/// The one place the Modtopia release mirror is named (a macro so the release URL can be built from it at compile time).
macro_rules! modtopia_repo {
    () => {
        "siaal/Modtopia-Releases"
    };
}

/// The release fork installs Modtopia only from this mirror, which builds upstream's releases from source: each release must be
/// immutable and attested by the mirror's own `.github/workflows/release.yml` (components.rs `verify_origin`).
pub const REPO: &str = modtopia_repo!();

pub static SPEC: ComponentSpec = ComponentSpec {
    id: "modtopia",
    name: "Modtopia",
    repo: REPO,
    latest_release_url: concat!("https://api.github.com/repos/", modtopia_repo!(), "/releases/latest"),
    asset_suffixes: &[PLATFORM_ASSET_SUFFIX, "-data.zip"],
    on_installed,
};

#[derive(Deserialize, Serialize, Clone, Debug, PartialEq)]
struct Manifest {
    #[serde(default)]
    tag: String,
    core_version: String,
    #[serde(default)]
    api_version: String,
    host_abi: u32,
    #[serde(default)]
    platform: String,
    #[serde(default)]
    library: Option<String>,
}

#[derive(Serialize, Deserialize, Clone, Debug, PartialEq)]
struct RuntimeMeta {
    tag: String,
    core_version: String,
    host_abi: u32,
    library: String,
}

fn plain_file_name(name: &str) -> bool {
    !name.is_empty() && !name.contains(['/', '\\', ':', '\0']) && name != "." && name != ".."
}

fn read_manifest(version_dir: &Path) -> Result<Manifest, String> {
    let path = version_dir.join("manifest.json");
    let raw = fs::read_to_string(&path).map_err(|e| format!("Cannot read {}: {e}", path.display()))?;
    serde_json::from_str(&raw).map_err(|e| format!("Invalid {}: {e}", path.display()))
}

fn safe_tag(tag: &str) -> String {
    crate::gh_product::safe_tag(tag)
}

fn copy_mappings_into_game(version_dir: &Path, game_dir: &Path, core_version: &str) -> Result<(), String> {
    let src_dir = version_dir.join("mappings");
    if !src_dir.is_dir() {
        return Err(format!("Modtopia package lacks {}", src_dir.display()));
    }
    let dst_dir = game_dir.join("modtopia").join("mappings");
    fs::create_dir_all(&dst_dir).map_err(|e| format!("Cannot create {}: {e}", dst_dir.display()))?;

    let mut copied = 0usize;
    let entries = fs::read_dir(&src_dir).map_err(|e| format!("Cannot read {}: {e}", src_dir.display()))?;
    for entry in entries.flatten() {
        let p = entry.path();
        if !p.is_file() || p.extension().and_then(|s| s.to_str()) != Some("toml") {
            continue;
        }
        let Some(name) = p.file_name().and_then(|n| n.to_str()) else { continue };
        let bytes = fs::read(&p).map_err(|e| format!("Cannot read {}: {e}", p.display()))?;
        let dst = dst_dir.join(name);
        if fs::read(&dst).ok().as_deref() != Some(bytes.as_slice()) {
            crate::fsutil::write_atomic(&dst, &bytes).map_err(|_| format!("Cannot write {}", dst.display()))?;
        }
        copied += 1;
    }
    if copied == 0 {
        return Err(format!("No .toml mappings in {}", src_dir.display()));
    }
    crate::fsutil::write_atomic(&dst_dir.join(".managed"), format!("{core_version}\n").as_bytes())
        .map_err(|_| "Cannot mark managed mappings".to_string())?;
    Ok(())
}

fn prune_game_versions(modtopia_dir: &Path, keep_tag_dir: &str) {
    let versions = modtopia_dir.join("versions");
    let Ok(entries) = fs::read_dir(versions) else { return };
    for entry in entries.flatten() {
        let p = entry.path();
        if p.file_name().and_then(|n| n.to_str()) == Some(keep_tag_dir) {
            continue;
        }
        let _ = fs::remove_dir_all(p);
    }
}

fn install_runtime_library(version_dir: &Path, game_dir: &Path, manifest: &Manifest, tag: &str) -> Result<bool, String> {
    let modtopia_dir = game_dir.join("modtopia");
    let runtime_json = modtopia_dir.join("runtime.json");

    let expected = ffi::shared_library_name();
    let Some(lib_name) = manifest.library.as_deref() else {
        let _ = fs::remove_file(&runtime_json);
        return Ok(false);
    };
    if manifest.host_abi != HOST_ABI_VERSION || !plain_file_name(lib_name) || lib_name != expected {
        let _ = fs::remove_file(&runtime_json);
        return Ok(false);
    }

    let src_lib = version_dir.join(lib_name);
    if !src_lib.is_file() {
        return Err(format!("Manifest names {lib_name}, which is missing in {}", version_dir.display()));
    }

    let loaded_ver = ffi::reload_dynamic(version_dir)?;
    let bytes = fs::read(&src_lib).map_err(|e| format!("Cannot read {}: {e}", src_lib.display()))?;
    let tag_dir = safe_tag(tag);
    let dst_dir = modtopia_dir.join("versions").join(&tag_dir);
    fs::create_dir_all(&dst_dir).map_err(|e| format!("Cannot create {}: {e}", dst_dir.display()))?;
    let dst_lib = dst_dir.join(lib_name);
    if fs::read(&dst_lib).ok().as_deref() != Some(bytes.as_slice()) {
        crate::fsutil::write_atomic(&dst_lib, &bytes).map_err(|_| format!("Cannot write {}", dst_lib.display()))?;
    }
    #[cfg(unix)]
    {
        use std::os::unix::fs::PermissionsExt;
        let _ = fs::set_permissions(&dst_lib, fs::Permissions::from_mode(0o755));
    }

    let meta = RuntimeMeta {
        tag: tag.into(),
        core_version: loaded_ver,
        host_abi: HOST_ABI_VERSION,
        library: format!("versions/{tag_dir}/{lib_name}"),
    };
    let meta_json = serde_json::to_string_pretty(&meta).map_err(|e| e.to_string())?;
    crate::fsutil::write_atomic(&runtime_json, format!("{meta_json}\n").as_bytes())
        .map_err(|_| format!("Cannot write {}", runtime_json.display()))?;
    prune_game_versions(&modtopia_dir, &tag_dir);
    Ok(true)
}

/// Activates `version_dir` into `game_dir` without refreshing the hook plan (used both on install and when switching game folders).
pub fn activate_in_game_dir(version_dir: &Path, game_dir: &Path, tag: &str) -> Result<bool, String> {
    let manifest = read_manifest(version_dir)?;
    if ffi::version_compare(&manifest.core_version, ffi::builtin_core_version()) == Ordering::Less {
        return Ok(false);
    }
    copy_mappings_into_game(version_dir, game_dir, &manifest.core_version)?;
    install_runtime_library(version_dir, game_dir, &manifest, tag)?;
    Ok(true)
}

/// Syncs any active downloaded Modtopia component into `game_dir`; returns `true` when newer-or-equal managed files are active.
pub fn sync_to_game_dir(game_dir: &Path) -> bool {
    let Some(root) = crate::components::component_root(&SPEC) else { return false };
    let Some((version_dir, rec)) = crate::components::active_version_dir(&root) else { return false };
    match activate_in_game_dir(&version_dir, game_dir, &rec.tag) {
        Ok(active) => active,
        Err(e) => {
            eprintln!("modtopia_component sync failed: {e}");
            false
        }
    }
}

fn on_installed(version_dir: &Path, game_dir: &Path, tag: &str) -> Result<(), String> {
    if !activate_in_game_dir(version_dir, game_dir, tag)? {
        return Ok(());
    }
    if game_dir.join("mods").is_dir() {
        // Recompute the hook plan with the new core/mappings using direct embedded fallback check to avoid recursive activation.
        if let Err(e) = crate::mods::refresh_plan_without_component_sync(game_dir) {
            eprintln!("modtopia_component: could not refresh hook plan: {e}");
        }
    }
    Ok(())
}

#[allow(dead_code)]
pub fn installed_version_dir() -> Option<PathBuf> {
    let root = crate::components::component_root(&SPEC)?;
    crate::components::active_version_dir(&root).map(|(dir, _)| dir)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp_dir(name: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("recompia-mtcomp-{name}-{}", std::process::id()));
        let _ = fs::remove_dir_all(&dir);
        fs::create_dir_all(&dir).unwrap();
        dir
    }

    #[test]
    fn skips_older_component_than_builtin_core() {
        let pkg = temp_dir("older-pkg");
        let game = temp_dir("older-game");
        fs::create_dir_all(pkg.join("mappings")).unwrap();
        fs::write(pkg.join("mappings/2.0.1.toml"), b"# stale\n").unwrap();
        fs::write(
            pkg.join("manifest.json"),
            r#"{"tag":"v0.0.1","core_version":"0.0.1","api_version":"0.7","host_abi":1,"platform":"data","library":null}"#,
        )
        .unwrap();

        let applied = activate_in_game_dir(&pkg, &game, "v0.0.1").unwrap();
        assert!(!applied);
        assert!(!game.join("modtopia/mappings/2.0.1.toml").exists());

        let _ = fs::remove_dir_all(pkg);
        let _ = fs::remove_dir_all(game);
    }

    #[test]
    fn data_component_writes_managed_mappings_without_touching_runtime_json() {
        let pkg = temp_dir("data-pkg");
        let game = temp_dir("data-game");
        fs::create_dir_all(pkg.join("mappings")).unwrap();
        fs::write(pkg.join("mappings/2.0.1.toml"), b"# newer map\ngame = \"2.0.1\"\n").unwrap();
        fs::write(
            pkg.join("manifest.json"),
            r#"{"tag":"v99.0.0","core_version":"99.0.0","api_version":"0.99","host_abi":1,"platform":"data","library":null}"#,
        )
        .unwrap();

        let applied = activate_in_game_dir(&pkg, &game, "v99.0.0").unwrap();
        assert!(applied);
        assert_eq!(fs::read_to_string(game.join("modtopia/mappings/2.0.1.toml")).unwrap(), "# newer map\ngame = \"2.0.1\"\n");
        assert_eq!(fs::read_to_string(game.join("modtopia/mappings/.managed")).unwrap().trim(), "99.0.0");
        assert!(!game.join("modtopia/runtime.json").exists());

        // write_embedded_mappings respects newer `.managed` and preserves downloaded 2.0.1.toml while filling any missing mapping.
        crate::mods::write_embedded_mappings(&game).unwrap();
        assert_eq!(fs::read_to_string(game.join("modtopia/mappings/2.0.1.toml")).unwrap(), "# newer map\ngame = \"2.0.1\"\n");
        assert!(game.join("modtopia/mappings/1.0.5.toml").is_file());

        let _ = fs::remove_dir_all(pkg);
        let _ = fs::remove_dir_all(game);
    }

    #[test]
    fn incompatible_abi_library_clears_stale_runtime_json_and_keeps_mappings() {
        let pkg = temp_dir("abi-pkg");
        let game = temp_dir("abi-game");
        fs::create_dir_all(pkg.join("mappings")).unwrap();
        fs::create_dir_all(game.join("modtopia")).unwrap();
        fs::write(game.join("modtopia/runtime.json"), b"{}").unwrap();
        fs::write(pkg.join("mappings/2.0.1.toml"), b"game = \"2.0.1\"\n").unwrap();
        fs::write(
            pkg.join("manifest.json"),
            r#"{"tag":"v99.0.0","core_version":"99.0.0","api_version":"1.0","host_abi":999,"platform":"windows-x64","library":"modtopia.dll"}"#,
        )
        .unwrap();

        let applied = activate_in_game_dir(&pkg, &game, "v99.0.0").unwrap();
        assert!(applied);
        assert!(game.join("modtopia/mappings/.managed").is_file());
        assert!(!game.join("modtopia/runtime.json").exists());

        let _ = fs::remove_dir_all(pkg);
        let _ = fs::remove_dir_all(game);
    }
}
