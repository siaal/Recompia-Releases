// SPDX-License-Identifier: GPL-3.0-or-later
//! The release gate of the profiles rework: installs as players have them before it, taken through what the launcher does with them
//! (its pages reading the settings, the start of a game, adding and switching profiles), and checked both ways: nothing is lost for
//! this version, and an older launcher, runtime and mod still read the same values from the files they know (copy, never move).
//!
//! The older readers are taken literally: `OldStore` is v0.21.0's profiles.json reader and writer (profiles.rs Store and Profile), an
//! older runtime reads pkp.ini and controls.ini as they are (no player's file), and Community Achievements 0.4.1 reads the mod
//! folder's earned.tsv. How the game reads the player's files is player_settings.rs's (its rules are the runtime's).

use serde::{Deserialize, Serialize};
use std::collections::HashMap;
use std::fs;
use std::path::{Path, PathBuf};

use crate::config::{self, Config};
use crate::ini::Ini;
use crate::settings::{CONTROLS_INI, PKP_INI};
use crate::{achievements, player_settings, profile_store as store, profiles, saveimport, settings};

/// v0.21.0's profiles.rs `Profile` and `Store`, field for field.
#[derive(Serialize, Deserialize, Debug, PartialEq, Clone)]
struct OldProfile {
    id: String,
    name: String,
    uid: String,
    nickname: String,
    net_uid: String,
}

#[derive(Serialize, Deserialize, Debug, PartialEq, Clone)]
struct OldStore {
    active: String,
    profiles: Vec<OldProfile>,
}

/// v0.21.0's `load`: the file's list when it reads and names a profile.
fn old_load(dir: &Path) -> Option<OldStore> {
    let s: OldStore = serde_json::from_str(&fs::read_to_string(dir.join(store::FILE)).ok()?).ok()?;
    (!s.profiles.is_empty()).then_some(s)
}

/// v0.21.0's `save`.
fn old_save(dir: &Path, s: &OldStore) {
    fs::write(dir.join(store::FILE), serde_json::to_string_pretty(s).unwrap()).unwrap();
}

const UID_MISTY: &str = "00112233445566778899aabbccddeeff";
const NET_MISTY: &str = "aaaabbbbccccddddeeeeffff00001111";
const COOP_UID: &str = "1234567890abcdef1234567890abcdef";
const MISTY: &str = "p00112233";
/// The player's values of the fixtures' pkp.ini: an extra switched off (camera_aim), camera keys; render_override is the PC's.
const PLAYER_KEYS: [(&str, &str); 3] = [("camera_aim", "0"), ("camera_shoulder_side", "0.5"), ("mouse_camera", "0")];

fn pkp_text(account: &str, net_uid: &str) -> String {
    format!(
        "[fs]\nexefs = dump/exefs\nromfs = dump/romfs\nsave_dir = save\n\n[nvn]\nshader_cache = shader_cache/spirv\ndump_missing = shader_cache/missing\n\n\
         [net]\nmode = auto\ninternet = false\n{net_uid}\n{account}\n[pkp]\ncamera_aim = 0\ncamera_shoulder_side = 0.5\nmouse_camera = 0\nrender_override = 0\n"
    )
}

const CONTROLS: &str = "# Recompia, play mode: controls and display.\n\n[meta]\ndefaults_rev = 7\n\n[mouse]\nyaw = 0.0021\ninvert_y = 1\n\n\
                        [pad]\ndeadzone = 0.2\ncontroller = 2\n\n[display]\nvsync = 1\n\n[tweaks]\nlanguage = French\n\n\
                        [bindings.play]\nMouse1 = btn_zr\nW = stick_l_up\n; = btn_x\n";

/// The launcher.json values every profile had before the rework.
fn today() -> Config {
    Config {
        dump_dir: "D:/dump".into(),
        online_name: "Ash".into(),
        discord_presence: true,
        online_asked: true,
        cloud_islands: true,
        theme: "pack/blue".into(),
        achievements_sharing_unlocked: true,
        ..Config::default()
    }
}

fn json(cfg: &Config) -> serde_json::Value {
    serde_json::to_value(cfg).unwrap()
}

