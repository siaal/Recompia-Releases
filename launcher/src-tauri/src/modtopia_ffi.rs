// SPDX-License-Identifier: GPL-3.0-or-later
//! The Modtopia core (MIT; build.rs compiles runtime/third_party/modtopia into the launcher) behind a safe wrapper. `Core::open` makes a
//! loader for one mods folder that never loads mod code (`no_code`): the launcher lists mods, changes their switches, order and
//! settings, records the player's yes to a mod's code and writes the hook plan, all of which the core owns (modtopia_host.h, contract 1).
//!
//! Calls dispatch through `ACTIVE`, which starts bound to the statically compiled core and hot-swaps to a newer ABI-compatible shared
//! library (`modtopia.dll` / `libmodtopia.so` / `libmodtopia.dylib`) via `reload_dynamic` when the component updater installs one.
//!
//! The core keeps process-wide state (the last loader made, its network lock), so every loader and every call is serialised by one lock
//! held for a `Core`'s whole life. Strings the core returns are copied out at once.

use std::cmp::Ordering;
use std::ffi::{c_char, c_int, c_void, CStr, CString};
use std::path::Path;
use std::sync::{Mutex, MutexGuard};

/// Host-core ABI contract version expected from downloaded Modtopia shared libraries (modtopia_host.h `MT_HOST_ABI_VERSION`).
pub const HOST_ABI_VERSION: u32 = 1;
/// The game version mods are planned and listed for: the saved dump's (`dump::saved_build`), 3.0.0 when none is saved or it cannot
/// be told (the main version, as `host::runtime_name_for` takes it).
pub fn game_version() -> &'static str {
    let dump = crate::config::load_config_from_disk().map(|c| c.dump_dir).unwrap_or_default();
    game_version_of(&crate::dump::saved_build(&dump))
}

/// The game version of a supported build id (`dump_hashes.json`: "201" is 2.0.1a; "300", empty and anything unknown are 3.0.0).
pub fn game_version_of(build: &str) -> &'static str {
    if build == "201" {
        "2.0.1"
    } else {
        "3.0.0"
    }
}

/// The tag of the library folder the core plans mods for: the host's, the same three values `mt_platform` (mt_loader.c) returns.
pub fn platform_tag() -> &'static str {
    if cfg!(windows) {
        "windows-x64"
    } else if cfg!(target_os = "macos") {
        "macos-arm64"
    } else if cfg!(target_arch = "aarch64") {
        "linux-arm64"
    } else {
        "linux-x64"
    }
}

/// Shared library filename shipped inside per-platform Modtopia release archives.
pub fn shared_library_name() -> &'static str {
    if cfg!(windows) {
        "modtopia.dll"
    } else if cfg!(target_os = "macos") {
        "libmodtopia.dylib"
    } else {
        "libmodtopia.so"
    }
}

pub const FLAG_CODE: i32 = 1;
pub const FLAG_LAYEREDFS: i32 = 4;
#[allow(dead_code)]
pub const FLAG_GAMEPLAY: i32 = 8;
pub const FLAG_NEW_CODE: i32 = 16;
pub const FLAG_KIND_GUESSED: i32 = 32;
pub const FLAG_NETWORK: i32 = 128;
#[allow(dead_code)]
pub const FLAG_LOCAL: i32 = 256;
#[allow(dead_code)]
pub const FLAG_HOST_ONLY: i32 = 1024;
#[allow(dead_code)]
pub const SCOPE_CLIENT: i32 = 0;
pub const SCOPE_HOST: i32 = 1;
pub const SCOPE_ALL: i32 = 2;
pub const STATE_OK: i32 = 0;
pub const STATE_ERROR: i32 = 2;
pub const SET_BOOL: i32 = 1;
pub const SET_NUMBER: i32 = 2;
pub const SET_CHOICE: i32 = 3;
pub const SET_TEXT: i32 = 4;
pub const SET_KEY: i32 = 5;

type LogFn = extern "C" fn(user: *mut c_void, level: c_int, line: *const c_char);

/// The head of MtBackend up to `log`: `size` tells the core that every callback after it is NULL.
#[repr(C)]
struct Backend {
    size: u32,
    user: *mut c_void,
    host_name: *const c_char,
    game_version: *const c_char,
    game_build_id: *const c_char,
    platform: *const c_char,
    log: Option<LogFn>,
}

