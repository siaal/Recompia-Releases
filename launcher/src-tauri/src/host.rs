// SPDX-License-Identifier: GPL-3.0-or-later
//! What the launcher does differently on each system: the game is a native program everywhere now (pkp.exe on Windows, pkp on Linux
//! and macOS), so every host decision below has one branch for Windows and one for the POSIX builds.
//!
//! Windows: the release's Windows tools run and pkp.exe starts directly. Linux and macOS: the launcher is a native program (Tauri
//! draws it with WebKitGTK, or with WKWebView on macOS), and the tools that only prepare files run as native programs from `tools/`:
//! Python 3.13 with lz4 and capstone (pkp_build.py, the lifter, extract_corpus.py), and Zig 0.17.0 on Linux, which links `pkp`
//! against the runtime library. `prepare_tools` (host_tools.rs) fetches them once, each pinned by size and SHA-256; macOS compiles
//! with Apple clang and needs no Zig. Nothing runs through Proton or Wine any more: the shader translator, the harness and the game are host programs.
//! Its crate-local imports are download.rs (which has none) and the modules the native Set up walks (paths, settings, gamebuild, dump,
//! config, shaders); the two examples declare the same module set the binary does, so they compile the same code.

use std::path::{Path, PathBuf};
use std::process::{Child, Command};
use std::sync::atomic::AtomicBool;

#[path = "host_memory.rs"]
pub mod memory;

#[path = "host_tools.rs"]
mod tools;
pub use tools::{prepare_tools, tools_dir_for};

/// macOS and Linux run the game as the native binary built from this tree: there is no pkp.exe, no Proton and none of the
/// release's Windows tools (Python, Zig, the shader translator), so every host decision below has this one branch.
pub fn native_game() -> bool {
    cfg!(any(target_os = "macos", target_os = "linux"))
}

/// The game executable in `dir`: `pkp` on macOS and Linux, `pkp.exe` everywhere else.
pub fn game_exe(dir: &Path) -> PathBuf {
    dir.join(if native_game() { "pkp" } else { "pkp.exe" })
}

/// The runtime library the game loads from its own folder (release model (b)): pkp_rt.dll, libpkp_rt.dylib, libpkp_rt.so.
pub fn runtime_lib_name() -> &'static str {
    if cfg!(windows) {
        "pkp_rt.dll"
    } else if cfg!(target_os = "macos") {
        "libpkp_rt.dylib"
    } else {
        "libpkp_rt.so"
    }
}

pub fn runtime_lib(dir: &Path) -> PathBuf {
    dir.join(runtime_lib_name())
}

/// The twin of the runtime library for the frozen 2.0.1a build (same API number, same folder): a game exe linked from a 2.0.1a
/// dump loads it by this name, a 3.0.0 exe loads `runtime_lib_name`. Packages and folders without it are 3.0.0-only.
pub fn runtime_twin_name() -> &'static str {
    if cfg!(windows) {
        "pkp_rt201.dll"
    } else if cfg!(target_os = "macos") {
        "libpkp_rt201.dylib"
    } else {
        "libpkp_rt201.so"
    }
}

pub fn runtime_twin(dir: &Path) -> PathBuf {
    dir.join(runtime_twin_name())
}

/// The runtime library the exe of the saved dump's build needs (`dump::saved_build`: "201" is the frozen build; "300", empty and
/// anything unknown take the default). The dump decides, not the folder: a folder can hold both files.
pub fn runtime_lib_for(dir: &Path, build: &str) -> PathBuf {
    dir.join(runtime_name_for(build))
}

pub fn runtime_name_for(build: &str) -> &'static str {
    if build == "201" {
        runtime_twin_name()
    } else {
        runtime_lib_name()
    }
}

/// The GPU model the shader translator is asked for: MoltenVK on macOS (its limits and precision), the desktop Vulkan driver
/// everywhere else. Same values the release's Windows setup passes.
pub fn harness_host() -> &'static str {
    if cfg!(target_os = "macos") {
        "moltenvk"
    } else {
        "desktop"
    }
}

/// The file the game build's link step takes the runtime from, relative to the package's tools folder.
pub fn runtime_lib_rel() -> &'static str {
    if cfg!(windows) {
        "build/sdk/pkp_rt.lib"
    } else if cfg!(target_os = "macos") {
        "build/sdk/libpkp_rt.dylib"
    } else {
        "build/sdk/libpkp_rt.so"
    }
}

/// The decoder libraries pkp_rt.dll loads at run time next to the game (astcdec-*-shared.dll). macOS samples ASTC in Metal and
/// Linux decodes with the astcenc that is linked into the runtime, so only Windows has them.
pub fn has_decoder_dlls() -> bool {
    cfg!(windows)
}