fn mod_dir(dir: &Path) -> PathBuf {
    dir.join("config").join(achievements::MOD_ID)
}

/// A game folder as an install has it: pkp.ini, controls.ini (unless `controls` is false), a save, the Link Play uid, and the
/// achievements Community Achievements 0.4.1 earned in its one file.
fn install(tag: &str, pkp: &str, controls: bool) -> PathBuf {
    static N: std::sync::atomic::AtomicUsize = std::sync::atomic::AtomicUsize::new(0);
    let n = N.fetch_add(1, std::sync::atomic::Ordering::SeqCst);
    let d = std::env::temp_dir().join(format!("pkp-migration-{}-{}-{}", tag, std::process::id(), n));
    let _ = fs::remove_dir_all(&d);
    for sub in ["dump/exefs", "dump/romfs", "shader_cache/spirv"] {
        fs::create_dir_all(d.join(sub)).unwrap();
    }
    fs::write(d.join(PKP_INI), pkp).unwrap();
    if controls {
        fs::write(d.join(CONTROLS_INI), CONTROLS).unwrap();
    }
    let account = d.join("save").join("account").join(saveimport::account_key_of(""));
    fs::create_dir_all(&account).unwrap();
    fs::write(account.join("progress.bin"), b"the first player's save").unwrap();
    fs::write(d.join("save").join("coop-uid.txt"), COOP_UID).unwrap();
    let data = mod_dir(&d);
    fs::create_dir_all(&data).unwrap();
    for (name, text) in [("earned.tsv", "dex_5\t1700000000\nfirst_steps\t1700000100\n"), ("player.id", "0123abcd"), ("list.tsv", "list")] {
        fs::write(data.join(name), text).unwrap();
    }
    d
}

/// An install with the version 1 list of 0.8.0 to 0.21.0: Ash (the first profile, the existing save) and Misty, who is active, so
/// pkp.ini holds Misty's account and Link Play uid as that launcher wrote them.
fn install_v1(tag: &str, controls: bool) -> PathBuf {
    let d = install(tag, &pkp_text(&format!("[account]\nuid = {UID_MISTY}\nnickname = Misty\n"), &format!("uid = {NET_MISTY}")), controls);
    let ash = OldProfile { id: store::DEFAULT_ID.into(), name: "Ash".into(), uid: String::new(), nickname: "Ash".into(), net_uid: String::new() };
    let misty = OldProfile { id: MISTY.into(), name: "Misty".into(), uid: UID_MISTY.into(), nickname: "Misty".into(), net_uid: NET_MISTY.into() };
    old_save(&d, &OldStore { active: MISTY.into(), profiles: vec![ash, misty] });
    d
}

/// Every file under `dir` with its bytes.
fn snapshot(dir: &Path) -> Vec<(String, Vec<u8>)> {
    fn walk(dir: &Path, base: &Path, out: &mut Vec<(String, Vec<u8>)>) {
        let Ok(rd) = fs::read_dir(dir) else { return };
        let mut entries: Vec<_> = rd.flatten().collect();
        entries.sort_by_key(|e| e.file_name());
        for e in entries {
            let p = e.path();
            if p.is_dir() {
                walk(&p, base, out);
            } else {
                out.push((p.strip_prefix(base).unwrap().display().to_string(), fs::read(&p).unwrap()));
            }
        }
    }
    let mut out = Vec::new();
    walk(dir, dir, &mut out);
    out
}

/// What the launcher does with an install from its start to a game's start: its pages read the settings and the achievements, the
/// Link Play leftovers are reset, Play writes the paths and the active profile.
fn start_prep(dir: &Path) -> Result<(), String> {
    let _ = settings::read(dir);
    let _ = achievements::read_earned(dir);
    settings::reset_link_play(dir)?;
    let fwd = |p: &str| crate::dump::fwd(&dir.join(p));
    settings::ensure_play_paths(dir, &fwd("dump/exefs"), &fwd("dump/romfs"), "", "")?;
    profiles::apply_active(dir)
}

fn ini(path: &Path) -> Ini {
    Ini::parse(&fs::read_to_string(path).unwrap_or_default())
}

