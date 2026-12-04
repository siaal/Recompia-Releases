// SPDX-License-Identifier: GPL-3.0-or-later
//! The save editor on a co-op save (saveedit.rs has the files and the swap). Only the next session's host edits one
//! (coop_save::host_of; in a split screen save that is always this PC): what it edits is what every visitor gets when they join.
//!
//!   - the world: the host's copy of `account/<key>/` is the group's. Its game stamps changed files above every copy at the next session
//!     and sends them to each member (runtime pkp_coop_savecopy.cpp), so an edit reaches every visitor the way a save point does. The
//!     host's own CMNDAT (its coins, look, skills) is its own; a visitor's CMNDAT is on the visitor's PC and is not edited here.
//!   - the bags: in co-op a player's items are not the save's own inventory but a bag record (runtime pkp_coop_bags.cpp,
//!     pkp_coop_bags_store.cpp: `bags/<member id>.bin`, "CBAG", u8 format 1, u64 sequence, 130 x 16 bytes, the item at +8). The host
//!     keeps every member's, and writes its own into its bag at session start. When two copies meet the higher sequence wins: a member's
//!     first record of a session is answered with the host's copy when that is newer, and the member writes it into its bag. So an
//!     edited record gets a sequence above any copy a member can hold (edit_seq), and the member's next join takes it.
//!
//! The game must be closed (the caller checks). Before a write, the world and the bags as they were are copied to
//! `edit-backups/<time>/` in the co-op folder (the last KEEP_COPIES are kept).

use std::fs;
use std::path::{Path, PathBuf};

use serde::Serialize;

use crate::coop::{self, Profile};
use crate::coop_save::{self, Role};
use crate::saveedit::{self, Bag, Opened, SaveFile, Written};
use crate::saveimport::{is_save_folder, target_key};

const BAGS: &str = "bags";
const BACKUPS: &str = "edit-backups";
const KEEP_COPIES: usize = 5;
// the record's form (pkp_coop_bags_store.cpp): head, then 130 slots of 16 bytes whose first 8 are always 0
const BAG_MAGIC: &[u8; 4] = b"CBAG";
const BAG_FORMAT: u8 = 1;
const BAG_HEAD: usize = 13;
const BAG_SLOTS: usize = 130;
const BAG_SLOT: usize = 16;
const BAG_PAYLOAD: usize = 8;
const BAG_BYTES: usize = BAG_HEAD + BAG_SLOTS * BAG_SLOT;

/// A co-op save the editor can offer, and whether this PC may edit it.
#[derive(Serialize, Debug)]
pub struct Target {
    pub id: String,
    pub name: String,
    /// this PC hosts the next session, so it may edit the save
    pub host: bool,
    /// who hosts the next session (a member's name)
    pub host_name: String,
}

pub fn targets(game_dir: &Path) -> Vec<Target> {
    let root = coop::root_of(game_dir);
    coop::list(&root)
        .into_iter()
        .map(|p| {
            let c = coop_save::host_of(&root, &p);
            let host_name = p.member(&c.host).map_or_else(|| c.host.clone(), |m| m.name.clone());
            Target { id: p.id.clone(), name: p.name.clone(), host: c.role == Role::Host, host_name }
        })
        .collect()
}

/// The co-op save `id` as this PC's host may edit it: its folder, its account save folder and its profile.
struct Save {
    dir: PathBuf,
    key: String,
    profile: Profile,
}

/// `root`: the co-op saves' folder (coop::root_of).
fn open(root: &Path, id: &str) -> Result<Save, String> {
    let profile = coop::get(root, id)?;
    let choice = coop_save::host_of(root, &profile);
    if choice.role != Role::Host {
        let host = profile.member(&choice.host).map_or(choice.host.as_str(), |m| m.name.as_str());
        return Err(format!(
            "Only the host edits a co-op save, and {} hosts the next session of {}. Edit it on that PC: the others get the changes when they join.",
            host, profile.name
        ));
    }
    let dir = coop_save::folder_of(root, &profile.id);
    let key = target_key(&dir, &profile.account_uid);
    if !is_save_folder(&dir.join("account").join(&key)) {
        return Err("This co-op save has no world yet. Play a session of it first, then try again.".into());
    }
    Ok(Save { dir, key, profile })
}