#[repr(C)]
struct Options {
    mods_dir: *const c_char,
    config_dir: *const c_char,
    cache_dir: *const c_char,
    mappings_dir: *const c_char,
    no_code: c_int,
    allowed_code_only: c_int,
}

#[repr(C)]
struct RawModInfo {
    id: *const c_char,
    name: *const c_char,
    version: *const c_char,
    authors: *const c_char,
    description: *const c_char,
    license: *const c_char,
    source: *const c_char,
    sha256: *const c_char,
    flags: c_int,
    state: c_int,
    enabled: c_int,
    started: c_int,
    message: *const c_char,
    load_index: c_int,
    hook_points: c_int,
    patches: c_int,
    network: *const c_char,
    scope: c_int,
    tags: *const c_char,
}

#[repr(C)]
struct RawSettingInfo {
    key: *const c_char,
    label: *const c_char,
    description: *const c_char,
    kind: c_int,
    restart: c_int,
    min: f64,
    max: f64,
    step: f64,
    nchoices: c_int,
    choices: *const *const c_char,
    hidden: c_int,
}

#[repr(C)]
struct MtLoader {
    _p: [u8; 0],
}

extern "C" {
    fn mt_core_version() -> *const c_char;
    fn mt_loader_new(opt: *const Options, be: *const Backend) -> *mut MtLoader;
    fn mt_loader_set_config_account(l: *mut MtLoader, key: *const c_char) -> c_int;
    fn mt_loader_free(l: *mut MtLoader);
    fn mt_loader_scan(l: *mut MtLoader) -> c_int;
    fn mt_loader_count(l: *mut MtLoader) -> c_int;
    fn mt_loader_info(l: *mut MtLoader, i: c_int) -> *const RawModInfo;
    fn mt_loader_find(l: *mut MtLoader, id: *const c_char) -> c_int;
    fn mt_loader_set_enabled(l: *mut MtLoader, id: *const c_char, on: c_int) -> c_int;
    fn mt_loader_global_enabled(l: *mut MtLoader, id: *const c_char) -> c_int;
    fn mt_loader_enabled_override(l: *mut MtLoader, id: *const c_char) -> c_int;
    fn mt_loader_clear_enabled_override(l: *mut MtLoader, id: *const c_char) -> c_int;
    fn mt_loader_move(l: *mut MtLoader, id: *const c_char, delta: c_int) -> c_int;
    fn mt_loader_trust_mod(l: *mut MtLoader, id: *const c_char) -> c_int;
    fn mt_loader_gameplay_mods(l: *mut MtLoader, f: extern "C" fn(*mut c_void, *const c_char), user: *mut c_void) -> c_int;
    fn mt_loader_host_mods(l: *mut MtLoader, f: extern "C" fn(*mut c_void, *const c_char), user: *mut c_void) -> c_int;
    fn mt_tag_count() -> c_int;
    fn mt_tag_name(i: c_int) -> *const c_char;
    fn mt_setting_count(l: *mut MtLoader, m: c_int) -> c_int;
    fn mt_setting_info(l: *mut MtLoader, m: c_int, i: c_int) -> *const RawSettingInfo;
    fn mt_setting_get_text(l: *mut MtLoader, m: c_int, i: c_int, out: *mut c_char, n: usize) -> c_int;
    fn mt_setting_get_number(l: *mut MtLoader, m: c_int, i: c_int) -> f64;
    fn mt_setting_set_number(l: *mut MtLoader, m: c_int, i: c_int, v: f64) -> c_int;
    fn mt_setting_set_text(l: *mut MtLoader, m: c_int, i: c_int, v: *const c_char) -> c_int;
    fn mt_setting_is_overridden(l: *mut MtLoader, m: c_int, i: c_int) -> c_int;
    fn mt_setting_clear_override(l: *mut MtLoader, m: c_int, i: c_int) -> c_int;
    fn mt_plan_count(l: *mut MtLoader) -> c_int;
    fn mt_plan_hash(l: *mut MtLoader) -> *const c_char;
    fn mt_plan_write(l: *mut MtLoader, path: *const c_char) -> c_int;
    fn mt_version_satisfies(version: *const c_char, range: *const c_char) -> c_int;
    fn mt_version_compare(a: *const c_char, b: *const c_char) -> c_int;
}