/// `section.key` -> value of a file, without `skip`'s keys.
fn values(path: &Path, skip: &[&str]) -> HashMap<String, String> {
    ini(path).all().into_iter().filter(|(k, _)| !skip.contains(&k.as_str())).collect()
}

const POINTERS: [&str; 2] = ["play.player_controls", "play.player_ini"];

#[test]
fn a_without_profiles_nothing_is_written() {
    let d = install("a", &pkp_text("", ""), true);
    let before = snapshot(&d);
    start_prep(&d).unwrap();
    let raw = today();
    assert_eq!(json(&config::for_game(raw.clone(), &d)), json(&raw), "launcher.json's values as they are");
    assert_eq!(profiles::load(&d).profiles.len(), 1);
    let read: HashMap<String, String> = settings::read_pkp(&d);
    assert_eq!(read, values(&d.join(PKP_INI), &[]), "the launcher reads pkp.ini as the game does, as before");
    assert_eq!(settings::read(&d).controls, values(&d.join(CONTROLS_INI), &[]));
    assert_eq!(achievements::read_earned(&d).len(), 2);
    assert_eq!(snapshot(&d), before, "every file byte for byte: no profiles folder, no profiles.json, no new key");
    assert!(!d.join(store::DIR).exists() && !d.join(store::FILE).exists());
    let _ = fs::remove_dir_all(&d);
}

#[test]
fn b_a_version_1_list_upgrades_without_losing_anything() {
    let d = install_v1("b", true);
    let pkp_before = values(&d.join(PKP_INI), &[]);
    let controls_before = fs::read(d.join(CONTROLS_INI)).unwrap();
    let saves_before = snapshot(&d.join("save"));
    let earned_before = fs::read(mod_dir(&d).join("earned.tsv")).unwrap();
    let raw = today();

    // the launcher starts: Misty, active, keeps today's launcher values; then a game starts
    assert_eq!(json(&config::for_game(raw.clone(), &d)), json(&raw));
    start_prep(&d).unwrap();

    // the first profile has copies of the player keys and the controls
    let first = store::folder(&d, store::DEFAULT_ID);
    let copied = ini(&first.join(store::PLAYER_INI));
    for (k, v) in PLAYER_KEYS {
        assert_eq!(copied.get("pkp", k).as_deref(), Some(v), "{k}");
    }
    assert_eq!(copied.get("pkp", "render_override"), None, "a PC key stays only in pkp.ini");
    let mine = ini(&first.join(store::CONTROLS));
    assert_eq!((mine.get("mouse", "yaw").as_deref(), mine.get("bindings.play", "Mouse1").as_deref()), (Some("0.0021"), Some("btn_zr")));
    assert_eq!(mine.get("display", "vsync"), None);

    // Misty, who shared the same files, reads the same values through hers, as the game will
    let now = settings::read(&d);
    for (k, v) in PLAYER_KEYS {
        assert_eq!(now.pkp.get(&format!("pkp.{k}")).map(String::as_str), Some(v), "{k}");
    }
    assert_eq!(now.pkp.get("pkp.render_override").map(String::as_str), Some("0"));
    assert_eq!(now.controls.get("mouse.yaw").map(String::as_str), Some("0.0021"));
    assert_eq!(now.controls.get("bindings.play.w").map(String::as_str), Some("stick_l_up"));

    // the shared files: an older runtime reads every value it read before
    assert_eq!(fs::read(d.join(CONTROLS_INI)).unwrap(), controls_before, "controls.ini byte for byte");
    assert_eq!(values(&d.join(PKP_INI), &POINTERS), pkp_before, "pkp.ini: only the names of Misty's files are new");
    assert_eq!(ini(&d.join(PKP_INI)).get("play", "player_ini"), Some(store::rel(MISTY, store::PLAYER_INI)));

    // achievements: the first profile has a copy, Community Achievements 0.4.1 still reads its own file
    let key = saveimport::account_key_of("");
    assert_eq!(fs::read(mod_dir(&d).join("accounts").join(&key).join("earned.tsv")).unwrap(), earned_before);
    assert_eq!(fs::read(mod_dir(&d).join("earned.tsv")).unwrap(), earned_before);
    assert!(mod_dir(&d).join("player.id").is_file());

    // saves untouched; v0.21.0's reader still lists both profiles
    assert_eq!(snapshot(&d.join("save")), saves_before);
    let old = old_load(&d).expect("an older launcher reads the list");
    assert_eq!(old.active, MISTY);
    assert_eq!(old.profiles.iter().map(|p| (p.id.as_str(), p.name.as_str(), p.uid.as_str())).collect::<Vec<_>>(),
               [(store::DEFAULT_ID, "Ash", ""), (MISTY, "Misty", UID_MISTY)]);
    assert_eq!(old.profiles[1].net_uid, NET_MISTY);

    // the first profile keeps today's launcher values too, and its own extra switched off
    profiles::select(&d, store::DEFAULT_ID).unwrap();
    assert_eq!(json(&config::for_game(raw.clone(), &d)), json(&raw));
    assert_eq!(settings::read_pkp(&d).get("pkp.camera_aim").map(String::as_str), Some("0"));
    assert_eq!(old_load(&d).unwrap().active, store::DEFAULT_ID);
    let _ = fs::remove_dir_all(&d);
}

