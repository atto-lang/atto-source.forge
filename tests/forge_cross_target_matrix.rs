//! Forge cross-target gate: Forge emits portable C++20, so the same `.atto`
//! fixture must behave identically on every hosted Linux triple.
//!
//! For each non-negative fixture that `forge_scalar` admits, this gate:
//!   1. emits C++ once, builds it natively and runs it (the oracle);
//!   2. builds the same C++ with `zig c++ -target <triple> -static`;
//!   3. runs it (directly via binfmt/qemu-user, or a runner prefix) and
//!      requires an identical exit code and stdout+stderr.
//! A triple that ends with zero compared fixtures fails (no vacuous pass).
//!
//! Usage:
//!   rustc --edition=2021 -D warnings tests/forge_cross_target_matrix.rs -o fxm
//!   ./fxm --forge build/forge_scalar --cxx c++ --zig zig --root . [--triple T ...] [--runner T=CMD ...]

use std::collections::BTreeMap;
use std::env;
use std::fs;
use std::path::{Path, PathBuf};
use std::process::{self, Command};

const TRIPLES: &[(&str, &str)] = &[
    ("x86_64-unknown-linux-gnu", "x86_64-linux-musl"),
    ("aarch64-unknown-linux-gnu", "aarch64-linux-musl"),
    ("i686-unknown-linux-gnu", "x86-linux-musl"),
    ("armv7-unknown-linux-gnueabihf", "arm-linux-musleabihf"),
];

fn fail(why: &str) -> ! {
    eprintln!("FAIL forge cross-target matrix: {why}");
    process::exit(1);
}

/// (exit code, combined stdout+stderr); None if the program could not start.
fn run(program: &str, args: &[&str]) -> Option<(i32, Vec<u8>)> {
    let out = Command::new(program).args(args).output().ok()?;
    let mut all = out.stdout;
    all.extend_from_slice(&out.stderr);
    Some((out.status.code().unwrap_or(-1), all))
}

fn fixtures(root: &Path) -> Vec<PathBuf> {
    let mut found = Vec::new();
    let mut stack = vec![root.join("fixtures")];
    while let Some(dir) = stack.pop() {
        let Ok(entries) = fs::read_dir(&dir) else { continue };
        for entry in entries.flatten() {
            let path = entry.path();
            if path.is_dir() {
                if path.file_name().is_some_and(|n| n != "negative") {
                    stack.push(path);
                }
            } else if path.extension().is_some_and(|e| e == "atto") {
                found.push(path);
            }
        }
    }
    found.sort();
    found
}

fn main() {
    let (mut forge, mut cxx, mut zig, mut root) = (String::new(), "c++".to_string(), "zig".to_string(), PathBuf::from("."));
    let mut triples: Vec<String> = Vec::new();
    let mut runners: BTreeMap<String, Vec<String>> = BTreeMap::new();
    let mut args = env::args().skip(1);
    while let Some(arg) = args.next() {
        let mut value = || args.next().unwrap_or_else(|| fail(&format!("{arg} requires a value")));
        match arg.as_str() {
            "--forge" => forge = value(),
            "--cxx" => cxx = value(),
            "--zig" => zig = value(),
            "--root" => root = PathBuf::from(value()),
            "--triple" => triples.push(value()),
            "--runner" => {
                let v = value();
                let (t, cmd) = v.split_once('=').unwrap_or_else(|| fail("--runner wants TRIPLE=CMD"));
                runners.insert(t.to_string(), cmd.split_whitespace().map(String::from).collect());
            }
            _ => fail(&format!("unknown argument: {arg}")),
        }
    }
    if forge.is_empty() {
        fail("--forge PATH required");
    }
    if triples.is_empty() {
        triples = TRIPLES.iter().map(|(t, _)| t.to_string()).collect();
    }
    let include = format!("-I{}", root.join("include").display());
    let work = env::temp_dir().join(format!("forge-cross-matrix-{}", process::id()));
    fs::create_dir_all(&work).unwrap_or_else(|e| fail(&e.to_string()));
    let p = |name: String| work.join(name).to_string_lossy().into_owned();
    let mut compared: BTreeMap<String, (usize, usize)> = triples.iter().map(|t| (t.clone(), (0, 0))).collect();
    let (mut rejected, mut host_unbuildable, mut failures) = (0usize, 0usize, Vec::new());

    for (i, fixture) in fixtures(&root).iter().enumerate() {
        let src = fixture.to_string_lossy().into_owned();
        let name = fixture.strip_prefix(&root).unwrap_or(fixture).to_string_lossy().into_owned();
        let cpp = p(format!("{i}.cpp"));
        // 1. Emit once; build natively for the oracle.
        if !matches!(run(&forge, &[&src, "-o", &cpp]), Some((0, _))) {
            rejected += 1; // not admitted by this Forge front end: nothing to compare
            continue;
        }
        let host = p(format!("{i}.host"));
        if !matches!(run(&cxx, &["-std=c++20", "-O2", &include, &cpp, "-o", &host]), Some((0, _))) {
            host_unbuildable += 1; // e.g. needs a hosted provider (telemetry); reported, not compared
            println!("NOT_COMPARED host build failed: {name}");
            continue;
        }
        let Some(oracle) = run(&host, &[]) else { fail(&format!("{name}: host binary did not start")) };
        for triple in &triples {
            let zt = TRIPLES.iter().find(|(t, _)| t == triple).map(|(_, z)| *z)
                .unwrap_or_else(|| fail(&format!("no zig target for {triple}")));
            let bin = p(format!("{i}.{triple}"));
            // 2. Same C++, cross-built. A failure here is a real portability bug
            // (e.g. a layout static_assert that only holds on some hosts).
            match run(&zig, &["c++", "-target", zt, "-std=c++20", "-O2", &include, "-static", &cpp, "-o", &bin]) {
                Some((0, _)) => {}
                other => {
                    let msg = other.map(|r| String::from_utf8_lossy(&r.1).lines().find(|l| l.contains("error")).unwrap_or("").to_string()).unwrap_or_default();
                    failures.push(format!("{triple} {name}: cross build failed: {msg}"));
                    continue;
                }
            }
            // 3. Run and compare.
            let result = match runners.get(triple) {
                Some(prefix) => {
                    let mut a: Vec<&str> = prefix[1..].iter().map(String::as_str).collect();
                    a.push(&bin);
                    run(&prefix[0], &a)
                }
                None => run(&bin, &[]),
            };
            let entry = compared.get_mut(triple).expect("triple");
            match result {
                Some(r) if r == oracle => entry.0 += 1,
                Some((code, _)) => {
                    entry.1 += 1;
                    failures.push(format!("{triple} {name}: exit {code} / output differs from host exit {}", oracle.0));
                }
                None => failures.push(format!("{triple} {name}: binary did not start (missing binfmt/qemu runner?)")),
            }
        }
    }
    let _ = fs::remove_dir_all(&work);
    println!("not admitted: {rejected}; host build not possible: {host_unbuildable}");
    for (triple, (same, diff)) in &compared {
        println!("{triple}: identical={same} mismatched={diff}");
        if *same == 0 {
            failures.push(format!("{triple}: no fixture was compared (vacuous pass refused)"));
        }
    }
    if !failures.is_empty() {
        for f in &failures {
            eprintln!("  {f}");
        }
        fail(&format!("{} problem(s)", failures.len()));
    }
    println!("PASS forge cross-target matrix: {} triples", compared.len());
}