/// Linux and macOS: the hidden run Windows does at Set up (shaders::warm_up). The romfs corpus cannot hold the blocks the game builds
/// while it runs, so one headless run collects them and the translator merges them: without it the first real start draws
/// with unlinked programs (models that never appear). A scratch save folder, so the player's own save is never touched.
pub fn native_warm_up(game_dir: &Path, cancel: &std::sync::atomic::AtomicBool, gentle: bool, log: Option<&crate::shaders::LogFn>) -> Result<Option<String>, String> {
    use std::sync::atomic::Ordering;
    let exe = game_exe(game_dir);
    if !exe.is_file() {
        return Ok(None);
    }
    let scratch = crate::shaders::cache_dir(game_dir).join("warmup");
    let _ = std::fs::remove_dir_all(&scratch);
    std::fs::create_dir_all(scratch.join("save")).map_err(|e| format!("cannot create {}: {}", scratch.display(), e))?;
    let mut child = command(&exe)
        .current_dir(game_dir)
        .arg("--headless")
        .args(["--max-seconds", &crate::shaders::WARMUP_SECONDS.to_string()])
        .arg("--log")
        .arg(scratch.join("warmup.log"))
        // environment variables win over pkp.ini, as in the Windows warm-up
        .env("NXRT_FS_SAVE_DIR", scratch.join("save"))
        .env("NXRT_NVN_DUMP_MISSING", crate::shaders::MISSING_REL)
        .env("NXRT_AUDIO_SINK", "null")
        .stdout(std::process::Stdio::null())
        .stderr(std::process::Stdio::null())
        .spawn()
        .map_err(|e| format!("could not start the warm-up run: {}", e))?;
    // the run ends with the exit code 124 when --max-seconds is up; a crash only means fewer blocks were collected
    let limit = std::time::Duration::from_secs(crate::shaders::WARMUP_SECONDS as u64 + 240);
    let start = std::time::Instant::now();
    let started_at = std::time::SystemTime::now();
    let mut status = None;
    loop {
        if cancel.load(Ordering::SeqCst) {
            let _ = child.kill();
            let _ = child.wait();
            let _ = std::fs::remove_dir_all(&scratch);
            return Err("cancelled".into());
        }
        if let Ok(Some(s)) = child.try_wait() {
            status = Some(s);
            break;
        }
        if start.elapsed() > limit {
            let _ = child.kill();
            let _ = child.wait();
            break;
        }
        std::thread::sleep(std::time::Duration::from_millis(500));
    }
    let ended = WarmUpEnd {
        code: status.and_then(|s| s.code()),
        signal: status.and_then(exit_signal),
        killed: status.is_none(),
        seconds: start.elapsed().as_secs(),
        froze: freeze_report_since(game_dir, started_at),
    };
    // a run that froze or stopped early collected only what it reached: said in setup.log, which otherwise read "No shader
    // was missing" for any end (#1163)
    if let Some(log) = log {
        log(&format!("[warmup] {}", ended.describe()));
    }
    // kept beside the cache: a warm-up that collects nothing leaves no other trace of why (#727)
    let _ = std::fs::rename(scratch.join("warmup.log"), crate::shaders::cache_dir(game_dir).join("warmup.log"));
    let _ = std::fs::remove_dir_all(&scratch);
    let line = native_translate_shaders(game_dir, cancel, gentle, log)?;
    Ok(line.or_else(|| (!ended.clean()).then(|| format!("The warm-up run {}. Shaders it did not reach are prepared the first time the game needs them.", ended.short()))))
}

/// How the warm-up's game run ended. 124 is the clean end: --max-seconds was up (pkp_main deadline_thread).
struct WarmUpEnd {
    code: Option<i32>,
    signal: Option<i32>,
    /// still running at the launcher's own limit
    killed: bool,
    seconds: u64,
    /// the report the freeze watchdog wrote during the run, if any
    froze: Option<PathBuf>,
}

impl WarmUpEnd {
    fn clean(&self) -> bool {
        self.code == Some(124) && self.froze.is_none()
    }

    fn short(&self) -> String {
        if self.froze.is_some() {
            format!("froze after {} s", self.seconds)
        } else if self.killed {
            format!("was stopped after {} s", self.seconds)
        } else if let Some(sig) = self.signal {
            format!("crashed after {} s (signal {sig})", self.seconds)
        } else {
            match self.code {
                Some(124) => format!("finished after {} s", self.seconds),
                Some(c) => format!("stopped after {} s (exit code {c})", self.seconds),
                None => format!("ended after {} s", self.seconds),
            }
        }
    }

    fn describe(&self) -> String {
        let mut s = format!("warm-up run {}", self.short());
        if let Some(p) = &self.froze {
            s += &format!("; freeze report {}", p.display());
        }
        if !self.clean() {
            s += &format!(" (a clean run lasts {} s and ends with exit code 124); its log is shader_cache/warmup.log", crate::shaders::WARMUP_SECONDS);
        }
        s
    }
}

#[cfg(unix)]
fn exit_signal(s: std::process::ExitStatus) -> Option<i32> {
    std::os::unix::process::ExitStatusExt::signal(&s)
}

#[cfg(not(unix))]
fn exit_signal(_: std::process::ExitStatus) -> Option<i32> {
    None
}

/// A freeze report in `game_dir` written since `since`: the game's name, or the runtime library's that runtimes before
/// #1163 gave it on Linux and macOS.
fn freeze_report_since(game_dir: &Path, since: std::time::SystemTime) -> Option<PathBuf> {
    ["pkp_freeze.txt", "libpkp_rt_freeze.txt"].iter().map(|n| game_dir.join(n)).find(|p| {
        std::fs::metadata(p).and_then(|m| m.modified()).is_ok_and(|t| t >= since)
    })
}

/// Linux and macOS, before every Play: what shaders::prepare is on Windows. A cache that never received a run-time block (Set up's
/// warm-up was cancelled, crashed or collected nothing) gets the warm-up once more here, else the first start draws those blocks
/// with unlinked programs (black models, missing parts: #727) until the launcher translates them after it. Otherwise the blocks an
/// earlier run dumped and left untranslated (a crash, a start without the launcher) are translated.
pub fn native_prepare(game_dir: &Path, gentle: bool) -> Result<Option<String>, String> {
    let cancel = AtomicBool::new(false);
    if native_needs_warm_up(game_dir) {
        // once: a game that never dumps a block in the opening must not cost a minute on every start
        let _ = std::fs::write(crate::shaders::cache_dir(game_dir).join("warmup_tried"), "");
        return native_warm_up(game_dir, &cancel, gentle, None);
    }
    native_translate_shaders(game_dir, &cancel, gentle, None)
}

/// True while results.tsv holds no more rows than the romfs corpus Set up translated (no run-time block ever arrived) and Play
/// has not retried the warm-up yet. A cache with no setup.json is not judged.
pub fn native_needs_warm_up(game_dir: &Path) -> bool {
    let blocks = crate::shaders::read_marker(game_dir).blocks;
    if blocks == 0 || crate::shaders::cache_dir(game_dir).join("warmup_tried").is_file() {
        return false;
    }
    let rows = std::fs::read(game_dir.join(crate::shaders::SPIRV_REL).join("results.tsv"))
        .map(|t| t.iter().filter(|&&b| b == b'\n').count().saturating_sub(1))
        .unwrap_or(0);
    rows <= blocks
}

