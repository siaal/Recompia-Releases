// SPDX-License-Identifier: GPL-3.0-or-later
//! The running game's profile list and next-start request (#1159). No profile is changed until Run has joined the game and its watchers.

use std::fs;
use std::io::Read;
use std::path::{Path, PathBuf};
use std::process::Command;

use crate::profiles::{self, Store};

pub const ENV: &str = "RECOMPIA_SESSION_DIR";
const MAGIC: &[u8; 8] = b"RCPPLY01";
const MAX_PLAYERS: usize = 256;
const MAX_ID: usize = 64;
const MAX_NAME: usize = 256;

pub struct Session {
    root: PathBuf,
    players: Store,
}

fn snapshot(players: &Store) -> Result<Vec<u8>, String> {
    let active = players.profiles.iter().position(|p| p.id == players.active).unwrap_or(0);
    if players.profiles.is_empty() || players.profiles.len() > MAX_PLAYERS {
        return Err("The in-game selector supports 1 to 256 players.".into());
    }
    let mut bytes = MAGIC.to_vec();
    bytes.extend_from_slice(&(active as u32).to_le_bytes());
    bytes.extend_from_slice(&(players.profiles.len() as u32).to_le_bytes());
    for (i, p) in players.profiles.iter().enumerate() {
        if !crate::profile_store::safe_id(&p.id) || p.id.len() > MAX_ID
            || players.profiles[..i].iter().any(|other| other.id == p.id)
            || p.name.len() > MAX_NAME || p.name.contains('\0')
        {
            return Err("A profile cannot be shown in the in-game selector.".into());
        }
        for text in [&p.id, &p.name] {
            bytes.extend_from_slice(&(text.len() as u32).to_le_bytes());
            bytes.extend_from_slice(text.as_bytes());
        }
    }
    Ok(bytes)
}

impl Session {
    /// A fresh, unguessable directory per launch; a stale request from an earlier process is never considered.
    pub fn start(dir: &Path, cmd: &mut Command, singleplayer: bool) -> Result<Option<Self>, String> {
        cmd.env_remove(ENV);
        if !singleplayer {
            return Ok(None);
        }
        let players = profiles::load(dir);
        let bytes = snapshot(&players)?;
        let root = std::env::temp_dir().join(format!("recompia-session-{}", profiles::new_uid(&[])?));
        fs::create_dir(&root).map_err(|e| format!("Cannot make the player session: {e}"))?;
        let session = Self { root, players };
        fs::write(session.root.join("players.bin"), bytes).map_err(|e| format!("Cannot write the player list: {e}"))?;
        cmd.env(ENV, &session.root);
        Ok(Some(session))
    }

    /// The request carries only an ID from this launch's snapshot. Recheck the stored identities before handing it to profiles.
    fn requested(&self, current: &Store) -> Result<Option<String>, String> {
        let file = match fs::File::open(self.root.join("next-player")) {
            Ok(file) => file,
            Err(e) if e.kind() == std::io::ErrorKind::NotFound => return Ok(None),
            Err(e) => return Err(format!("Cannot read the next player: {e}")),
        };
        let mut bytes = Vec::new();
        file.take((MAX_ID + 2) as u64).read_to_end(&mut bytes).map_err(|e| e.to_string())?;
        if bytes.len() > MAX_ID + 1 || !bytes.ends_with(b"\n") {
            return Err("The next-player request is malformed.".into());
        }
        let id = std::str::from_utf8(&bytes[..bytes.len() - 1]).map_err(|_| "The next-player request is not UTF-8.")?;
        let chosen = self.players.get(id).ok_or("The next player was not in this session's player list.")?;
        if id == self.players.active_profile().id {
            return Ok(None);
        }
        let active = self.players.active_profile();
        let same_identity = |id: &str, before: &profiles::Profile| {
            current.get(id).is_some_and(|now| now.uid == before.uid && now.net_uid == before.net_uid)
        };
        if current.active_profile().id != active.id || !same_identity(&active.id, active) || !same_identity(id, chosen) {
            return Err("The profiles changed while the game was running. Choose the player again.".into());
        }
        Ok(Some(id.to_string()))
    }

    /// Only called after the child and backup/cloud watchers have ended. A crash drops the request with the session.
    pub fn finish(&self, dir: &Path, clean_exit: bool) -> Result<Option<String>, String> {
        if !clean_exit {
            return Ok(None);
        }
        if !self.root.join("next-player").try_exists().map_err(|e| e.to_string())? {
            return Ok(None);
        }
        crate::guard::idle_without_app(crate::profile_cmds::PROFILE_GAME_RUNNING)?;
        let Some(id) = self.requested(&profiles::load(dir))? else { return Ok(None) };
        let chosen = profiles::select_named(dir, &id)?;
        crate::cloud_signin::profile_switched();
        crate::mods::refresh_plan(dir)?;
        Ok(Some(format!("Player for next start: {}.", chosen.name)))
    }
}