#[test]
fn b_going_back_to_an_older_release_and_forward_again() {
    let d = install_v1("downgrade", true);
    config::for_game(today(), &d);
    start_prep(&d).unwrap();
    let mut red = config::player_part(&today());
    red.insert("theme".into(), serde_json::Value::String("pack/red".into()));
    store::set_launcher(&d, MISTY, red.clone()).unwrap();
    let files = |d: &Path| snapshot(&d.join(store::DIR)).into_iter().filter(|(p, _)| !p.ends_with(store::RECORD)).collect::<Vec<_>>();
    let player_files = files(&d);

    // an older launcher: reads the list, switches to Ash, writes version 1 back, and its game reads the shared files
    let mut old = old_load(&d).unwrap();
    old.active = store::DEFAULT_ID.into();
    old_save(&d, &old);
    let shared = ini(&d.join(PKP_INI));
    for (k, v) in PLAYER_KEYS {
        assert_eq!(shared.get("pkp", k).as_deref(), Some(v), "an older runtime reads {k} from pkp.ini");
    }
    assert_eq!(fs::read_to_string(d.join(CONTROLS_INI)).unwrap(), CONTROLS);

    // this version again: the list is migrated once more, the records keep their launcher values, the player files stay
    let s = profiles::load(&d);
    assert_eq!(s.active, store::DEFAULT_ID);
    assert_eq!(store::active_launcher(&d).map(|(id, _)| id).as_deref(), Some(store::DEFAULT_ID));
    profiles::select(&d, MISTY).unwrap();
    assert_eq!(config::for_game(today(), &d).theme, "pack/red", "Misty's own value, not launcher.json's");
    assert_eq!(files(&d), player_files);
    let _ = fs::remove_dir_all(&d);
}

#[test]
fn c_the_first_player_keeps_an_extra_off_and_a_new_player_reads_it_on() {
    let d = install("c", &pkp_text("", ""), true);
    let jake = profiles::add(&d, "Jake").unwrap().profiles[1].id.clone();
    profiles::apply_active(&d).unwrap();
    assert_eq!(settings::read_pkp(&d).get("pkp.camera_aim").map(String::as_str), Some("0"), "the first player: still off");
    profiles::select(&d, &jake).unwrap();
    let theirs = settings::read(&d);
    assert_eq!(theirs.pkp.get("pkp.camera_aim"), None, "a new player: the table's default, on");
    assert_eq!(theirs.pkp.get("pkp.mouse_camera"), None);
    assert_eq!(theirs.pkp.get("pkp.render_override").map(String::as_str), Some("0"), "the PC's keys are everyone's");
    assert_eq!(theirs.controls.get("mouse.yaw").map(String::as_str), Some("0.0021"), "the controls of the player who added them");
    assert_eq!(player_settings::pkp_scope("pkp", "camera_aim"), player_settings::Scope::Player);
    assert_eq!(ini(&d.join(PKP_INI)).get("pkp", "camera_aim").as_deref(), Some("0"), "pkp.ini keeps it for an older release");
    profiles::select(&d, store::DEFAULT_ID).unwrap();
    assert_eq!(settings::read_pkp(&d).get("pkp.camera_aim").map(String::as_str), Some("0"));
    let _ = fs::remove_dir_all(&d);
}