#[derive(Clone, Copy)]
struct Api {
    core_version: unsafe extern "C" fn() -> *const c_char,
    loader_new: unsafe extern "C" fn(*const Options, *const Backend) -> *mut MtLoader,
    loader_set_config_account: unsafe extern "C" fn(*mut MtLoader, *const c_char) -> c_int,
    loader_free: unsafe extern "C" fn(*mut MtLoader),
    loader_scan: unsafe extern "C" fn(*mut MtLoader) -> c_int,
    loader_count: unsafe extern "C" fn(*mut MtLoader) -> c_int,
    loader_info: unsafe extern "C" fn(*mut MtLoader, c_int) -> *const RawModInfo,
    loader_find: unsafe extern "C" fn(*mut MtLoader, *const c_char) -> c_int,
    loader_set_enabled: unsafe extern "C" fn(*mut MtLoader, *const c_char, c_int) -> c_int,
    loader_global_enabled: unsafe extern "C" fn(*mut MtLoader, *const c_char) -> c_int,
    loader_enabled_override: unsafe extern "C" fn(*mut MtLoader, *const c_char) -> c_int,
    loader_clear_enabled_override: unsafe extern "C" fn(*mut MtLoader, *const c_char) -> c_int,
    loader_move: unsafe extern "C" fn(*mut MtLoader, *const c_char, c_int) -> c_int,
    loader_trust_mod: unsafe extern "C" fn(*mut MtLoader, *const c_char) -> c_int,
    loader_gameplay_mods: unsafe extern "C" fn(*mut MtLoader, extern "C" fn(*mut c_void, *const c_char), *mut c_void) -> c_int,
    loader_host_mods: unsafe extern "C" fn(*mut MtLoader, extern "C" fn(*mut c_void, *const c_char), *mut c_void) -> c_int,
    tag_count: unsafe extern "C" fn() -> c_int,
    tag_name: unsafe extern "C" fn(c_int) -> *const c_char,
    setting_count: unsafe extern "C" fn(*mut MtLoader, c_int) -> c_int,
    setting_info: unsafe extern "C" fn(*mut MtLoader, c_int, c_int) -> *const RawSettingInfo,
    setting_get_text: unsafe extern "C" fn(*mut MtLoader, c_int, c_int, *mut c_char, usize) -> c_int,
    setting_get_number: unsafe extern "C" fn(*mut MtLoader, c_int, c_int) -> f64,
    setting_set_number: unsafe extern "C" fn(*mut MtLoader, c_int, c_int, f64) -> c_int,
    setting_set_text: unsafe extern "C" fn(*mut MtLoader, c_int, c_int, *const c_char) -> c_int,
    setting_is_overridden: unsafe extern "C" fn(*mut MtLoader, c_int, c_int) -> c_int,
    setting_clear_override: unsafe extern "C" fn(*mut MtLoader, c_int, c_int) -> c_int,
    plan_count: unsafe extern "C" fn(*mut MtLoader) -> c_int,
    plan_hash: unsafe extern "C" fn(*mut MtLoader) -> *const c_char,
    plan_write: unsafe extern "C" fn(*mut MtLoader, *const c_char) -> c_int,
    version_satisfies: unsafe extern "C" fn(*const c_char, *const c_char) -> c_int,
    version_compare: unsafe extern "C" fn(*const c_char, *const c_char) -> c_int,
}

impl Api {
    const fn builtin() -> Self {
        Self {
            core_version: mt_core_version,
            loader_new: mt_loader_new,
            loader_set_config_account: mt_loader_set_config_account,
            loader_free: mt_loader_free,
            loader_scan: mt_loader_scan,
            loader_count: mt_loader_count,
            loader_info: mt_loader_info,
            loader_find: mt_loader_find,
            loader_set_enabled: mt_loader_set_enabled,
            loader_global_enabled: mt_loader_global_enabled,
            loader_enabled_override: mt_loader_enabled_override,
            loader_clear_enabled_override: mt_loader_clear_enabled_override,
            loader_move: mt_loader_move,
            loader_trust_mod: mt_loader_trust_mod,
            loader_gameplay_mods: mt_loader_gameplay_mods,
            loader_host_mods: mt_loader_host_mods,
            tag_count: mt_tag_count,
            tag_name: mt_tag_name,
            setting_count: mt_setting_count,
            setting_info: mt_setting_info,
            setting_get_text: mt_setting_get_text,
            setting_get_number: mt_setting_get_number,
            setting_set_number: mt_setting_set_number,
            setting_set_text: mt_setting_set_text,
            setting_is_overridden: mt_setting_is_overridden,
            setting_clear_override: mt_setting_clear_override,
            plan_count: mt_plan_count,
            plan_hash: mt_plan_hash,
            plan_write: mt_plan_write,
            version_satisfies: mt_version_satisfies,
            version_compare: mt_version_compare,
        }
    }
}