/// Linux and macOS: the shader cache is built by the C# harness in `tools/shaders`, not by the release's Windows tools. Runs it over
/// the corpus the game dumped (`[nvn] dump_missing`, shaders::MISSING_REL), writing `<game>/shader_cache/spirv`.
/// Returns the harness's last line, or None when there is nothing to translate or no harness to run.
pub fn native_translate_shaders(game_dir: &Path, cancel: &AtomicBool, gentle: bool, log: Option<&crate::shaders::LogFn>) -> Result<Option<String>, String> {
    // The game writes the blocks it has no translation for to [nvn] dump_missing, which Set up sets to shader_cache/missing
    // (shaders::MISSING_REL). This used to read shader_corpus, a folder only the development ini ever used, so the blocks the
    // game dumped were never translated and every one of them stayed an unlinked program (black geometry, missing prompts).
    let corpus = game_dir.join(crate::shaders::MISSING_REL);
    if !corpus.join("manifest.tsv").is_file() {
        return Ok(None);
    }
    let cache = game_dir.join("shader_cache").join("spirv");
    let dll = std::env::var_os("PKP_SPIRV_HARNESS")
        .map(PathBuf::from)
        .or_else(|| {
            // the game folder's tools/, then the launcher's own (the package ships tools/harness)
            [game_dir.join("tools"), crate::paths::exe_dir().join("tools")]
                .into_iter()
                .flat_map(|t| [t.join("harness").join("spirv_harness.dll"), t.join("spirv_harness.dll")])
                .find(|p| p.is_file())
        })
        .or_else(|| {
            // a development tree: the launcher sits in work/play, the harness in tools/shaders/build
            let mut dir = std::env::current_exe().ok()?.parent()?.to_path_buf();
            for _ in 0..6 {
                let p = dir.join("tools").join("shaders").join("build").join("bin").join("Release").join("net10.0").join("spirv_harness.dll");
                if p.is_file() {
                    return Some(p);
                }
                if !dir.pop() {
                    break;
                }
            }
            None
        });
    let Some(dll) = dll else {
        return Err("the shader translator (spirv_harness.dll) was not found: set PKP_SPIRV_HARNESS or put it in <game>/tools".into());
    };
    // Into a scratch folder, never straight into the cache: the harness writes results.tsv for the blocks it was given, so a
    // translation of the dumped shaders alone would replace the cache's table with just those (it did: a full 99,012-row
    // table became 6,064 after one Play). The new rows are merged below.
    let scratch = game_dir.join("shader_cache").join(".translate");
    let _ = std::fs::remove_dir_all(&scratch);
    std::fs::create_dir_all(&scratch).map_err(|e| format!("cannot create {}: {}", scratch.display(), e))?;
    let mut last = String::new();
    match crate::harness::run_native(&dll, &corpus, &scratch, cancel, gentle, log, |line| {
        if !line.trim().is_empty() { last = line.to_string(); }
    }) {
        Ok(true) => {}
        result => {
            let _ = std::fs::remove_dir_all(&scratch);
            return Err(result.err().unwrap_or_else(|| "cancelled".into()));
        }
    }
    let merged = merge_translation(&scratch, &cache);
    // The scratch's results.tsv says which blocks failed: keep the folder for the next run only if some did.
    let failed = std::fs::read_to_string(scratch.join("results.tsv"))
        .map(|t| t.lines().skip(1).filter(|l| l.split('\t').nth(4).is_some_and(|s| s != "ok")).count())
        .unwrap_or(1);
    let _ = std::fs::remove_dir_all(&scratch);
    if failed == 0 {
        let _ = std::fs::remove_dir_all(&corpus);
    }
    merged.map(|n| Some(if n > 0 { format!("{}: {} new shaders merged into the cache", last, n) } else { last }))
}

/// Moves what `scratch` translated into `cache` without losing the rows the cache already had: the .spv files are copied
/// (a hash already there is left alone) and the new rows are appended to results.tsv.
fn merge_translation(scratch: &Path, cache: &Path) -> Result<usize, String> {
    use std::collections::HashSet;
    let table = cache.join("results.tsv");
    let header = "hash\tgroup\tstage\tstages_using\tstatus\tms\tspv_bytes\tresources\ttranslator_messages\terror\tdraw_time_queries\tglslc_reflection";
    let existing_text = std::fs::read_to_string(&table).unwrap_or_default();
    let mut known: HashSet<String> = HashSet::new();
    for line in existing_text.lines().skip(1) {
        if let Some(h) = line.split('\t').next() {
            if !h.is_empty() {
                known.insert(h.to_string());
            }
        }
    }
    let fresh = std::fs::read_to_string(scratch.join("results.tsv")).map_err(|e| format!("the translator wrote no results.tsv: {}", e))?;
    let mut added_rows = String::new();
    let mut n = 0usize;
    for line in fresh.lines().skip(1) {
        let h = line.split('\t').next().unwrap_or("");
        if h.is_empty() || !known.insert(h.to_string()) {
            continue;
        }
        let src = scratch.join(format!("{}.spv", h));
        if src.is_file() {
            let _ = std::fs::copy(&src, cache.join(format!("{}.spv", h)));
        }
        added_rows.push_str(line);
        added_rows.push('\n');
        n += 1;
    }
    if n > 0 {
        use std::io::Write;
        let mut f = std::fs::OpenOptions::new().create(true).append(true).open(&table).map_err(|e| format!("cannot write {}: {}", table.display(), e))?;
        if existing_text.is_empty() {
            f.write_all(format!("{}\n", header).as_bytes()).map_err(|e| e.to_string())?;
        }
        f.write_all(added_rows.as_bytes()).map_err(|e| format!("cannot write {}: {}", table.display(), e))?;
    }
    Ok(n)
}

/// The tools the Linux and macOS setup runs: the repository's Python (with lz4) and the C# shader harness.
pub struct SetupTools {
    pub python: PathBuf,
    pub extract: PathBuf,
    pub harness: PathBuf,
}