/// `bags/<member id>.bin`: the member ids are 32 hex digits, the runtime names the file in lower case.
fn bag_path(member: &str) -> String {
    format!("{}/{}.bin", BAGS, member.to_ascii_lowercase())
}

fn is_bag(b: &[u8]) -> bool {
    b.len() == BAG_BYTES && &b[..4] == BAG_MAGIC && b[4] == BAG_FORMAT
}

fn seq_of(b: &[u8]) -> u64 {
    u64::from_le_bytes(b[5..13].try_into().unwrap())
}

/// The sequence an edited record takes: above any copy a member can hold. A member's copy counts up by one per change from the last
/// copy it took, so it never reaches the next 2^32 step. ponytail: a member would need 2^32 bag changes between two edits to outbid one.
fn edit_seq(old: u64) -> u64 {
    ((old >> 32) + 1) << 32
}

/// The members whose bag record the host keeps, in member order, with their record's bytes.
fn bags(s: &Save) -> Vec<(Bag, Vec<u8>)> {
    s.profile
        .members
        .iter()
        .filter_map(|m| {
            let path = bag_path(&m.id);
            let bytes = fs::read(s.dir.join(&path)).ok().filter(|b| is_bag(b))?;
            let name = if m.id.eq_ignore_ascii_case(&s.profile.me) { format!("{} (host)", m.name) } else { m.name.clone() };
            Some((Bag { path, name }, bytes))
        })
        .collect()
}

pub fn read(game_dir: &Path, id: &str) -> Result<Opened, String> {
    read_at(&coop::root_of(game_dir), id)
}

fn read_at(root: &Path, id: &str) -> Result<Opened, String> {
    let s = open(root, id)?;
    let mut files = saveedit::read_parts(&s.dir.join("account").join(&s.key))?;
    let mut out = Vec::new();
    for (bag, bytes) in bags(&s) {
        files.push(saveedit::file(bag.path.clone(), &bytes));
        out.push(bag);
    }
    Ok(Opened { files, bags: out })
}

/// `now` with the item slots of `edited` (each slot's payload only; the head and the always-0 halves stay as on disk), under edit_seq;
/// None when no item changed or `edited` is no record.
fn edited_bag(now: &[u8], edited: &[u8]) -> Option<Vec<u8>> {
    if !is_bag(now) || edited.len() != BAG_BYTES {
        return None;
    }
    let mut out = now.to_vec();
    for i in 0..BAG_SLOTS {
        let at = BAG_HEAD + i * BAG_SLOT + BAG_PAYLOAD;
        out[at..at + BAG_PAYLOAD].copy_from_slice(&edited[at..at + BAG_PAYLOAD]);
    }
    if out == now {
        return None;
    }
    out[5..13].copy_from_slice(&edit_seq(seq_of(now)).to_le_bytes());
    Some(out)
}

pub fn write(game_dir: &Path, id: &str, files: &[SaveFile]) -> Result<Written, String> {
    write_at(&coop::root_of(game_dir), id, files)
}

fn write_at(root: &Path, id: &str, files: &[SaveFile]) -> Result<Written, String> {
    let s = open(root, id)?;
    let known: Vec<String> = s.profile.members.iter().map(|m| bag_path(&m.id)).collect();
    let decoded = saveedit::decode(files, |p| known.iter().any(|k| k == p))?;
    let live = s.dir.join("account").join(&s.key);
    let (bag_files, parts): (Vec<_>, Vec<_>) = decoded.into_iter().partition(|(p, _)| p.starts_with("bags/"));
    // only what changed is written: an unchanged world keeps its files (and its stamp at the next session)
    let parts: Vec<_> = parts.into_iter().filter(|(p, b)| fs::read(live.join(p)).ok().as_deref() != Some(b.as_slice())).collect();
    let mut new_bags = Vec::new();
    for (p, b) in &bag_files {
        let now = fs::read(s.dir.join(p)).map_err(|e| format!("Cannot read {}: {}", p, e))?;
        if let Some(out) = edited_bag(&now, b) {
            new_bags.push((p.clone(), out));
        }
    }
    let written = parts.len() + new_bags.len();
    if written == 0 {
        return Ok(Written { files: 0, safety: None });
    }
    // the copy of the save as it was comes first: a failure making it changes nothing
    let backup = || before_edit_copy(&s.dir, &s.key);
    if parts.is_empty() {
        backup()?;
    } else {
        saveedit::swap_parts(&s.dir, &s.key, &parts, backup)?;
    }
    for (p, out) in &new_bags {
        crate::fsutil::write_atomic(&s.dir.join(p), out).map_err(|_| {
            format!("Cannot write {}. The save as it was is in the co-op save's {} folder.", p, BACKUPS)
        })?;
    }
    Ok(Written { files: written, safety: None })
}