impl Drop for Session {
    fn drop(&mut self) {
        // Remove only our protocol's files; never recursively remove an arbitrary path.
        for name in ["players.bin", "next-player", "next-player.tmp"] {
            let _ = fs::remove_file(self.root.join(name));
        }
        let _ = fs::remove_dir(&self.root);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::profiles::Profile;

    fn players() -> Store {
        let player = |id: &str, name: &str| Profile {
            id: id.into(), name: name.into(), uid: id.repeat(4), nickname: name.into(), net_uid: id.repeat(4),
        };
        Store { active: "default".into(), profiles: vec![player("default", "Player"), player("p1234abcd", "Ágata 🎮")] }
    }

    fn session() -> Session {
        let root = std::env::temp_dir().join(format!("recompia-session-test-{}", profiles::new_uid(&[]).unwrap()));
        fs::create_dir(&root).unwrap();
        Session { root, players: players() }
    }

    #[test]
    fn snapshot_is_bounded_and_contains_only_ids_and_names() {
        let p = players();
        let bytes = snapshot(&p).unwrap();
        let mut expected = b"RCPPLY01".to_vec();
        expected.extend_from_slice(&0u32.to_le_bytes());
        expected.extend_from_slice(&2u32.to_le_bytes());
        for s in ["default", "Player", "p1234abcd", "Ágata 🎮"] {
            expected.extend_from_slice(&(s.len() as u32).to_le_bytes());
            expected.extend_from_slice(s.as_bytes());
        }
        assert_eq!(bytes, expected);
        let mut bad = p.clone();
        bad.profiles[1].id = "../other".into();
        assert!(snapshot(&bad).is_err());
        bad = p.clone();
        bad.profiles[1].id = "default".into();
        assert!(snapshot(&bad).is_err());
        bad = p.clone();
        bad.profiles[1].name = "x".repeat(MAX_NAME + 1);
        assert!(snapshot(&bad).is_err());
        bad.profiles = vec![p.profiles[0].clone(); MAX_PLAYERS + 1];
        assert!(snapshot(&bad).is_err());
    }

    #[test]
    fn requests_must_be_listed_and_keep_the_same_account_identity() {
        let s = session();
        let p = players();
        assert_eq!(s.requested(&p).unwrap(), None);
        fs::write(s.root.join("next-player"), b"p1234abcd\n").unwrap();
        assert_eq!(s.requested(&p).unwrap(), Some("p1234abcd".into()));
        let mut changed = p.clone();
        changed.active = "p1234abcd".into();
        assert!(s.requested(&changed).is_err());
        changed = p.clone();
        changed.profiles[1].uid = "different".into();
        assert!(s.requested(&changed).is_err());
        changed = p.clone();
        changed.profiles.pop();
        assert!(s.requested(&changed).is_err());
        for bad in ["unknown\n", "../other\n", "p1234abcd", "p1234abcd\nextra", &"x".repeat(1024)] {
            fs::write(s.root.join("next-player"), bad).unwrap();
            assert!(s.requested(&p).is_err());
        }
    }

    #[test]
    fn a_crash_never_reads_or_applies_the_request_and_drop_removes_it() {
        let s = session();
        let root = s.root.clone();
        fs::write(root.join("next-player"), "p1234abcd\n").unwrap();
        assert_eq!(s.finish(&root.join("missing-game"), false).unwrap(), None);
        drop(s);
        assert!(!root.exists());
    }

    #[test]
    fn coop_has_no_session_and_removes_an_inherited_session() {
        let mut cmd = Command::new("pkp-test");
        cmd.env(ENV, "an-older-session");
        assert!(Session::start(Path::new("missing-game"), &mut cmd, false).unwrap().is_none());
        assert_eq!(cmd.get_envs().find(|(key, _)| *key == std::ffi::OsStr::new(ENV)), Some((std::ffi::OsStr::new(ENV), None)));
    }

    #[test]
    fn a_singleplayer_command_gets_a_fresh_snapshot_without_creating_profiles() {
        let game = session();
        let mut cmd = Command::new("pkp-test");
        let s = Session::start(&game.root, &mut cmd, true).unwrap().unwrap();
        let bytes = fs::read(s.root.join("players.bin")).unwrap();
        assert_eq!(bytes, snapshot(&profiles::load(&game.root)).unwrap());
        assert!(!game.root.join("profiles.json").exists());
        assert_eq!(cmd.get_envs().find(|(key, _)| *key == std::ffi::OsStr::new(ENV)).and_then(|(_, value)| value), Some(s.root.as_os_str()));
    }

    #[test]
    fn independent_sessions_never_share_requests() {
        let first = session();
        let second = session();
        fs::write(first.root.join("next-player"), "p1234abcd\n").unwrap();
        assert_eq!(second.requested(&players()).unwrap(), None);
    }
}
