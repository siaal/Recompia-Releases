// SPDX-License-Identifier: GPL-3.0-or-later
//! Which co-op flight recordings (`flight/*.cofr`, written by the game next to pkp.log) go into the bug report bundle (logbundle.rs):
//! the newest `MAX_FILES` that were written in the last `MAX_AGE`, whole files, `MAX_TOTAL` bytes at most.
//!
//! They are binary and go in as they are, not through `redact`: the game writes the messages that carry names, member keys or save
//! bytes as type and size only (nxrt/coop_flight.h redact_types), the others cut at 512 bytes.

use std::fs;
use std::path::{Path, PathBuf};
use std::time::{Duration, SystemTime};

/// The folder in the game folder, and the file extension in it.
pub const DIR: &str = "flight";
const EXT: &str = "cofr";
pub const MAX_FILES: usize = 4;
pub const MAX_AGE: Duration = Duration::from_secs(24 * 60 * 60);
pub const MAX_TOTAL: u64 = 32 << 20;

/// The recordings of `game_dir` the bundle takes at `now`, newest first. A file that would take the total past `MAX_TOTAL` ends the list
/// (older ones do not jump over it).
pub fn pick(game_dir: &Path, now: SystemTime) -> Vec<PathBuf> {
    let Ok(rd) = fs::read_dir(game_dir.join(DIR)) else { return Vec::new() };
    let mut found: Vec<(SystemTime, u64, PathBuf)> = rd
        .filter_map(|e| {
            let e = e.ok()?;
            let path = e.path();
            if !path.extension().is_some_and(|x| x.eq_ignore_ascii_case(EXT)) {
                return None;
            }
            let md = e.metadata().ok().filter(|m| m.is_file())?;
            let at = md.modified().ok()?;
            // a clock that went back leaves a file dated ahead: it counts as just written
            (now.duration_since(at).unwrap_or_default() <= MAX_AGE).then_some((at, md.len(), path))
        })
        .collect();
    found.sort_by(|a, b| b.0.cmp(&a.0).then_with(|| b.2.cmp(&a.2)));
    let mut total = 0u64;
    let mut out = Vec::new();
    for (_, len, path) in found.into_iter().take(MAX_FILES) {
        total += len;
        if total > MAX_TOTAL {
            break;
        }
        out.push(path);
    }
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("pkp-logbundle-flight-{}-{}", tag, std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(d.join(DIR)).unwrap();
        d
    }

    /// A recording `name` of `len` bytes written `age` before `now`.
    fn put(game: &Path, name: &str, len: usize, now: SystemTime, age: Duration) {
        let f = fs::File::create(game.join(DIR).join(name)).unwrap();
        f.set_len(len as u64).unwrap();
        f.set_modified(now - age).unwrap();
    }

    fn names(v: &[PathBuf]) -> Vec<String> {
        v.iter().map(|p| p.file_name().unwrap().to_string_lossy().into_owned()).collect()
    }

    #[test]
    fn the_newest_four_of_the_last_day_are_picked() {
        let game = temp("count");
        let now = SystemTime::now();
        let h = |n: u64| Duration::from_secs(n * 3600);
        for (i, age) in [h(5), h(1), h(23), h(3), h(2), h(25)].into_iter().enumerate() {
            put(&game, &format!("f{}.cofr", i), 10, now, age);
        }
        put(&game, "newest.txt", 10, now, Duration::ZERO);
        put(&game, "UPPER.COFR", 10, now, h(4));
        assert_eq!(names(&pick(&game, now)), ["f1.cofr", "f4.cofr", "f3.cofr", "UPPER.COFR"]);
        let _ = fs::remove_dir_all(&game);
    }

    #[test]
    fn a_day_old_is_in_and_a_second_more_is_out() {
        let game = temp("age");
        let now = SystemTime::now();
        put(&game, "edge.cofr", 10, now, MAX_AGE);
        put(&game, "late.cofr", 10, now, MAX_AGE + Duration::from_secs(1));
        assert_eq!(names(&pick(&game, now)), ["edge.cofr"]);
        let _ = fs::remove_dir_all(&game);
    }

    #[test]
    fn the_total_is_capped_and_a_file_past_it_ends_the_list() {
        let game = temp("cap");
        let now = SystemTime::now();
        let mb = 1 << 20;
        put(&game, "a.cofr", 20 * mb, now, Duration::from_secs(10));
        put(&game, "b.cofr", 12 * mb, now, Duration::from_secs(20));
        put(&game, "c.cofr", 1, now, Duration::from_secs(30));
        // 20 + 12 = 32 MiB fits exactly, the next byte does not
        assert_eq!(names(&pick(&game, now)), ["a.cofr", "b.cofr"]);
        put(&game, "b.cofr", 12 * mb + 1, now, Duration::from_secs(20));
        assert_eq!(names(&pick(&game, now)), ["a.cofr"]);
        put(&game, "a.cofr", 33 * mb, now, Duration::from_secs(10));
        assert!(pick(&game, now).is_empty(), "a recording over the cap is left out, and the older ones do not jump over it");
        let _ = fs::remove_dir_all(&game);
    }

    #[test]
    fn nothing_is_picked_without_a_folder_and_a_file_dated_ahead_counts_as_new() {
        let none = std::env::temp_dir().join(format!("pkp-logbundle-flight-none-{}", std::process::id()));
        assert!(pick(&none, SystemTime::now()).is_empty());
        let game = temp("future");
        let now = SystemTime::now();
        put(&game, "ahead.cofr", 10, now + Duration::from_secs(3600), Duration::ZERO);
        assert_eq!(names(&pick(&game, now)), ["ahead.cofr"]);
        let _ = fs::remove_dir_all(&game);
    }
}