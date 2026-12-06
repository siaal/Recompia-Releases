// SPDX-License-Identifier: GPL-3.0-or-later
//! This PC's random id for mod ratings (ratings.rs): a UUID v4 made once and kept in `machine-id` of the launcher's per-user settings
//! folder, the one launcher.json lives in (config.rs: `dirs::config_dir()` + the app identifier, so `%APPDATA%\org.pkp-recomp.launcher`
//! on Windows, `$XDG_CONFIG_HOME` or `~/.config` on Linux, `~/Library/Application Support` on macOS). Every install on the PC shares that
//! folder, so they rate as one voter; an install RecompLauncher keeps (RECOMPLAUNCHER_DATA) still uses the shared folder for this.
//! It is used for nothing but ratings and says nothing about the PC: it is random. A file that does not hold a v4 UUID (cut off, edited)
//! is replaced by a new one.

use std::path::{Path, PathBuf};

const FILE: &str = "machine-id";

/// The shared per-user folder of the launcher's settings.
fn folder() -> Result<PathBuf, String> {
    dirs::config_dir().map(|d| d.join(crate::config::APP_IDENTIFIER)).ok_or_else(|| "The launcher settings folder could not be found.".to_string())
}

/// This PC's id, made the first time it is asked for.
pub fn get() -> Result<String, String> {
    get_in(&folder()?)
}

/// The id kept in `dir`, or a new one written there when it has none that reads.
pub fn get_in(dir: &Path) -> Result<String, String> {
    let path = dir.join(FILE);
    if let Ok(text) = std::fs::read_to_string(&path) {
        let kept = text.trim();
        if is_v4(kept) {
            return Ok(kept.to_ascii_lowercase());
        }
        eprintln!("ratings: {} does not hold an id, a new one is made", path.display());
    }
    let id = new_v4()?;
    std::fs::create_dir_all(dir).map_err(|e| format!("Cannot create {}: {e}", dir.display()))?;
    crate::settings::write_atomic(&path, &format!("{id}\n"))?;
    Ok(id)
}

fn new_v4() -> Result<String, String> {
    let mut b = [0u8; 16];
    pokopia_relay::random::os_random(&mut b).map_err(|e| format!("Cannot make a random id: {e}"))?;
    b[6] = (b[6] & 0x0f) | 0x40; // version 4
    b[8] = (b[8] & 0x3f) | 0x80; // RFC 4122 variant
    let h: String = b.iter().map(|x| format!("{x:02x}")).collect();
    Ok(format!("{}-{}-{}-{}-{}", &h[..8], &h[8..12], &h[12..16], &h[16..20], &h[20..]))
}

/// `xxxxxxxx-xxxx-4xxx-[89ab]xxx-xxxxxxxxxxxx` in hex digits.
pub fn is_v4(s: &str) -> bool {
    let b = s.as_bytes();
    b.len() == 36
        && b.iter().enumerate().all(|(i, c)| if matches!(i, 8 | 13 | 18 | 23) { *c == b'-' } else { c.is_ascii_hexdigit() })
        && b[14] == b'4'
        && matches!(b[19].to_ascii_lowercase(), b'8' | b'9' | b'a' | b'b')
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp(tag: &str) -> PathBuf {
        let dir = std::env::temp_dir().join(format!("recompia-machine-id-{tag}-{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        dir
    }

    #[test]
    fn made_once_then_reused() {
        let dir = temp("once");
        let first = get_in(&dir).unwrap();
        assert!(is_v4(&first), "{first}");
        assert_eq!(std::fs::read_to_string(dir.join(FILE)).unwrap().trim(), first);
        assert_eq!(get_in(&dir).unwrap(), first, "a second ask reads the same id");
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn a_file_that_holds_no_id_is_replaced() {
        let dir = temp("corrupt");
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join(FILE), "not an id").unwrap();
        let id = get_in(&dir).unwrap();
        assert!(is_v4(&id));
        assert_eq!(get_in(&dir).unwrap(), id, "the new one is kept");
        std::fs::write(dir.join(FILE), &id[..20]).unwrap();
        assert_ne!(get_in(&dir).unwrap(), id, "a cut-off file counts as none");
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn new_ids_are_v4_and_differ() {
        let (a, b) = (new_v4().unwrap(), new_v4().unwrap());
        assert!(is_v4(&a) && is_v4(&b) && a != b);
        assert!(is_v4("123e4567-e89b-42d3-a456-426614174000"));
        for bad in ["", "123e4567-e89b-12d3-a456-426614174000", "123e4567-e89b-42d3-c456-426614174000", "123e4567e89b42d3a456426614174000", "123e4567-e89b-42d3-a456-42661417400g"] {
            assert!(!is_v4(bad), "{bad}");
        }
    }
}
