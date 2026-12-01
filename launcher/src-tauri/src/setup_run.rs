// SPDX-License-Identifier: GPL-3.0-or-later
//! The build and shader steps of Set up, shared by the window and the command line.

use std::path::{Path, PathBuf};
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Arc;

use crate::config::Config;
use crate::shaders::{LogFn, Progress, RunState};
use crate::{dump, gamebuild, host, mods, paths, preflight, saveimport, settings, setuplog, shaders, writecheck};

fn progress(phase: &str, done: u64, total: u64, message: impl Into<String>) -> Progress {
    Progress { state: RunState::Running, phase: phase.into(), done, total, message: message.into() }
}

/// The state Set up shows while its first checks run.
pub fn checking() -> Progress {
    progress("check", 0, 0, "Checking the setup tools...")
}

/// Everything Set up does, for the window (setup_job.rs, on its worker thread) and `--set-up` (cli.rs): the pkp.ini paths from
/// the chosen dump, pkp.exe built from it (release model b), the shader cache, the warm-up run. `emit` gets every running step;
/// the returned Progress is the end state (done, paused by `cancel`, or the error). `setup.log` gets the same lines either way.
pub fn run(dir: &Path, cfg: &Config, gentle: bool, cancel: &AtomicBool, emit: &mut dyn FnMut(Progress)) -> Progress {
    if cancel.load(Ordering::SeqCst) {
        return paused();
    }
    // the build, the shader tools and pkp.ini all write in the game folder: a blocked one fails here, in words (writecheck.rs)
    if let Err(e) = writecheck::check(dir) {
        return Progress { state: RunState::Error, message: e.message(), ..Default::default() };
    }
    let slog = Arc::new(setuplog::SetupLog::open(dir));
    let log: LogFn = Arc::new(move |text| slog.line(text));
    let cpus = std::thread::available_parallelism().map(|n| n.get()).unwrap_or(3);
    let (jobs, build_jobs) = preflight::jobs_for(cpus, gentle);
    if host::native_game() {
        log(&format!("=== Set up started: launcher {}, {}", env!("CARGO_PKG_VERSION"), host::os_name()));
    } else {
        let priority = if gentle { ", gentle (idle priority)" } else { "" };
        log(&format!("=== Set up started: launcher {}, {cpus} threads, {jobs} jobs{priority}", env!("CARGO_PKG_VERSION")));
    }

    let mut last = (String::new(), 0u64, String::new());
    let mut report = |p: Progress| {
        if setuplog::progress_worth_logging(&mut last, &p.phase, p.done, p.total, &p.message) {
            log(&format!("[{}] {}", p.phase, p.message));
        }
        emit(p);
    };
    report(checking());

    let result = (|| {
        if cancel.load(Ordering::SeqCst) {
            return Ok(None);
        }
        if cfg.optimized_build {
            gamebuild::retry_optimized(dir);
        }
        let report_dump = dump::scan(&cfg.dump_dir);
        let chosen = report_dump.chosen.ok_or_else(|| format!("Choose usable game files first. {}", report_dump.errors.join(" ")).trim_end().to_string())?;
        let tools = paths::exe_dir().join("tools");
        let options = cfg.build_options_for(dir);
        let package_b = gamebuild::is_package_b(&tools);

        if !host::native_game() {
            if !package_b && !host::game_exe(dir).is_file() {
                let exe = host::game_exe_name();
                return Err(format!("{exe} was not found in {}. Put the launcher next to {exe} or set the game folder in Settings.", dump::fwd(dir)));
            }
            // a pkp_rt.dll from another release than the tools: the build would finish and the game still refuse to start
            if package_b {
                if let gamebuild::Built::Mixed { dll, sdk } = gamebuild::built_state(dir, &tools, options) {
                    return Err(gamebuild::mixed_message(dll, sdk));
                }
            }
        }
        // the build puts in the hook points of the mods as they are now (Modtopia's hooks.tsv)
        if !host::native_game() && package_b {
            mods::refresh_plan(dir)?;
        }
        settings::ensure_play_paths(dir, &chosen.exefs, &chosen.romfs, &chosen.romfs_base, &report_dump.aoc_dir)?;
        let save = Some(saveimport::locate(dir).0);
        if host::native_game() {
            let count = host::native_set_up_install(dir, options, gentle, save, Some(&log), cancel, &mut |phase, done, total, message| {
                report(progress(phase, done, total, message));
            })?;
            return Ok(Some(format!("Setup finished: {count} shaders translated.")));
        }

        log(&format!("game files: {}", dump::fwd(Path::new(&chosen.exefs))));
        let build = gamebuild::Job {
            game_dir: dir.to_path_buf(),
            exefs: PathBuf::from(&chosen.exefs),
            jobs: build_jobs,
            idle: gentle,
            log: Some(log.clone()),
            prepare: false,
            options,
            save_dir: save,
        };
        let job = shaders::Job {
            game_dir: dir.to_path_buf(),
            romfs: PathBuf::from(&chosen.romfs),
            romfs_base: (!chosen.romfs_base.is_empty()).then(|| PathBuf::from(&chosen.romfs_base)),
            main: build.exefs.join("main"),
            jobs,
            idle: gentle,
            log: Some(log.clone()),
            limit: 0,
            compact: !cfg.loose_shaders,
        };
        run_windows(&tools, package_b, &build, &job, cancel, &mut report)
            .map(|done| done.then(|| "Setup finished.".to_string()))
    })();

    let end = match result {
        _ if cancel.load(Ordering::SeqCst) => paused(),
        Ok(None) => paused(),
        Ok(Some(message)) => Progress { state: RunState::Done, phase: "finish".into(), message, ..Default::default() },
        Err(message) => Progress { state: RunState::Error, message, ..Default::default() },
    };
    log(&format!("=== Set up ended: {}: {}", end.state, end.message));
    end
}

