//! C++20 counter ownership used by both the CLI and compiled hosts.
use crate::counter::{R, runtime::Cells};
use std::{ffi::c_void, ptr::NonNull, sync::Arc};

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
pub fn create(float: bool) -> R<Arc<dyn Cells>> {
    let p =
        NonNull::new(unsafe { forge_counter_create(float) }).ok_or("counter allocation failed")?;
    Ok(Arc::new(Native(p)))
}
