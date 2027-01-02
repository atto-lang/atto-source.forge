//! Exercise checked source -> Rust source -> native executable independently
//! of Forge run mode. Keep the binary and the compiler in separate processes.
use std::{
    env, fs,
    path::{Path, PathBuf},
    process::{Command, Output},
};

struct Harness {
    compiler: PathBuf,
    rustc: PathBuf,
    runtime: PathBuf,
    work: PathBuf,
}
impl Drop for Harness {
    fn drop(&mut self) {
        let _ = fs::remove_dir_all(&self.work);
    }
}

fn success(out: Output) -> Vec<u8> {
    assert!(
        out.status.success(),
        "{:?}: {}",
        out.status,
        String::from_utf8_lossy(&out.stderr)
    );
    out.stdout
}

fn denied(out: Output, reason: &str) {
    assert!(
        out.status.code().is_some_and(|x| x > 0)
            && out.stdout.is_empty()
            && String::from_utf8_lossy(&out.stderr).contains(reason),
        "{reason}: {out:?}"
    );
}

impl Harness {
    fn emit(&self, source: &Path) -> Output {
        Command::new(&self.compiler)
            .arg("emit-counter-rust-v1")
            .arg(source)
            .output()
            .unwrap()
    }
    fn program(&self, body: &str) -> PathBuf {
        let file = self.work.join("program.atto");
        fs::write(
            &file,
            format!(
                r#"import module sharded_counter as c from "atto.std/sharded_counter";
            pub async fnc main(): void {{
                val h = c.automatic_int();
                {body}
                return;
            }}"#
            ),
        )
        .unwrap();
        file
    }
    fn compile(&self, source: &Path) -> PathBuf {
        let rust = String::from_utf8(success(self.emit(source))).unwrap();
        assert!(rust.contains("fn f0(") && rust.contains("forge_counter_runtime::run("));
        assert!(
            !rust.contains("Interpreter") && !rust.contains("Op::") && !rust.contains("match pc")
        );
        let file = self.work.join("guest.rs");
        let out = self.work.join("guest");
        fs::write(&file, rust).unwrap();
        let mut runtime = std::ffi::OsString::from("forge_counter_runtime=");
        runtime.push(&self.runtime);
        success(
            Command::new(&self.rustc)
                .args(["--edition=2024", "-O", "-Dwarnings", "--extern"])
                .arg(runtime)
                .arg(&file)
                .arg("-o")
                .arg(&out)
                .output()
                .unwrap(),
        );
        fs::remove_file(file).unwrap();
        out
    }
    fn run(&self, binary: &Path, workers: usize) -> Output {
        Command::new(binary)
            .current_dir(&self.work)
            .env("ATTO_COUNTER_WORKERS", workers.to_string())
            .output()
            .unwrap()
    }
}

fn main() {
    let args: Vec<_> = env::args_os().skip(1).map(PathBuf::from).collect();
    let [compiler, rustc, runtime, cases]: [PathBuf; 4] = args.try_into().unwrap();
    let work = env::temp_dir().join(format!("forge-native-counter-{}", std::process::id()));
    fs::create_dir(&work).unwrap();
    let h = Harness {
        compiler,
        rustc,
        runtime,
        work,
    };

    for (name, want) in [
        ("core_counter_math", "0\n"),
        ("tasks", "0|8042|3.75"),
        ("growth", "7|7|18|8"),
        ("resize", "24000|8|1.5"),
        (
            "u64",
            "18446744073709551615|0|9223372036854775808|0|12000|8",
        ),
        ("unsigned", "4294967295|4294967295|0|2147483648|0"),
    ] {
        let bin = h.compile(&cases.join(format!("{name}.atto")));
        for width in [1, 4] {
            assert_eq!(
                success(h.run(&bin, width)),
                want.as_bytes(),
                "{name} {width}"
            );
        }
    }
    // Exercise a single binary with multiple worker counts and short-circuit effects.
    let bin = h.compile(&h.program(
        r#"
        if true || c.add_u64(h, 0, 99) do h.add(3); fi
        val Future<void> worker = cpu task { h.add(5); return; };
        await worker;
        stdio.stdout.write(h.retained_shards()); stdio.stdout.write("|");
        stdio.stdout.write(h.load_shard(1)); stdio.stdout.write("|");
        stdio.stdout.write(c.value_int(h));"#,
    ));
    for width in [1, 2, 8, 32] {
        assert_eq!(
            success(h.run(&bin, width)),
            format!("{}|5|8", width + 1).as_bytes()
        );
    }
    for width in [0, 33] {
        denied(h.run(&bin, width), "invalid ATTO_COUNTER_WORKERS");
    }
    for (body, reason) in [
        (
            "val Future<void> f = cpu task { val x=h.load_shard(99); return; }; await f;",
            "shard index out of bounds",
        ),
        (
            "val Future<void> f = cpu task { h.add(1); return; }; val x=Integer.div_trunc(1,0); await f;",
            "checked integer arithmetic failed",
        ),
    ] {
        let guest = h.program(&format!("stdio.stdout.write(\"hidden\"); {body}"));
        denied(h.run(&h.compile(&guest), 2), reason);
    }
    denied(h.emit(&cases.join("neg_u64_delta.atto")), "argument type");
    denied(
        h.emit(&cases.join("neg_u64_overflow.atto")),
        "invalid u64 literal",
    );
    denied(
        h.emit(&h.program("val Future<void> f = cpu task { h.add(1); return; };")),
        "every CPU task must be awaited",
    );
    let unrelated = h.work.join("unrelated.atto");
    fs::write(&unrelated, "pub fnc main(): int { return 0; }").unwrap();
    denied(h.emit(&unrelated), "expected a hosted counter program");
}
