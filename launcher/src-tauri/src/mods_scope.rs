// SPDX-License-Identifier: GPL-3.0-or-later
//! Whose mod switches and settings a Mods page call reads or changes: the global defaults or a singleplayer profile.
//!
//! The Modtopia core keeps a layer of overrides per save account (`<game>/config/accounts/<account key>/`) over the global defaults, and
//! the game picks the layer of the account it plays (runtime be_save_identity -> mt_loader_set_config_account). So a scope is an account
//! key: a profile's [account] uid.

use std::path::Path;

use crate::saveimport::account_key_of;

#[derive(Clone, Debug, PartialEq)]
pub enum Scope {
    /// the global defaults (Recompia's own list: what every account inherits)
    Global,
    /// a singleplayer profile of profiles.json, by id
    Profile(String),
}

impl Scope {
    /// The scope a command names: `profile`, or None for the global defaults.
    pub fn of(profile: Option<String>) -> Scope {
        match profile {
            None => Scope::Global,
            Some(p) => Scope::Profile(p),
        }
    }

    pub fn is_global(&self) -> bool {
        *self == Scope::Global
    }

    /// The account key of the scope's layer; None for the global defaults.
    pub fn account(&self, game_dir: &Path) -> Result<Option<String>, String> {
        match self {
            Scope::Global => Ok(None),
            Scope::Profile(id) => {
                let profiles = crate::profiles::load(game_dir);
                let p = profiles.get(id).ok_or("That profile does not exist.")?;
                Ok(Some(account_key_of(&p.uid)))
            }
        }
    }

    /// Every layer of this install: each singleplayer profile (a lock put back clears them all, mods_lock.rs).
    pub fn every_layer(game_dir: &Path) -> Vec<Scope> {
        crate::profiles::load(game_dir).profiles.into_iter().map(|p| Scope::Profile(p.id)).collect()
    }

    pub fn profile_id(&self) -> Option<String> {
        if let Scope::Profile(id) = self { Some(id.clone()) } else { None }
    }

    /// The folder of the scope's layer, as the Modtopia core lays it out (header); None for the global defaults.
    #[allow(dead_code)]
    pub fn layer_dir(&self, game_dir: &Path) -> Result<Option<std::path::PathBuf>, String> {
        Ok(self.account(game_dir)?.map(|key| game_dir.join("config").join("accounts").join(key)))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_command_names_one_scope() {
        assert_eq!(Scope::of(None), Scope::Global);
        assert_eq!(Scope::of(Some("p".into())), Scope::Profile("p".into()));
    }
}