static CORE: Mutex<()> = Mutex::new(());
static ACTIVE: Mutex<Option<Api>> = Mutex::new(None);

fn lock() -> MutexGuard<'static, ()> {
    CORE.lock().unwrap_or_else(|e| e.into_inner())
}

fn api() -> Api {
    ACTIVE.lock().unwrap_or_else(|e| e.into_inner()).unwrap_or_else(Api::builtin)
}

/// Version compiled statically into this launcher binary.
pub fn builtin_core_version() -> &'static str {
    // SAFETY: mt_core_version returns a static NUL-terminated ASCII literal compiled into the binary.
    unsafe { CStr::from_ptr(mt_core_version()) }.to_str().unwrap_or("0.0.0")
}

/// Version of the currently active Modtopia core (built-in fallback or hot-loaded shared library).
pub fn core_version() -> String {
    text(unsafe { (api().core_version)() })
}

#[cfg(test)]
pub fn is_dynamic() -> bool {
    ACTIVE.lock().unwrap_or_else(|e| e.into_inner()).is_some()
}

mod dynlib {
    use super::Path;
    use std::ffi::c_void;

    #[cfg(windows)]
    mod imp {
        use super::{c_void, Path};
        use std::os::windows::ffi::OsStrExt;
        use windows::core::{PCSTR, PCWSTR};
        use windows::Win32::Foundation::{FreeLibrary, HMODULE};
        use windows::Win32::System::LibraryLoader::{GetProcAddress, LoadLibraryW};

        pub struct Handle(HMODULE);

        pub fn open(path: &Path) -> Result<Handle, String> {
            let wide: Vec<u16> = path.as_os_str().encode_wide().chain(Some(0)).collect();
            let h = unsafe { LoadLibraryW(PCWSTR::from_raw(wide.as_ptr())) }
                .map_err(|e| format!("Could not load {}: {}", path.display(), e))?;
            Ok(Handle(h))
        }

        pub fn sym(h: &Handle, name: &str) -> Result<*const c_void, String> {
            let c = std::ffi::CString::new(name).map_err(|_| format!("Invalid symbol name {name}"))?;
            let p = unsafe { GetProcAddress(h.0, PCSTR::from_raw(c.as_ptr() as *const u8)) }
                .ok_or_else(|| format!("Symbol {name} not exported"))?;
            Ok(p as *const c_void)
        }

        pub fn close(h: Handle) {
            unsafe {
                let _ = FreeLibrary(h.0);
            }
        }
    }

    #[cfg(not(windows))]
    mod imp {
        use super::{c_void, Path};
        use std::os::unix::ffi::OsStrExt;

        pub struct Handle(*mut c_void);

        pub fn open(path: &Path) -> Result<Handle, String> {
            let c = std::ffi::CString::new(path.as_os_str().as_bytes())
                .map_err(|_| format!("Invalid library path {}", path.display()))?;
            let h = unsafe { libc::dlopen(c.as_ptr(), libc::RTLD_NOW | libc::RTLD_LOCAL) };
            if h.is_null() {
                return Err(format!("Could not dlopen {}", path.display()));
            }
            Ok(Handle(h))
        }

        pub fn sym(h: &Handle, name: &str) -> Result<*const c_void, String> {
            let c = std::ffi::CString::new(name).map_err(|_| format!("Invalid symbol name {name}"))?;
            let p = unsafe { libc::dlsym(h.0, c.as_ptr()) };
            if p.is_null() {
                return Err(format!("Symbol {name} not exported"));
            }
            Ok(p as *const c_void)
        }

        pub fn close(h: Handle) {
            unsafe {
                let _ = libc::dlclose(h.0);
            }
        }
    }

    pub use imp::{close, open, sym, Handle};

    pub unsafe fn load_fn<T: Copy>(h: &Handle, name: &str) -> Result<T, String> {
        const { assert!(std::mem::size_of::<T>() == std::mem::size_of::<*const c_void>()) };
        let ptr = sym(h, name)?;
        Ok(std::mem::transmute_copy(&ptr))
    }
}

