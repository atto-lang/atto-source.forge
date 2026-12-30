//! Forge's run mode interprets the checked register program. The C++ runtime
//! owns each counter. Rust owns its single lifetime token and scoped workers.
#[path = "../shared/counter_v1/mod.rs"]
mod counter;
#[path = "../shared/counter_v1/interpreter.rs"]
mod interpreter;
use counter::{
    R,
    runtime::{self, Cells},
};
use std::{ffi::c_void, io::Write, ptr::NonNull, sync::Arc};

unsafe extern "C" {
    fn forge_counter_create(float: bool) -> *mut c_void;
    fn forge_counter_free(p: *mut c_void);
    fn forge_counter_add(p: *mut c_void, slot: usize, x: i64);
    fn forge_counter_read(p: *mut c_void, index: usize, x: *mut i64) -> bool;
    fn forge_counter_width(p: *mut c_void) -> usize;
    fn forge_counter_resize(p: *mut c_void, n: i64) -> bool;
}
struct Native(NonNull<c_void>);
// SAFETY: Only the synchronized C++ Counter operations are exposed. An Arc
// keeps the allocation alive across workers until the final Drop.
unsafe impl Send for Native {}
unsafe impl Sync for Native {}
impl Drop for Native {
    fn drop(&mut self) {
        unsafe { forge_counter_free(self.0.as_ptr()) }
    }
}
impl Cells for Native {
    fn add(&self, slot: usize, x: i64) {
        unsafe { forge_counter_add(self.0.as_ptr(), slot, x) }
    }
    fn load(&self, index: usize) -> Option<i64> {
        let mut x = 0;
        unsafe { forge_counter_read(self.0.as_ptr(), index, &mut x) }.then_some(x)
    }
    fn retained(&self) -> usize {
        unsafe { forge_counter_width(self.0.as_ptr()) }
    }
    fn resize(&self, n: i64) -> bool {
        unsafe { forge_counter_resize(self.0.as_ptr(), n) }
    }
}
fn create(float: bool) -> R<Arc<dyn Cells>> {
    let p =
        NonNull::new(unsafe { forge_counter_create(float) }).ok_or("counter allocation failed")?;
    Ok(Arc::new(Native(p)))
}
fn dispatch(source: &str, mode: u8) -> R<Option<String>> {
    let Some(program) = counter::compile(source)? else {
        return Ok(None);
    };
    match mode {
        0 => Ok(Some(String::new())),
        1 => Ok(Some(format!("{program:#?}\n"))),
        2 => runtime::execute(&program, &interpreter::Interpreter, create).map(Some),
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