fn paused() -> Progress {
    Progress { state: RunState::Cancelled, message: "Setup paused. Set up again continues where it stopped.".into(), ..Default::default() }
}

fn run_windows(
    tools_dir: &Path,
    package_b: bool,
    build: &gamebuild::Job,
    job: &shaders::Job,
    cancel: &AtomicBool,
    report: &mut dyn FnMut(Progress),
) -> Result<bool, String> {
    if package_b && !gamebuild::is_built(&build.game_dir, tools_dir, build.options) {
        let tools = gamebuild::find_tools(tools_dir, &build.game_dir)?;
        if !gamebuild::run(build, &tools, cancel, |t| report(progress(&t.phase, t.done, t.total, t.message)))? {
            return Ok(false);
        }
    }
    let tools = shaders::find_tools(tools_dir)?;
    // a finished cache of the same romfs has nothing left to translate (re-extracting would only find that out)
    let same = shaders::read_marker(&job.game_dir).romfs == job.romfs_key();
    let done = same && shaders::is_complete(&job.game_dir);
    if !done && !shaders::run(job, &tools, cancel, &mut *report)? {
        return Ok(false);
    }
    // a cache finished before the setup read the link data gets its shaders in one short step (#964). A top-up: the cache plays
    // without them (the game translates a missing one when it first uses it), so a failure is logged and Set up goes on.
    // Its own phase name, so `--set-up`'s overall progress moves on (cli_progress.rs)
    match shaders::add_linkdata(job, &tools, cancel, |mut p| {
        p.phase = "linkdata".into();
        report(p);
    }) {
        Ok(false) => return Ok(false),
        Ok(true) => {}
        Err(e) => {
            if let Some(log) = &job.log {
                log(&format!("link data step: {e}"));
            }
        }
    }
    // the shaders the game builds while it runs: one hidden run collects those of the opening; later ones are collected by every
    // normal run, and every Play checks them all (play_run.rs). The hidden run happens only while no run has collected any
    // (shaders::prepare); otherwise prepare only translates what earlier runs collected, so say that instead.
    let message = if shaders::needs_warm_up(&job.game_dir) {
        format!("Running the game once in the background to collect the shaders it builds while it runs (about {} s)...", shaders::WARMUP_SECONDS)
    } else {
        "Checking the shaders the game builds while it runs...".to_string()
    };
    report(progress("warmup", 0, 0, message));
    Ok(shaders::prepare(&job.game_dir, tools_dir, cancel)?.is_some())
}