/// Loads `modtopia.dll` / `libmodtopia.so` / `libmodtopia.dylib` from `dir` and switches the active launcher core to it if its host ABI
/// matches `HOST_ABI_VERSION` and its core version is at least `builtin_core_version()`. Keeps previous handles alive for process lifetime.
pub fn reload_dynamic(dir: &Path) -> Result<String, String> {
    let lib_path = dir.join(shared_library_name());
    if !lib_path.is_file() {
        return Err(format!("{} not found", lib_path.display()));
    }
    let handle = dynlib::open(&lib_path)?;
    let loaded = (|| -> Result<(Api, String), String> {
        // SAFETY: symbol signatures match sdk/include/modtopia/modtopia_host.h under MT_HOST_ABI_VERSION.
        unsafe {
            let abi_fn: unsafe extern "C" fn() -> u32 = dynlib::load_fn(&handle, "mt_host_abi_version")?;
            let abi = abi_fn();
            if abi != HOST_ABI_VERSION {
                return Err(format!("Incompatible Modtopia host ABI {abi} (expected {HOST_ABI_VERSION})"));
            }
            let core_ver_fn: unsafe extern "C" fn() -> *const c_char = dynlib::load_fn(&handle, "mt_core_version")?;
            let dyn_ver = text(core_ver_fn());
            let cmp: unsafe extern "C" fn(*const c_char, *const c_char) -> c_int = dynlib::load_fn(&handle, "mt_version_compare")?;
            let (dv, bv) = (c(&dyn_ver), c(builtin_core_version()));
            if cmp(dv.as_ptr(), bv.as_ptr()) < 0 {
                return Err(format!("Skipping older Modtopia {dyn_ver} (built-in is {})", builtin_core_version()));
            }
            let next = Api {
                core_version: core_ver_fn,
                loader_new: dynlib::load_fn(&handle, "mt_loader_new")?,
                loader_set_config_account: dynlib::load_fn(&handle, "mt_loader_set_config_account")?,
                loader_free: dynlib::load_fn(&handle, "mt_loader_free")?,
                loader_scan: dynlib::load_fn(&handle, "mt_loader_scan")?,
                loader_count: dynlib::load_fn(&handle, "mt_loader_count")?,
                loader_info: dynlib::load_fn(&handle, "mt_loader_info")?,
                loader_find: dynlib::load_fn(&handle, "mt_loader_find")?,
                loader_set_enabled: dynlib::load_fn(&handle, "mt_loader_set_enabled")?,
                loader_global_enabled: dynlib::load_fn(&handle, "mt_loader_global_enabled")?,
                loader_enabled_override: dynlib::load_fn(&handle, "mt_loader_enabled_override")?,
                loader_clear_enabled_override: dynlib::load_fn(&handle, "mt_loader_clear_enabled_override")?,
                loader_move: dynlib::load_fn(&handle, "mt_loader_move")?,
                loader_trust_mod: dynlib::load_fn(&handle, "mt_loader_trust_mod")?,
                loader_gameplay_mods: dynlib::load_fn(&handle, "mt_loader_gameplay_mods")?,
                loader_host_mods: dynlib::load_fn(&handle, "mt_loader_host_mods")?,
                tag_count: dynlib::load_fn(&handle, "mt_tag_count")?,
                tag_name: dynlib::load_fn(&handle, "mt_tag_name")?,
                setting_count: dynlib::load_fn(&handle, "mt_setting_count")?,
                setting_info: dynlib::load_fn(&handle, "mt_setting_info")?,
                setting_get_text: dynlib::load_fn(&handle, "mt_setting_get_text")?,
                setting_get_number: dynlib::load_fn(&handle, "mt_setting_get_number")?,
                setting_set_number: dynlib::load_fn(&handle, "mt_setting_set_number")?,
                setting_set_text: dynlib::load_fn(&handle, "mt_setting_set_text")?,
                setting_is_overridden: dynlib::load_fn(&handle, "mt_setting_is_overridden")?,
                setting_clear_override: dynlib::load_fn(&handle, "mt_setting_clear_override")?,
                plan_count: dynlib::load_fn(&handle, "mt_plan_count")?,
                plan_hash: dynlib::load_fn(&handle, "mt_plan_hash")?,
                plan_write: dynlib::load_fn(&handle, "mt_plan_write")?,
                version_satisfies: dynlib::load_fn(&handle, "mt_version_satisfies")?,
                version_compare: cmp,
            };
            Ok((next, dyn_ver))
        }
    })();

    let (next, dyn_ver) = match loaded {
        Ok(v) => v,
        Err(e) => {
            dynlib::close(handle);
            return Err(e);
        }
    };
    let _core_guard = lock();
    *ACTIVE.lock().unwrap_or_else(|e| e.into_inner()) = Some(next);
    std::mem::forget(handle);
    Ok(dyn_ver)
}