/// A path relative to the development tree, searched upward from the launcher (the release layout puts the same files
/// under <game>/tools instead).
fn find_up(rel: &str) -> Option<PathBuf> {
    let mut dir = std::env::current_exe().ok()?.parent()?.to_path_buf();
    for _ in 0..6 {
        let p = dir.join(rel);
        if p.exists() {
            return Some(p);
        }
        if !dir.pop() {
            break;
        }
    }
    None
}

pub fn native_setup_tools(game_dir: &Path) -> Result<SetupTools, String> {
    // The game folder's tools/ first (a tree that keeps them there), then the launcher's own (the package ships them in
    // Contents/MacOS/tools), then upward from the exe (a development checkout).
    let local = |rel: &str| {
        [game_dir.join("tools").join(rel), crate::paths::exe_dir().join("tools").join(rel)].into_iter().find(|p| p.exists())
    };
    let python = std::env::var_os("PKP_SETUP_PYTHON")
        .map(PathBuf::from)
        .or_else(|| {
            // the Python prepare_tools fetched: into the game folder on macOS (the bundle is read only), next to the
            // AppImage on Linux. The bundle's copy is checked second, for a package that still carries one.
            [crate::host::tools_dir_for(game_dir), crate::paths::exe_dir().join("tools")]
                .into_iter()
                .map(|t| python(&t))
                .find(|p| p.is_file())
        })
        .or_else(|| local("python3"))
        .or_else(|| find_up("tools/.venv/bin/python3"))
        .unwrap_or_else(|| PathBuf::from("python3"));
    let extract = std::env::var_os("PKP_EXTRACT_CORPUS")
        .map(PathBuf::from)
        // tools/shaders/ is the Linux package's layout (make-linux.sh, checked by release.yml) and the Windows one;
        // tools/ itself is the macOS payload's (make-payload.sh)
        .or_else(|| local("shaders/extract_corpus.py"))
        .or_else(|| local("extract_corpus.py"))
        .or_else(|| find_up("tools/shaders/ampere/extract_corpus.py"))
        .ok_or("extract_corpus.py was not found (set PKP_EXTRACT_CORPUS, or put it in <game>/tools/shaders)")?;
    let harness = std::env::var_os("PKP_SPIRV_HARNESS")
        .map(PathBuf::from)
        .or_else(|| local("harness/spirv_harness.dll"))
        .or_else(|| local("spirv_harness.dll"))
        .or_else(|| find_up("tools/shaders/build/bin/Release/net10.0/spirv_harness.dll"))
        .ok_or("spirv_harness.dll was not found (set PKP_SPIRV_HARNESS, or put it in <game>/tools)")?;
    Ok(SetupTools { python, extract, harness })
}

/// With pkp.ini in place, fetch the native tools, build pkp (release model b), then prepare the shader corpus. Progress is
/// (phase, done, total, message), as the shader job's own.
pub fn native_set_up_install(
    dir: &Path,
    options: crate::gamebuild::Options,
    gentle: bool,
    save_dir: Option<PathBuf>,
    log: Option<&crate::shaders::LogFn>,
    cancel: &std::sync::atomic::AtomicBool,
    progress: &mut dyn FnMut(&str, u64, u64, &str),
) -> Result<usize, String> {
    let tools_dir = crate::paths::exe_dir().join("tools");
    let writable = tools_dir_for(dir);
    if crate::gamebuild::is_package_b(&tools_dir) {
        // Linux and macOS fetch their native tools once (Python with lz4 and capstone; macOS compiles with Apple clang)
        let ready = prepare_tools(&writable, cancel, &mut |done, total, message| progress("tools", done, total, &message))?;
        if !ready {
            return Err("Setup paused.".into());
        }
        if !crate::gamebuild::is_built(dir, &tools_dir, options) {
            let tools = crate::gamebuild::find_tools(&tools_dir, dir)?;
            let exefs = native_exefs(dir);
            let jobs = std::thread::available_parallelism().map(|n| n.get().saturating_sub(1).max(1)).unwrap_or(2);
            let job = crate::gamebuild::Job {
                game_dir: dir.to_path_buf(),
                exefs,
                jobs,
                idle: false,
                log: None,
                prepare: false,
                options,
                save_dir,
            };
            let built = crate::gamebuild::run(&job, &tools, cancel, |t| progress(&t.phase, t.done, t.total, &t.message))?;
            if !built {
                return Err("Setup paused.".into());
            }
        }
    }
    native_set_up(dir, cancel, gentle, log, progress)
}

/// Linux and macOS: the exefs the game build reads, `[fs] exefs` of the pkp.ini Set up wrote (relative to the game folder).
pub fn native_exefs(dir: &Path) -> PathBuf {
    let ini = crate::settings::read(dir);
    let p = PathBuf::from(ini.pkp.get("fs.exefs").cloned().unwrap_or_default());
    if p.is_absolute() { p } else { dir.join(p) }
}

