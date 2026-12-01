// SPDX-License-Identifier: GPL-3.0-or-later
//! Where repair.rs's files are: the game folder, the launcher's settings folder, and the active player's folder (profiles/<id>/, laid
//! out by profile_store.rs), and how a backup's list names them.

use serde::{Deserialize, Serialize};
use std::path::{Path, PathBuf};

use crate::profile_store as store;

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Root {
    Game,
    Config,
    /// the active player's folder
    Profile,
}

impl Root {
    pub fn name(self) -> &'static str {
        match self {
            Root::Game => "game",
            Root::Config => "config",
            Root::Profile => "profile",
        }
    }

    /// A name from a backup's list. "profile" only with the player the backup was made for.
    pub fn of(name: &str, has_player: bool) -> Option<Root> {
        match name {
            "game" => Some(Root::Game),
            "config" => Some(Root::Config),
            "profile" if has_player => Some(Root::Profile),
            _ => None,
        }
    }
}

/// The folders of one plan or undo. `player`: the profile id whose folder `Root::Profile` is; None without usable profiles (no list,
/// or a damaged one), so no player file is planned then.
pub struct Places<'a> {
    pub game: &'a Path,
    pub cfg: &'a Path,
    pub player: Option<String>,
}

impl<'a> Places<'a> {
    /// The active player's, as the profile store has it.
    pub fn active(game: &'a Path, cfg: &'a Path) -> Places<'a> {
        let player = store::active_launcher(game).map(|(id, _)| id).filter(|id| store::safe_id(id));
        Places { game, cfg, player }
    }

    /// The player a backup was made for (its manifest's), whoever is active now.
    pub fn of_backup(game: &'a Path, cfg: &'a Path, player: Option<&str>) -> Places<'a> {
        Places { game, cfg, player: player.filter(|id| store::safe_id(id)).map(str::to_string) }
    }

    pub fn base(&self, root: Root) -> PathBuf {
        match root {
            Root::Game => self.game.to_path_buf(),
            Root::Config => self.cfg.to_path_buf(),
            Root::Profile => store::folder(self.game, self.player.as_deref().unwrap_or_default()),
        }
    }

    /// The name the player sees for a file (a player's file with its folder: profiles/<id>/controls.ini).
    pub fn shown(&self, root: Root, rel: &str) -> String {
        match (root, &self.player) {
            (Root::Profile, Some(id)) => store::rel(id, rel),
            _ => rel.to_string(),
        }
    }
}

#[derive(Serialize, Deserialize)]
pub struct Entry {
    pub root: String,
    pub rel: String,
}

/// A backup's list (reset-backup/<name>/manifest.json).
#[derive(Serialize, Deserialize)]
pub struct Manifest {
    pub entries: Vec<Entry>,
    /// the profile whose folder the "profile" entries are from (undo puts them back there); absent when there are none
    #[serde(default, skip_serializing_if = "Option::is_none")]
    pub player: Option<String>,
}

#[cfg(test)]
mod tests {
    use super::super::*;
    use crate::{config, profiles};
    use std::fs;

    fn tmp(tag: &str) -> PathBuf {
        let d = std::env::temp_dir().join(format!("pkp-repair-player-{}-{}", tag, std::process::id()));
        let _ = fs::remove_dir_all(&d);
        fs::create_dir_all(&d).unwrap();
        d
    }

    #[test]
    fn the_active_players_files_reset_with_the_shared_ones_and_come_back_on_undo() {
        let (game, cfg) = (tmp("game"), tmp("cfg"));
        fs::write(game.join(PKP_INI), "[fs]\nexefs = exefs\n[pkp]\ncamera_aim = 0\nrender_override = 0\n").unwrap();
        fs::write(game.join(CONTROLS_INI), "[meta]\ndefaults_rev = 7\n[mouse]\nyaw = 0.001\n[display]\nvsync = 1\n").unwrap();
        fs::write(cfg.join("launcher.json"), r#"{"dump_dir":"D:/d","theme":"pack/blue"}"#).unwrap();
        let misty = profiles::add(&game, "Misty").unwrap().profiles[1].id.clone();
        profiles::select(&game, &misty).unwrap();
        let mine = store::folder(&game, &misty);
        fs::write(mine.join(PLAYER_INI), "[pkp]\ncamera_aim = 0\nnet_note = 1\n").unwrap();
        fs::write(mine.join(CONTROLS), "[mouse]\nyaw = 0.5\n").unwrap();
        let mut theirs = config::player_part(&config::Config::default());
        theirs.insert("theme".into(), serde_json::Value::String("pack/red".into()));
        store::set_launcher(&game, &misty, theirs).unwrap();
        let first = store::folder(&game, store::DEFAULT_ID);
        let read_all = |d: &Path| [PLAYER_INI, CONTROLS, RECORD].map(|f| fs::read(d.join(f)).ok());
        let (mine_before, first_before) = (read_all(&mine), read_all(&first));
        let all: Vec<String> = ACTIONS.iter().map(|a| a.to_string()).collect();

        let files: Vec<String> = plan(&game, &cfg, &all).unwrap().changes.into_iter().map(|c| c.file).collect();
        for f in [PLAYER_INI, CONTROLS, RECORD] {
            assert!(files.contains(&store::rel(&misty, f)), "{f} in {files:?}");
        }
        apply(&game, &cfg, &all).unwrap();
        assert_eq!(fs::read_to_string(mine.join(PLAYER_INI)).unwrap().trim(), "", "the player's game settings are back to their defaults");
        assert!(!mine.join(CONTROLS).exists(), "the game makes the player's controls again");
        let record: serde_json::Value = serde_json::from_str(&fs::read_to_string(mine.join(RECORD)).unwrap()).unwrap();
        assert_eq!((record["name"].as_str(), record["launcher"]["theme"].as_str()), (Some("Misty"), Some("")), "only the launcher values reset");
        assert_eq!(read_all(&first), first_before, "another player's files are not touched");
        let pkp = Ini::parse(&fs::read_to_string(game.join(PKP_INI)).unwrap());
        assert_eq!(pkp.get("play", "player_ini"), Some(store::rel(&misty, PLAYER_INI)), "the player's files stay named");

        // undo puts the player's files back where they were, also with another profile active by then
        profiles::select(&game, store::DEFAULT_ID).unwrap();
        undo(&game, &cfg).unwrap();
        assert_eq!(read_all(&mine), mine_before);
        assert_eq!(read_all(&first), first_before);

        // a reset of other groups leaves the player's game settings alone
        let only_net = plan_with(&game, &cfg, &["game_settings".to_string()], Some(&["network".to_string()])).unwrap();
        assert!(only_net.changes.iter().all(|c| !c.file.starts_with(store::DIR)), "{:?}", only_net.changes);
        let _ = fs::remove_dir_all(&game);
        let _ = fs::remove_dir_all(&cfg);
    }

    #[test]
    fn without_usable_profiles_no_players_file_is_planned() {
        let (game, cfg) = (tmp("none"), tmp("none-cfg"));
        assert_eq!(Places::active(&game, &cfg).player, None);
        fs::write(game.join(store::FILE), "{ cut off").unwrap();
        assert_eq!(Places::active(&game, &cfg).player, None, "a damaged list names no player");
        assert_eq!(Places::of_backup(&game, &cfg, Some("../x")).player, None);
        let _ = fs::remove_dir_all(&game);
        let _ = fs::remove_dir_all(&cfg);
    }
}