extern "C" fn log_line(_user: *mut c_void, _level: c_int, line: *const c_char) {
    eprintln!("{}", text(line));
}

fn text(p: *const c_char) -> String {
    if p.is_null() {
        return String::new();
    }
    // SAFETY: the core's strings are NUL-terminated and valid until the next call that changes the same mod; this copies at once
    unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned()
}

fn c(s: &str) -> CString {
    CString::new(s.replace('\0', "")).unwrap_or_default()
}

fn c_path(p: &Path) -> CString {
    c(&p.to_string_lossy())
}

/// One mod as the core sees it (MtModInfo), copied.
#[derive(Clone, Debug)]
pub struct ModInfo {
    pub id: String,
    pub name: String,
    pub version: String,
    pub authors: String,
    pub description: String,
    pub license: String,
    /// its file or folder name in mods/
    pub source: String,
    pub flags: i32,
    pub state: i32,
    pub enabled: bool,
    pub global_enabled: bool,
    pub enabled_override: Option<bool>,
    pub message: String,
    pub hook_points: i32,
    pub network: String,
    pub scope: i32,
    pub tags: Vec<String>,
}

/// One setting of a mod (MtSettingInfo) with its value now, copied.
#[derive(Clone, Debug)]
pub struct SettingInfo {
    pub key: String,
    pub label: String,
    pub description: String,
    pub kind: i32,
    pub restart: bool,
    pub min: f64,
    pub max: f64,
    pub step: f64,
    pub choices: Vec<String>,
    /// the value as shown (On / Off, a number, the choice, the text)
    pub text: String,
    /// bool 0/1, the number, or the choice's index
    pub number: f64,
    pub overridden: bool,
}

/// A loader over one mods folder, scanned once when opened. Holds the core's lock until dropped.
pub struct Core {
    l: *mut MtLoader,
    api: Api,
    // the loader keeps pointers to these (modtopia_host.h: "their strings must outlive the loader")
    _strings: Vec<CString>,
    _guard: MutexGuard<'static, ()>,
}

impl Core {
    /// mt_loader_new + mt_loader_scan for `mods_dir`, with the mappings in `mappings_dir`. A missing mods folder scans as no mods.
    pub fn open(mods_dir: &Path, mappings_dir: &Path, host_name: &str, account: Option<&str>) -> Core {
        let guard = lock();
        let api = api();
        let strings = vec![c_path(mods_dir), c_path(mappings_dir), c(host_name), c(game_version()), c(platform_tag())];
        // Mode 2 plans only trusted code without writing disabled preferences during a read.
        let opt = Options {
            mods_dir: strings[0].as_ptr(),
            config_dir: std::ptr::null(),
            cache_dir: std::ptr::null(),
            mappings_dir: strings[1].as_ptr(),
            no_code: 2,
            allowed_code_only: 0,
        };
        let be = Backend {
            size: std::mem::size_of::<Backend>() as u32,
            user: std::ptr::null_mut(),
            host_name: strings[2].as_ptr(),
            game_version: strings[3].as_ptr(),
            game_build_id: std::ptr::null(),
            platform: strings[4].as_ptr(),
            log: Some(log_line),
        };
        // SAFETY: opt and be are valid for the call (the core copies them); the strings they point at live as long as the Core
        let l = unsafe { (api.loader_new)(&opt, &be) };
        assert!(!l.is_null(), "mt_loader_new");
        // SAFETY: the core copies the key before scanning. None explicitly selects global editing.
        let key = account.map(c);
        let selected = unsafe { (api.loader_set_config_account)(l, key.as_ref().map_or(std::ptr::null(), |k| k.as_ptr())) };
        assert_eq!(selected, 0, "validated mod settings account");
        // SAFETY: l is a live loader; -1 (no mods folder) leaves it with no mods, which is what the page shows
        unsafe { (api.loader_scan)(l) };
        Core { l, api, _strings: strings, _guard: guard }
    }

