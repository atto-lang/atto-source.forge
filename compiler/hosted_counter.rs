//! Forge's run mode interprets the checked register program. The C++ runtime
//! owns each counter. Rust owns its single lifetime token and scoped workers.
#[path = "../shared/counter_v1/mod.rs"]
mod counter;
mod counter_cells;
mod counter_emit;
#[path = "../shared/counter_v1/interpreter.rs"]
mod interpreter;
use counter::{R, runtime};
use counter_cells::create;
use std::io::Write;

fn dispatch(source: &str, mode: u8) -> R<Option<String>> {
    let Some(program) = counter::compile(source)? else {
        return Ok(None);
    };
    match mode {
        0 => Ok(Some(String::new())),
        1 => Ok(Some(format!("{program:#?}\n"))),
        2 => runtime::execute(&program, &interpreter::Interpreter, create).map(Some),
        3 => counter_emit::emit(&program).map(Some),
        _ => Err("invalid hosted counter mode".into()),
    }
}

// SAFETY: The CLI passes a live immutable source buffer for this call only.
// 0 delegates unrelated programs to the scalar frontend, 1 means success.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn forge_counter_command(ptr: *const u8, len: usize, mode: u8) -> i32 {
    let Ok(source) = std::str::from_utf8(unsafe { std::slice::from_raw_parts(ptr, len) }) else {
        return 0;
    };
    match dispatch(source, mode) {
        Ok(None) => 0,
        Ok(Some(text)) => {
            let mut out = std::io::stdout().lock();
            if out
                .write_all(text.as_bytes())
                .and_then(|_| out.flush())
                .is_ok()
            {
                1
            } else {
                -1
            }
        }
        Err(e) => {
            let _ = writeln!(std::io::stderr().lock(), "oresforge: hosted counter: {e}");
            -1
        }
    }
}
