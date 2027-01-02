//! Native guest support. The shared scheduler owns all cells and drains
//! outstanding workers on failure. Only main and worker entry use callbacks.
#[allow(dead_code)]
#[path = "../shared/counter_v1/mod.rs"]
mod counter;
mod counter_cells;

use counter::{Function, Op, Program, runtime};
pub use counter::{Host, R, Type, runtime::Frame};
use std::io::Write;

type Main = fn(&mut Frame<'_>) -> R<i64>;
type Worker = fn(&mut Frame<'_>, i64) -> R<i64>;
struct Guest<'a> {
    main: Main,
    workers: &'a [Worker],
}
impl runtime::Execute for Guest<'_> {
    fn call(&self, frame: &mut Frame<'_>, function: usize, args: &[i64]) -> R<i64> {
        match (function, args) {
            (0, []) => (self.main)(frame),
            (id, [handle]) if id > 0 && id <= self.workers.len() => {
                (self.workers[id - 1])(frame, *handle)
            }
            _ => Err("invalid native entry".into()),
        }
    }
}

pub fn run(main: Main, workers: &[Worker], result: Type) -> R<()> {
    // The shared scheduler sizes its pool by counting Spawn sites in main.
    // Supply just this metadata. No guest instructions are interpreted.
    let entry = Function {
        name: "main".into(),
        params: vec![],
        result,
        registers: 1,
        code: (1..=workers.len())
            .map(|id| Op::Host(0, Host::Spawn(id), 0, 0))
            .collect(),
    };
    let program = Program {
        entry: 0,
        functions: vec![entry],
    };
    let guest = Guest { main, workers };
    let text = runtime::execute(&program, &guest, counter_cells::create)?;
    let mut out = std::io::stdout().lock();
    out.write_all(text.as_bytes())
        .and_then(|_| out.flush())
        .map_err(|e| e.to_string())
}