/// Copies `account/<key>/` and `bags/` to `edit-backups/<time>/` in the co-op folder, keeping the last KEEP_COPIES.
fn before_edit_copy(dir: &Path, key: &str) -> Result<(), String> {
    let root = dir.join(BACKUPS);
    let to = root.join(crate::savebackup::swap_stamp());
    let made = (|| -> std::io::Result<()> {
        crate::fsutil::copy_tree(&dir.join("account").join(key), &to.join("account").join(key))?;
        if dir.join(BAGS).is_dir() {
            crate::fsutil::copy_tree(&dir.join(BAGS), &to.join(BAGS))?;
        }
        Ok(())
    })();
    if let Err(e) = made {
        let _ = fs::remove_dir_all(&to);
        return Err(format!("Your current progress could not be saved first, so nothing was changed: {}", e));
    }
    let mut all: Vec<PathBuf> = fs::read_dir(&root).map(|rd| rd.flatten().map(|e| e.path()).filter(|p| p.is_dir()).collect()).unwrap_or_default();
    all.sort();
    for old in all.iter().take(all.len().saturating_sub(KEEP_COPIES)) {
        let _ = fs::remove_dir_all(old);
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    fn record(seq: u64, items: &[(usize, u32, u8)]) -> Vec<u8> {
        let mut b = vec![0u8; BAG_BYTES];
        b[..4].copy_from_slice(BAG_MAGIC);
        b[4] = BAG_FORMAT;
        b[5..13].copy_from_slice(&seq.to_le_bytes());
        for &(slot, word, count) in items {
            let at = BAG_HEAD + slot * BAG_SLOT + BAG_PAYLOAD;
            b[at..at + 4].copy_from_slice(&word.to_le_bytes());
            b[at + 4] = count;
        }
        b
    }

    fn tmp() -> PathBuf {
        static N: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
        let d = std::env::temp_dir().join(format!("pkp-saveedit-coop-{}-{}", std::process::id(), N.fetch_add(1, std::sync::atomic::Ordering::SeqCst)));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    fn put(path: &Path, bytes: &[u8]) {
        fs::create_dir_all(path.parent().unwrap()).unwrap();
        fs::write(path, bytes).unwrap();
    }

    /// A co-op save with a world and both players' bag records, hosted by this PC (a split screen save: player 1 hosts).
    fn hosted() -> (PathBuf, Profile, PathBuf, PathBuf) {
        let root = tmp();
        let p = coop::create_split(&root, "Island", &["Alpha".to_string(), "Beta".to_string()]).unwrap();
        let dir = coop_save::folder_of(&root, &p.id);
        let acc = dir.join("account").join(target_key(&dir, &p.account_uid));
        put(&acc.join("G00/CMNDAT.BIN"), b"common");
        put(&acc.join("G00/STGDAT01.BIN"), b"world one");
        put(&acc.join("S00/SYDAT.BIN"), b"system");
        put(&dir.join(bag_path(&p.members[0].id)), &record(5, &[(0, 0x12, 3)]));
        put(&dir.join(bag_path(&p.members[1].id)), &record(9, &[(1, 0x34, 7)]));
        (root, p, dir, acc)
    }

    fn set(files: &mut [SaveFile], path: &str, bytes: &[u8]) {
        files.iter_mut().find(|f| f.path == path).unwrap().data = saveedit::file(String::new(), bytes).data;
    }

    #[test]
    fn the_host_reads_the_world_and_every_bag() {
        let (root, p, _, _) = hosted();
        let o = read_at(&root, &p.id).unwrap();
        let mut paths: Vec<_> = o.files.iter().map(|f| f.path.as_str()).collect();
        paths.sort();
        let (a, b) = (bag_path(&p.members[0].id), bag_path(&p.members[1].id));
        let mut want = vec!["G00/CMNDAT.BIN", "G00/STGDAT01.BIN", "S00/SYDAT.BIN", a.as_str(), b.as_str()];
        want.sort();
        assert_eq!(paths, want);
        assert_eq!(o.bags, vec![Bag { path: a, name: "Alpha (host)".into() }, Bag { path: b, name: "Beta".into() }]);
    }

    #[test]
    fn a_write_changes_only_what_was_edited_and_keeps_the_save_as_it_was() {
        let (root, p, dir, acc) = hosted();
        let o = read_at(&root, &p.id).unwrap();
        let mut files = o.files.clone();
        assert_eq!(write_at(&root, &p.id, &files).unwrap().files, 0, "nothing edited: nothing written");
        assert!(!dir.join(BACKUPS).exists(), "and no copy made");

        let beta = bag_path(&p.members[1].id);
        set(&mut files, "G00/STGDAT01.BIN", b"world edited");
        set(&mut files, &beta, &record(9, &[(1, 0x34, 99)]));
        assert_eq!(write_at(&root, &p.id, &files).unwrap().files, 2);
        assert_eq!(fs::read(acc.join("G00/STGDAT01.BIN")).unwrap(), b"world edited");
        assert_eq!(fs::read(acc.join("G00/CMNDAT.BIN")).unwrap(), b"common");
        assert_eq!(fs::read(dir.join(&beta)).unwrap(), record(1 << 32, &[(1, 0x34, 99)]), "the edit outbids the member's copy");
        assert_eq!(fs::read(dir.join(bag_path(&p.members[0].id))).unwrap(), record(5, &[(0, 0x12, 3)]), "an unedited bag keeps its record");

        let copies: Vec<_> = fs::read_dir(dir.join(BACKUPS)).unwrap().flatten().map(|e| e.path()).collect();
        assert_eq!(copies.len(), 1);
        let key = acc.file_name().unwrap();
        assert_eq!(fs::read(copies[0].join("account").join(key).join("G00/STGDAT01.BIN")).unwrap(), b"world one");
        assert_eq!(fs::read(copies[0].join(&beta)).unwrap(), record(9, &[(1, 0x34, 7)]));

        // a path outside the save and its members' bags is refused before anything is touched
        let mut bad = o.files.clone();
        bad.push(saveedit::file("bags/0000000000000000000000000000000f.bin".into(), &record(1, &[])));
        assert!(write_at(&root, &p.id, &bad).is_err());
    }

    #[test]
    fn only_the_next_host_edits() {
        let root = tmp();
        let p = coop::create(&root, "Island", "Alpha", "192.0.2.10").unwrap();
        let p = coop::add_member(&root, &p.id, "Beta").unwrap();
        let dir = coop_save::folder_of(&root, &p.id);
        put(&dir.join("account").join(target_key(&dir, &p.account_uid)).join("G00/CMNDAT.BIN"), b"common");
        fs::create_dir_all(dir.join("account").join(target_key(&dir, &p.account_uid)).join("S00")).unwrap();
        assert!(read_at(&root, &p.id).is_ok(), "the creator hosts while nothing is known");
        // Beta's copy is newer: Beta hosts the next session, so this PC may not edit
        let peers = format!(r#"{{"peers":{{"{}":{{"seq":9,"saved_at":9}}}}}}"#, p.members[1].id);
        fs::write(dir.join(coop_save::PEERS), peers).unwrap();
        let e = read_at(&root, &p.id).unwrap_err();
        assert!(e.contains("Beta hosts the next session of Island"), "{e}");
        assert!(write_at(&root, &p.id, &[]).is_err());
    }

    #[test]
    fn an_edited_bag_outbids_every_copy_a_member_holds() {
        assert_eq!(edit_seq(7), 1 << 32);
        assert_eq!(edit_seq((1 << 32) + 5), 2 << 32);
        let now = record(41, &[(0, 0x12, 3)]);
        assert_eq!(edited_bag(&now, &now), None, "nothing changed: nothing written");
        let mut edited = record(41, &[(0, 0x12, 99), (129, 0x34, 1)]);
        edited[BAG_HEAD] = 0xaa;   // the always-0 half of a slot is not taken from the editor
        let out = edited_bag(&now, &edited).unwrap();
        assert_eq!(out, record(1 << 32, &[(0, 0x12, 99), (129, 0x34, 1)]));
        assert!(seq_of(&out) > 41 + 1_000_000);
        assert_eq!(edited_bag(&now, &edited[..BAG_BYTES - 1]), None);
        assert_eq!(edited_bag(b"junk", &edited), None);
    }
}