    /// Every mod found: those that load, in load order, then the rest.
    pub fn mods(&self) -> Vec<ModInfo> {
        // SAFETY: l is live; indexes below mt_loader_count are valid; each info is copied before the next call
        let n = unsafe { (self.api.loader_count)(self.l) };
        (0..n)
            .filter_map(|i| {
                let p = unsafe { (self.api.loader_info)(self.l, i) };
                // SAFETY: non-null infos point at the core's MtModInfo for mod i
                let m = unsafe { p.as_ref() }?;
                Some(ModInfo {
                    id: text(m.id),
                    name: text(m.name),
                    version: text(m.version),
                    authors: text(m.authors),
                    description: text(m.description),
                    license: text(m.license),
                    source: text(m.source),
                    flags: m.flags,
                    state: m.state,
                    enabled: m.enabled != 0,
                    global_enabled: unsafe { (self.api.loader_global_enabled)(self.l, m.id) } != 0,
                    enabled_override: match unsafe { (self.api.loader_enabled_override)(self.l, m.id) } { 0 => Some(false), 1 => Some(true), _ => None },
                    message: text(m.message),
                    hook_points: m.hook_points,
                    network: text(m.network),
                    scope: m.scope,
                    tags: text(m.tags).split(',').map(|s| s.trim().to_string()).filter(|s| !s.is_empty()).collect(),
                })
            })
            .collect()
    }

    /// The mod list's index of a mod, or None.
    pub fn find(&self, id: &str) -> Option<i32> {
        let id = c(id);
        // SAFETY: l is live, id is a valid C string for the call
        let i = unsafe { (self.api.loader_find)(self.l, id.as_ptr()) };
        (i >= 0).then_some(i)
    }

    /// The player's switch, saved to mods/modtopia.toml. Err(code) when it cannot be written.
    pub fn set_enabled(&self, id: &str, on: bool) -> Result<(), i32> {
        let id = c(id);
        ok(unsafe { (self.api.loader_set_enabled)(self.l, id.as_ptr(), on as c_int) })
    }
    pub fn clear_enabled_override(&self, id: &str) -> Result<(), i32> {
        ok(unsafe { (self.api.loader_clear_enabled_override)(self.l, c(id).as_ptr()) })
    }

    /// One place earlier (-1) or later (+1) in the player's order, saved.
    pub fn move_by(&self, id: &str, delta: i32) -> Result<(), i32> {
        let id = c(id);
        ok(unsafe { (self.api.loader_move)(self.l, id.as_ptr(), delta) })
    }

    /// Records the player's yes for this mod's code as it is now (known-code.toml). Err(MT_ERR_UNKNOWN) when it has no code.
    pub fn trust_mod(&self, id: &str) -> Result<(), i32> {
        let id = c(id);
        ok(unsafe { (self.api.loader_trust_mod)(self.l, id.as_ptr()) })
    }

    fn collect_scope_mods(&self, f: unsafe extern "C" fn(*mut MtLoader, extern "C" fn(*mut c_void, *const c_char), *mut c_void) -> c_int) -> Vec<String> {
        extern "C" fn add(user: *mut c_void, s: *const c_char) {
            // SAFETY: user is the &mut Vec passed below, alive for the call
            unsafe { &mut *(user as *mut Vec<String>) }.push(text(s));
        }
        let mut out: Vec<String> = Vec::new();
        unsafe { f(self.l, add, &mut out as *mut Vec<String> as *mut c_void) };
        out
    }

    /// "id@version" of every mod with scope = "all" that is on, in load order.
    pub fn gameplay_mods(&self) -> Vec<String> {
        self.collect_scope_mods(self.api.loader_gameplay_mods)
    }

    /// "id@version" of every mod with scope = "host" that is on, in load order.
    pub fn host_mods(&self) -> Vec<String> {
        self.collect_scope_mods(self.api.loader_host_mods)
    }

    /// The settings of mod `m` (its mod list index), with their values now.
    pub fn settings(&self, m: i32) -> Vec<SettingInfo> {
        let n = unsafe { (self.api.setting_count)(self.l, m) };
        (0..n)
            .filter_map(|i| {
                // SAFETY: i below mt_setting_count; the info and its strings are copied before the next call
                let s = unsafe { (self.api.setting_info)(self.l, m, i).as_ref() }?;
                let choices = (0..s.nchoices.max(0) as usize).map(|k| text(unsafe { *s.choices.add(k) })).collect();
                let mut buf = vec![0 as c_char; 512];
                unsafe { (self.api.setting_get_text)(self.l, m, i, buf.as_mut_ptr(), buf.len()) };
                Some(SettingInfo {
                    key: text(s.key),
                    label: text(s.label),
                    description: text(s.description),
                    kind: s.kind,
                    restart: s.restart != 0,
                    min: s.min,
                    max: s.max,
                    step: s.step,
                    choices,
                    text: text(buf.as_ptr()),
                    number: unsafe { (self.api.setting_get_number)(self.l, m, i) },
                    overridden: unsafe { (self.api.setting_is_overridden)(self.l, m, i) } != 0,
                })
            })
            .collect()
    }