/// Linux and macOS: extract the game's shader corpus from its RomFS (extract_corpus.py) and translate every block
/// (spirv_harness), then mark the cache complete. The game build is `native_set_up_install`'s step, before this one.
pub fn native_set_up(
    game_dir: &Path,
    cancel: &std::sync::atomic::AtomicBool,
    gentle: bool,
    log: Option<&crate::shaders::LogFn>,
    progress: &mut dyn FnMut(&str, u64, u64, &str),
) -> Result<usize, String> {
    let cfg = crate::settings::read(game_dir);
    let get = |k: &str| cfg.pkp.get(k).map(String::as_str).filter(|v| !v.is_empty()).map(str::to_string);
    // The ini's paths may be relative to the game folder (the runtime resolves them itself); the extractor and the harness
    // are separate processes started from the launcher's own folder, so they need absolute ones.
    let resolve = |p: String| {
        let pb = std::path::PathBuf::from(&p);
        if pb.is_absolute() {
            pb
        } else {
            game_dir.join(pb)
        }
    };
    let romfs = resolve(get("fs.romfs").ok_or("pkp.ini has no [fs] romfs")?);
    let exefs = resolve(get("fs.exefs").ok_or("pkp.ini has no [fs] exefs")?);
    let t = native_setup_tools(game_dir)?;
    let cache = crate::shaders::cache_dir(game_dir);
    let corpus = cache.join("corpus");
    let spirv = cache.join("spirv");
    std::fs::create_dir_all(&corpus).map_err(|e| format!("cannot make {}: {}", corpus.display(), e))?;
    std::fs::create_dir_all(&spirv).map_err(|e| format!("cannot make {}: {}", spirv.display(), e))?;

    progress("extract", 0, 0, "Finding the game's shaders in its RomFS...");
    let out = command(&t.python)
        .arg("-I").arg("-B")
        .arg(&t.extract)
        .arg("--romfs")
        .arg(&romfs)
        .arg("--main")
        .arg(Path::new(&exefs).join("main"))
        .arg("--out")
        .arg(&corpus)
        .args(["--jobs", "4"])
        .output()
        .map_err(|e| format!("could not run the corpus extractor: {}", e))?;
    if !out.status.success() {
        let err = String::from_utf8_lossy(&out.stderr);
        return Err(format!("the corpus extractor failed ({}): {}", t.python.display(), err.lines().last().unwrap_or("")));
    }
    let blocks = std::fs::read_to_string(corpus.join("unique.tsv"))
        .map(|t| t.lines().count().saturating_sub(1))
        .unwrap_or(0);
    if blocks == 0 {
        return Err("the corpus extractor found no shader blocks".into());
    }

    // A cache with translations already (a finished run, an earlier version's cache, one made before the marker was written) gets
    // only the blocks it has no row for, never all of them again: the corpus grows under a finished cache (since #964 it holds the
    // romfs root's link data, 239 blocks more for 2.0.1), and comparing counts here translated all 99,251 again. Through a scratch
    // folder: a harness run writes results.tsv for the blocks it was given, so it never runs over the cache's own folder then.
    if let Ok(table) = std::fs::read_to_string(spirv.join("results.tsv")) {
        let have: std::collections::HashSet<&str> = table.lines().skip(1).filter_map(|l| l.split('\t').next()).collect();
        let list = std::fs::read_to_string(corpus.join("unique.tsv")).map_err(|e| format!("cannot read the corpus list: {}", e))?;
        let mut lines = list.lines();
        let header = lines.next().unwrap_or("");
        let todo: Vec<&str> = lines.filter(|l| !l.is_empty() && !have.contains(l.split('\t').next().unwrap_or(""))).collect();
        if !todo.is_empty() {
            if let Some(l) = log {
                l(&format!("{} of {} shader blocks are not in the cache yet: translating those", todo.len(), blocks));
            }
            std::fs::write(corpus.join("unique.tsv"), format!("{}\n{}\n", header, todo.join("\n")))
                .map_err(|e| format!("cannot write the corpus list: {}", e))?;
            let scratch = crate::shaders::cache_dir(game_dir).join(".translate");
            let _ = std::fs::remove_dir_all(&scratch);
            std::fs::create_dir_all(&scratch).map_err(|e| format!("cannot create {}: {}", scratch.display(), e))?;
            let n = todo.len() as u64;
            progress("translate", 0, n, &format!("Translating {} shaders...", n));
            let completed = crate::harness::run_native(&t.harness, &corpus, &scratch, cancel, gentle, log, |line| {
                if let Some(done) = line.trim().split_once('/').and_then(|(d, _)| d.trim().parse::<u64>().ok()) {
                    progress("translate", done.min(n), n, &format!("Translating shaders: {} of {}...", done.min(n), n));
                }
            })?;
            if !completed {
                let _ = std::fs::remove_dir_all(&scratch);
                return Err("cancelled".into());
            }
            let merged = merge_translation(&scratch, &spirv);
            let _ = std::fs::remove_dir_all(&scratch);
            merged?;
        } else {
            progress("translate", blocks as u64, blocks as u64, "Every shader is translated already.");
        }
        warm_up_run(game_dir, cancel, gentle, log, progress);
        crate::shaders::mark_complete(game_dir, &romfs.to_string_lossy(), blocks)?;
        return Ok(blocks);
    }

    progress("translate", 0, blocks as u64, &format!("Translating {} shaders...", blocks));
    let completed = crate::harness::run_native(&t.harness, &corpus, &spirv, cancel, gentle, log, |line| {
        if let Some((n, _)) = line.trim().split_once('/') {
            if let Ok(done) = n.trim().parse::<u64>() {
                let done = done.min(blocks as u64);
                progress("translate", done, blocks as u64, &format!("Translating shaders: {} of {}...", done, blocks));
            }
        }
    })?;
    if !completed { return Err("cancelled".into()); }
    warm_up_run(game_dir, cancel, gentle, log, progress);
    crate::shaders::mark_complete(game_dir, &romfs.to_string_lossy(), blocks)?;
    Ok(blocks)
}

/// The warm-up as Set up reports it: a phase of its own, and a failure is only a message (the first Play then collects the
/// blocks and the launcher translates them when it exits, as it always did).
fn warm_up_run(game_dir: &Path, cancel: &std::sync::atomic::AtomicBool, gentle: bool, log: Option<&crate::shaders::LogFn>, progress: &mut dyn FnMut(&str, u64, u64, &str)) {
    progress("warmup", 0, 0, "Playing the opening once, to collect the shaders it builds...");
    match native_warm_up(game_dir, cancel, gentle, log) {
        Ok(Some(line)) => progress("warmup", 1, 1, &line),
        Ok(None) => progress("warmup", 1, 1, "No shader was missing."),
        Err(e) if e == "cancelled" => {}
        Err(e) => progress("warmup", 1, 1, &format!("The warm-up run did not finish: {}", e)),
    }
}

/// macOS: the share of physical memory that is free (free + inactive + speculative pages), 0..1. None elsewhere. The
/// launcher stops the game below 10 %: on a 16 GB host the game's world load reaches ~7 GB and macOS must keep room to
/// compress and swap, or the whole machine stops responding (a hard reboot, twice).
#[cfg(target_os = "macos")]
pub fn free_memory_ratio() -> Option<f64> {
    let m = memory::probe()?;
    (m.total > 0).then_some(m.available as f64 / m.total as f64)
}