#[test]
fn d_running_the_migration_again_changes_nothing() {
    let d = install_v1("again", true);
    config::for_game(today(), &d);
    start_prep(&d).unwrap();
    let once = snapshot(&d);
    for _ in 0..2 {
        config::for_game(today(), &d);
        let _ = profiles::load(&d);
        start_prep(&d).unwrap();
    }
    assert_eq!(snapshot(&d), once);
    let _ = fs::remove_dir_all(&d);
}

#[test]
fn e_a_damaged_list_keeps_everything() {
    let d = install("damaged", &pkp_text("", ""), true);
    fs::write(d.join(store::FILE), "{\"active\":\"default\",\"profiles\":[{\"id\":\"def").unwrap();
    let pkp_before = values(&d.join(PKP_INI), &[]);
    let before = snapshot(&d);
    start_prep(&d).unwrap();
    assert_eq!(fs::read_to_string(d.join(store::FILE)).unwrap(), "{\"active\":\"default\",\"profiles\":[{\"id\":\"def", "never written by reading");
    let after = values(&d.join(PKP_INI), &[]);
    for (k, v) in &pkp_before {
        assert_eq!(after.get(k), Some(v), "{k} kept");
    }
    // nothing that was there is gone or changed, except pkp.ini (which only gained the profile's keys above)
    let now = snapshot(&d);
    for (path, bytes) in before.iter().filter(|(p, _)| p != PKP_INI) {
        assert_eq!(now.iter().find(|(p, _)| p == path).map(|(_, b)| b), Some(bytes), "{path}");
    }
    assert_eq!(settings::read_pkp(&d).get("pkp.camera_aim").map(String::as_str), Some("0"));
    let _ = fs::remove_dir_all(&d);
}

#[test]
fn e_no_controls_ini_yet() {
    let d = install_v1("nocontrols", false);
    start_prep(&d).unwrap();
    assert!(!d.join(CONTROLS_INI).exists(), "controls.ini is never made by the launcher");
    for id in [store::DEFAULT_ID, MISTY] {
        assert!(!d.join(store::rel(id, store::CONTROLS)).exists(), "the game makes {id}'s controls at its start");
        assert_eq!(ini(&d.join(store::rel(id, store::PLAYER_INI))).get("pkp", "camera_aim").as_deref(), Some("0"));
    }
    let _ = fs::remove_dir_all(&d);
}

#[test]
fn e_a_read_only_file_loses_nothing() {
    let d = install_v1("readonly", true);
    let pkp = d.join(PKP_INI);
    let pkp_before = fs::read(&pkp).unwrap();
    let set_read_only = |on: bool| {
        let mut p = fs::metadata(&pkp).unwrap().permissions();
        p.set_readonly(on);
        fs::set_permissions(&pkp, p).unwrap();
    };
    set_read_only(true);
    // Windows refuses to replace a read-only file, Unix may not: either way the values stay
    let _ = start_prep(&d);
    set_read_only(false);
    let now = values(&pkp, &POINTERS);
    assert_eq!(now, Ini::parse(&String::from_utf8_lossy(&pkp_before)).all().into_iter().collect::<HashMap<_, _>>());
    assert_eq!(fs::read_to_string(d.join(CONTROLS_INI)).unwrap(), CONTROLS);
    assert!(mod_dir(&d).join("earned.tsv").is_file());
    assert!(old_load(&d).is_some(), "the list still reads for an older launcher");
    // the next start (the file writable again) finishes it
    start_prep(&d).unwrap();
    assert_eq!(settings::read_pkp(&d).get("pkp.camera_aim").map(String::as_str), Some("0"));
    let _ = fs::remove_dir_all(&d);
}