    /// A number, bool (0/1) or choice index for setting `i` of mod `m`: clamped by the core and saved to config/<id>.toml.
    pub fn set_number(&self, m: i32, i: i32, v: f64) -> Result<(), i32> {
        ok(unsafe { (self.api.setting_set_number)(self.l, m, i, v) })
    }

    /// A text, key, or choice by its name, saved.
    pub fn set_text(&self, m: i32, i: i32, v: &str) -> Result<(), i32> {
        let v = c(v);
        ok(unsafe { (self.api.setting_set_text)(self.l, m, i, v.as_ptr()) })
    }
    pub fn clear_setting_override(&self, m: i32, i: i32) -> Result<(), i32> {
        ok(unsafe { (self.api.setting_clear_override)(self.l, m, i) })
    }

    /// How many hook points the mods that are on need for this game version.
    pub fn plan_count(&self) -> i32 {
        unsafe { (self.api.plan_count)(self.l) }
    }

    /// The plan's SHA-256 hex; "" when there are no points.
    pub fn plan_hash(&self) -> String {
        text(unsafe { (self.api.plan_hash)(self.l) })
    }

    /// Writes the hooks file ("modtopia hooks 1"). Err(-1) when it cannot be written.
    pub fn plan_write(&self, path: &Path) -> Result<(), i32> {
        let p = c_path(path);
        ok(unsafe { (self.api.plan_write)(self.l, p.as_ptr()) })
    }
}

impl Drop for Core {
    fn drop(&mut self) {
        // SAFETY: l came from mt_loader_new and is freed once; no code was loaded (no_code), so nothing outlives it
        unsafe { (self.api.loader_free)(self.l) };
    }
}

fn ok(r: c_int) -> Result<(), i32> {
    if r == 0 {
        Ok(())
    } else {
        Err(r)
    }
}

// The version functions are pure (mt_version.c keeps no state): no lock, so they work while a Core is open.

/// mt_version_satisfies: Some(true/false), None for a malformed version or range.
pub fn version_satisfies(version: &str, range: &str) -> Option<bool> {
    let (v, r) = (c(version), c(range));
    match unsafe { (api().version_satisfies)(v.as_ptr(), r.as_ptr()) } {
        1 => Some(true),
        0 => Some(false),
        _ => None,
    }
}

/// Canonical tag IDs from the Modtopia core's shared taxonomy (pure static table).
pub fn known_tags() -> Vec<String> {
    let a = api();
    let n = unsafe { (a.tag_count)() };
    (0..n).map(|i| text(unsafe { (a.tag_name)(i) })).filter(|s| !s.is_empty()).collect()
}

/// mt_version_compare: semantic version precedence.
pub fn version_compare(a: &str, b: &str) -> Ordering {
    let (a, b) = (c(a), c(b));
    unsafe { (api().version_compare)(a.as_ptr(), b.as_ptr()) }.cmp(&0)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mods_are_planned_for_the_dump_build() {
        assert_eq!(game_version_of("201"), "2.0.1");
        assert_eq!(game_version_of("300"), "3.0.0");
        assert_eq!(game_version_of(""), "3.0.0", "no dump saved, or one that cannot be told: the main version");
    }

    #[test]
    fn builtin_core_reports_version_and_missing_dynamic_keeps_fallback() {
        assert!(!builtin_core_version().is_empty());
        assert_eq!(core_version(), builtin_core_version());
        assert!(!known_tags().is_empty());
        let missing = std::env::temp_dir().join("recompia-no-such-modtopia-dir");
        assert!(reload_dynamic(&missing).is_err());
        if let Some(dir) = std::env::var_os("MODTOPIA_TEST_DLL_DIR") {
            let ver = reload_dynamic(Path::new(&dir)).expect("reload_dynamic with MODTOPIA_TEST_DLL_DIR");
            assert!(!ver.is_empty());
            assert!(is_dynamic());
        }
    }
}