/// The kernel's memory-pressure level on macOS: 1 normal, 2 warning, 4 critical (kern.memorystatus_vm_pressure_level).
/// The free ratio alone missed a crash: the game sat at 7.8 GB with a few GB of inactive file cache (so the ratio read ~25 %)
/// while the kernel was already refusing to fault pages in, and the GPU driver took a SIGBUS inside vkQueueSubmit.
#[cfg(target_os = "macos")]
pub fn memory_pressure_level() -> Option<i32> {
    let mut level: i32 = 0;
    let mut len = std::mem::size_of::<i32>();
    let rc = unsafe {
        libc::sysctlbyname(c"kern.memorystatus_vm_pressure_level".as_ptr(), &mut level as *mut _ as *mut _, &mut len, std::ptr::null_mut(), 0)
    };
    (rc == 0).then_some(level)
}

/// True when the game must be stopped to keep the machine alive. Critical pressure, or under 6 % free: the game needs
/// ~9 GB and a 16 GB host has to compress/swap the rest, so a warning-level stop would kill it every time it loads the
/// world (the disk has room for swap; the kernel's critical level is the real danger sign).
#[cfg(target_os = "macos")]
pub fn memory_is_short() -> bool {
    let ratio = free_memory_ratio();
    let level = memory_pressure_level();
    level.is_some_and(|l| l >= 4) || ratio.is_some_and(|f| f < 0.06)
}

/// macOS: the kernel's pressure level and the free share, for a log line when a tool dies of a signal. None elsewhere.
#[cfg(target_os = "macos")]
pub fn memory_state_note() -> Option<String> {
    let level = memory_pressure_level().map_or("unknown".to_string(), |l| match l {
        1 => "normal".to_string(),
        2 => "warning".to_string(),
        4 => "critical".to_string(),
        n => format!("level {n}"),
    });
    let free = free_memory_ratio().map_or("unknown".to_string(), |f| format!("{:.0} %", f * 100.0));
    Some(format!("pressure {level}, free {free}"))
}

#[cfg(not(target_os = "macos"))]
pub fn memory_state_note() -> Option<String> {
    None
}

/// Windows and Linux: nothing to watch here -- the game's own memguard ([memory] limit_gb) is the guard.
#[cfg(not(target_os = "macos"))]
pub fn memory_is_short() -> bool {
    false
}

/// What to call this system in messages and logs.
pub fn os_name() -> &'static str {
    if cfg!(windows) {
        "Windows"
    } else if cfg!(target_os = "macos") {
        "macOS"
    } else {
        "Linux"
    }
}

/// What to call the game in messages.
pub fn game_exe_name() -> &'static str {
    if native_game() {
        "pkp"
    } else {
        "pkp.exe"
    }
}

/// The Python that runs the release's scripts (pkp_build.py, extract_corpus.py, fetch_dlss.py).
pub fn python(tools_dir: &Path) -> PathBuf {
    if cfg!(windows) {
        tools_dir.join("python").join("python.exe")
    } else if cfg!(target_os = "macos") {
        // Fetched by prepare_tools at first Set up, as on Linux (there is no bundled Python in the macOS package).
        tools_dir.join("macos").join("python").join("bin").join("python3")
    } else {
        tools_dir.join("linux").join("python").join("bin").join("python3")
    }
}

/// The Zig pkp_build.py compiles and links with (the script finds the same path on its own).
pub fn zig(tools_dir: &Path) -> PathBuf {
    if cfg!(windows) {
        tools_dir.join("build").join("zig").join("zig.exe")
    } else {
        tools_dir.join("linux").join("zig").join("zig")
    }
}

/// A command for a program of this system (Python, tar, xdg-open) or the game. In an AppImage, whose runtime points
/// variables such as LD_LIBRARY_PATH, GTK_PATH, GIO_EXTRA_MODULES or XDG_DATA_DIRS into the AppImage for the launcher's own libraries, the
/// program gets the environment without those entries (and without APPDIR, APPIMAGE, ARGV0, OWD); elsewhere nothing
/// changes. After tinfoil-chewer/pokopia-recomp-linux (GPL-3.0) launcher/src-tauri/src/linux.rs `host_env`.
pub fn command<S: AsRef<std::ffi::OsStr>>(program: S) -> Command {
    let mut cmd = Command::new(program);
    // No .pyc files anywhere: the lifter and the extractor run from inside the .app on macOS, and a __pycache__ written into the
    // bundle breaks its code signature (codesign --verify then reports "file added", and macOS refuses to open the app).
    cmd.env("PYTHONDONTWRITEBYTECODE", "1");
    let appdir = std::env::var("APPDIR").unwrap_or_default();
    let vars = std::env::vars_os().filter_map(|(k, v)| Some((k.into_string().ok()?, v.into_string().ok()?)));
    for (k, v) in appimage_env_fixes(&appdir, vars) {
        match v {
            Some(v) => cmd.env(k, v),
            None => cmd.env_remove(k),
        };
    }
    cmd
}

/// What `command` changes for `appdir` (empty: not an AppImage, nothing): (variable, Some(new value) or None = removed).
fn appimage_env_fixes(appdir: &str, vars: impl Iterator<Item = (String, String)>) -> Vec<(String, Option<String>)> {
    let appdir = appdir.trim_end_matches('/');
    if appdir.is_empty() {
        return Vec::new();
    }
    let mut out = Vec::new();
    for (k, v) in vars {
        if matches!(k.as_str(), "APPDIR" | "APPIMAGE" | "ARGV0" | "OWD") {
            out.push((k, None));
        } else if v.contains(appdir) {
            // a list keeps its other entries; a single path into the AppImage goes
            let kept: Vec<&str> = v.split(':').filter(|e| !e.is_empty() && !e.contains(appdir)).collect();
            out.push((k, (v.contains(':') && !kept.is_empty()).then(|| kept.join(":"))));
        }
    }
    out
}

/// Stops a tool and what it started: on Linux the compilers, which `lower_priority` made the leaders of their own process group.
pub fn kill(child: &mut Child) {
    #[cfg(not(windows))]
    unsafe {
        libc::kill(-(child.id() as i32), libc::SIGKILL);
    }
    let _ = child.kill();
}

