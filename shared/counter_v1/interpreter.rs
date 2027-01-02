//! Register interpreter for hosts whose run command interprets checked IR.
use crate::counter::{
    Compare, Op, R,
    runtime::{Execute, Frame},
};

pub struct Interpreter;
impl Execute for Interpreter {
    fn call(&self, frame: &mut Frame<'_>, function: usize, args: &[i64]) -> R<i64> {
        let f = &frame.program.functions[function];
        // Small library calls (in particular each add) use no heap frame.
        let mut inline = [0; 32];
        let mut large;
        let r = if f.registers <= inline.len() {
            &mut inline[..f.registers]
        } else {
            large = vec![0; f.registers];
            large.as_mut_slice()
        };
        r[1..1 + args.len()].copy_from_slice(args);
        let mut pc = 0;
        loop {
            let op = &f.code[pc];
            pc += 1;
            match *op {
                Op::WrappingAdd(dst, l, h) => r[dst] = r[l].wrapping_add(r[h]),
                Op::Const(dst, n) => r[dst] = n,
                Op::Copy(dst, src) => r[dst] = r[src],
                Op::Compare(dst, cmp, l, h) => {
                    let (a, b) = (r[l], r[h]);
                    r[dst] = match cmp {
                        Compare::Eq => a == b,
                        Compare::Ne => a != b,
                        Compare::Lt => a < b,
                        Compare::Gt => a > b,
                        Compare::Le => a <= b,
                        Compare::Ge => a >= b,
                        Compare::Ult => (a as u64) < b as u64,
                        Compare::Ugt => (a as u64) > b as u64,
                        Compare::Ule => (a as u64) <= b as u64,
                        Compare::Uge => (a as u64) >= b as u64,
                    } as i64;
                }
                Op::Call(dst, target, ref regs) => {
                    let mut args = [0; 3];
                    for (v, reg) in args.iter_mut().zip(regs) {
                        *v = r[*reg];
                    }
                    r[dst] = self.call(frame, target, &args[..regs.len()])?;
                }
                Op::Host(dst, ref host, l, h) => r[dst] = frame.host(host, r[l], r[h])?,
                Op::BranchFalse(test, target) => {
                    if r[test] == 0 {
                        pc = target
                    }
                }
                Op::Jump(target) => pc = target,
                Op::Return(reg) => return Ok(r[reg]),
            }
        }
    }
}