/// Linux: the tool runs niced (10, idle 19; its children inherit it) in a process group of its own, for `kill`.
#[cfg(not(windows))]
pub fn lower_priority(cmd: &mut Command, idle: bool) {
    use std::os::unix::process::CommandExt;
    let n = if idle { 19 } else { 10 };
    cmd.process_group(0);
    // SAFETY: nice(2) is async-signal-safe, which is all pre_exec asks of the closure
    unsafe {
        cmd.pre_exec(move || {
            libc::nice(n);
            Ok(())
        });
    }
}

/// Free bytes on the file system that holds `dir` (or its nearest existing parent).
#[cfg(not(windows))]
pub fn free_bytes(dir: &Path) -> Option<u64> {
    use std::os::unix::ffi::OsStrExt;
    let mut d = dir;
    while !d.exists() {
        d = d.parent()?;
    }
    let c = std::ffi::CString::new(d.as_os_str().as_bytes()).ok()?;
    // SAFETY: c is NUL-terminated and s is a valid out pointer for the call
    let mut s: libc::statvfs = unsafe { std::mem::zeroed() };
    (unsafe { libc::statvfs(c.as_ptr(), &mut s) } == 0).then(|| s.f_bavail as u64 * s.f_frsize as u64)
}

/// Opens a file in its default app, a folder in the file manager, or a link in the browser.
pub fn open(target: &std::ffi::OsStr) -> Result<(), String> {
    let opener = if cfg!(windows) {
        "explorer.exe"
    } else if cfg!(target_os = "macos") {
        "open"   // xdg-open does not exist on macOS, so the Setup log and folder buttons did nothing
    } else {
        "xdg-open"
    };
    let mut child = command(opener).arg(target).spawn().map_err(|e| format!("Could not open {}: {}", target.to_string_lossy(), e))?;
    // reaped, so no exited opener lingers as a zombie while the launcher runs
    std::thread::spawn(move || child.wait());
    Ok(())
}

/// The game loads its runtime library and the ASTC decoders from its own folder. Set up builds the game into the game folder,
/// which can be another folder than the release's: without these files Windows ends it at once with STATUS_DLL_NOT_FOUND,
/// shown as exit code 53 (#221). Copies what is missing or different from the launcher's folder; nothing when they are one.
pub fn sync_runtime_files(src: &Path, game_dir: &Path) -> Result<(), String> {
    let canon = |d: &Path| std::fs::canonicalize(d).unwrap_or_else(|_| d.to_path_buf());
    if canon(src) == canon(game_dir) {
        return Ok(());
    }
    let lib = runtime_lib_name();
    let world_libs: &[&str] = if cfg!(windows) {
        &["recompia_server_rt.dll", "recompia_world_rt.dll"]
    } else if cfg!(target_os = "macos") {
        &["librecompia_server_rt.dylib", "librecompia_world_rt.dylib"]
    } else {
        &["librecompia_server_rt.so", "librecompia_world_rt.so"]
    };
    let decoders = has_decoder_dlls();
    let wanted = |n: &str| {
        n == lib
            || n == runtime_twin_name()   // optional: only a package with the 2.0.1a runtime has it in `src`
            || world_libs.contains(&n)
            || (decoders && n.starts_with("astcdec-") && n.ends_with(".dll"))
    };
    let Ok(rd) = std::fs::read_dir(src) else { return Ok(()) };
    for e in rd.flatten() {
        let name = e.file_name().to_string_lossy().to_string();
        if !wanted(&name) {
            continue;
        }
        let dst = game_dir.join(&name);
        let same = match (std::fs::metadata(e.path()), std::fs::metadata(&dst)) {
            (Ok(a), Ok(b)) => a.len() == b.len() && b.modified().ok() >= a.modified().ok(),
            _ => false,
        };
        if !same {
            std::fs::copy(e.path(), &dst).map_err(|err| format!("cannot copy {} into {}: {}", name, game_dir.display(), err))?;
        }
    }
    Ok(())
}

/// macOS: the files the game loads from its own folder that the package carries: the runtime library and MoltenVK. A launcher
/// update ships newer ones (a runtime fix, the pipeline cache) and they must reach the game without a Set up; the same rule as
/// pkp_rt.dll on Windows. Copies when the size or the content differs.
#[cfg(target_os = "macos")]
pub fn sync_macos_runtime(game_dir: &Path) -> Result<(), String> {
    use std::os::unix::fs::PermissionsExt;
    let sdk = crate::paths::exe_dir().join("tools").join("build").join("sdk");
    for name in [runtime_lib_name(), runtime_twin_name(), "libvulkan.1.dylib"] {   // the twin is skipped below when the package has none
        let src = sdk.join(name);
        let dst = game_dir.join(name);
        if !src.is_file() {
            continue;
        }
        let same = match (std::fs::read(&src), std::fs::read(&dst)) {
            (Ok(a), Ok(b)) => a == b,
            _ => false,
        };
        if same {
            continue;
        }
        let _ = std::fs::remove_file(&dst);   // the package's copy can be read only
        std::fs::copy(&src, &dst).map_err(|e| format!("cannot copy {} into {}: {}", name, game_dir.display(), e))?;
        let _ = std::fs::set_permissions(&dst, std::fs::Permissions::from_mode(0o755));
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn appimage_library_path_is_left_out_and_the_players_entries_kept() {
        let app = "/tmp/.mount_pokopiAbc";
        let only_app = format!("{app}/usr/lib/:{app}/usr/lib/x86_64-linux-gnu/:{app}/lib64/:");
        let fixes = appimage_env_fixes(app, [("LD_LIBRARY_PATH".to_string(), only_app)].into_iter());
        assert_eq!(fixes, vec![("LD_LIBRARY_PATH".to_string(), None)]);
        let with_own = format!("{app}/usr/lib/:/opt/vulkan/lib");
        let fixes = appimage_env_fixes(app, [("LD_LIBRARY_PATH".to_string(), with_own)].into_iter());
        assert_eq!(fixes, vec![("LD_LIBRARY_PATH".to_string(), Some("/opt/vulkan/lib".to_string()))]);
    }

    #[test]
    fn native_warm_up_is_retried_once_while_no_run_time_block_arrived() {
        let dir = std::env::temp_dir().join(format!("pkp_warm_{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        let spirv = dir.join(crate::shaders::SPIRV_REL);
        std::fs::create_dir_all(&spirv).unwrap();
        let rows = |n: usize| std::fs::write(spirv.join("results.tsv"), format!("hash\n{}", "x\n".repeat(n))).unwrap();
        rows(3);
        assert!(!native_needs_warm_up(&dir), "no setup.json: not judged");
        std::fs::write(crate::shaders::cache_dir(&dir).join("setup.json"), r#"{"romfs":"r","extracted":true,"blocks":3,"complete":true,"translator":0,"storage":""}"#).unwrap();
        assert!(native_needs_warm_up(&dir), "only the corpus rows: the warm-up never delivered");
        rows(4);
        assert!(!native_needs_warm_up(&dir), "a run-time row arrived");
        rows(3);
        std::fs::write(crate::shaders::cache_dir(&dir).join("warmup_tried"), "").unwrap();
        assert!(!native_needs_warm_up(&dir), "Play tried it already");
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    fn warm_up_end_says_how_the_run_ended() {
        let end = |code, signal, killed, froze: Option<&str>| WarmUpEnd { code, signal, killed, seconds: 61, froze: froze.map(PathBuf::from) };
        assert!(end(Some(124), None, false, None).clean());
        assert!(!end(Some(124), None, false, Some("g/pkp_freeze.txt")).clean(), "a freeze report means it froze, whatever the code");
        assert_eq!(end(Some(124), None, false, Some("g/pkp_freeze.txt")).short(), "froze after 61 s");
        assert_eq!(end(None, Some(9), false, None).short(), "crashed after 61 s (signal 9)");
        assert_eq!(end(Some(3), None, false, None).short(), "stopped after 61 s (exit code 3)");
        assert_eq!(end(None, None, true, None).short(), "was stopped after 61 s");
        assert!(end(Some(3), None, false, None).describe().contains("shader_cache/warmup.log"));
    }

    #[test]
    fn freeze_report_counts_only_this_run() {
        let dir = std::env::temp_dir().join(format!("pkp_freeze_{}", std::process::id()));
        let _ = std::fs::remove_dir_all(&dir);
        std::fs::create_dir_all(&dir).unwrap();
        std::fs::write(dir.join("libpkp_rt_freeze.txt"), "old").unwrap();
        let since = std::time::SystemTime::now() + std::time::Duration::from_secs(3600);
        assert!(freeze_report_since(&dir, since).is_none(), "a report from before the run");
        assert_eq!(freeze_report_since(&dir, std::time::UNIX_EPOCH), Some(dir.join("libpkp_rt_freeze.txt")));
        let _ = std::fs::remove_dir_all(&dir);
    }

    #[test]
    #[ignore = "needs PKP_GAME_DIR; plays the opening headless for a minute and translates what it built"]
    fn native_warm_up_collects_the_opening() {
        let dir = std::path::PathBuf::from(std::env::var("PKP_GAME_DIR").expect("PKP_GAME_DIR"));
        let line = native_warm_up(&dir, &std::sync::atomic::AtomicBool::new(false), false, None).expect("the warm-up run ends");
        println!("{:?}", line);
    }

    #[test]
    #[ignore = "needs PKP_GAME_DIR and PKP_SPIRV_HARNESS; translates the game folder's dumped blocks into its cache"]
    fn macos_translation_merges_the_dumped_blocks() {
        let dir = std::path::PathBuf::from(std::env::var("PKP_GAME_DIR").expect("PKP_GAME_DIR"));
        let line = native_translate_shaders(&dir, &AtomicBool::new(false), false, None).expect("the dumped blocks translate");
        println!("{:?}", line);
        assert!(!dir.join("shader_cache").join("missing").join("manifest.tsv").exists(), "the dumped corpus is cleared once translated");
    }

    use std::fs;

    #[test]
    fn merge_keeps_the_rows_the_cache_had() {
        let base = std::env::temp_dir().join(format!("pkp_merge_{}", std::process::id()));
        let _ = fs::remove_dir_all(&base);
        let scratch = base.join("scratch");
        let cache = base.join("cache");
        fs::create_dir_all(&scratch).unwrap();
        fs::create_dir_all(&cache).unwrap();
        fs::write(cache.join("results.tsv"), "hash\tgroup\nold\t.\n").unwrap();
        fs::write(cache.join("old.spv"), b"OLD").unwrap();
        // the scratch table repeats "old" (it was in the dumped corpus too): only the new hashes are merged
        fs::write(scratch.join("results.tsv"), "hash\tgroup\nold\t.\nnew\t.\nnewer\t.\n").unwrap();
        fs::write(scratch.join("new.spv"), b"NEW").unwrap();
        fs::write(scratch.join("newer.spv"), b"NEWER").unwrap();

        let n = merge_translation(&scratch, &cache).unwrap();

        assert_eq!(n, 2);
        let table = fs::read_to_string(cache.join("results.tsv")).unwrap();
        assert_eq!(table.lines().count(), 4, "header, old, new, newer: {}", table);
        assert_eq!(fs::read(cache.join("old.spv")).unwrap(), b"OLD", "an existing translation must not be touched");
        assert_eq!(fs::read(cache.join("new.spv")).unwrap(), b"NEW");
        let _ = fs::remove_dir_all(&base);
    }
}

#[cfg(all(test, target_os = "macos"))]
mod pressure_tests {
    use super::*;

    #[test]
    fn short_memory_follows_pressure_and_ratio() {
        // the real machine: these read live sysctls, so only sanity bounds are asserted
        if let Some(level) = memory_pressure_level() {
            assert!([1, 2, 4].contains(&level) || level >= 1, "level {level} outside the documented values");
        }
        if let Some(ratio) = free_memory_ratio() {
            assert!((0.0..=1.0).contains(&ratio), "ratio {ratio} outside 0..1");
        }
    }
}
