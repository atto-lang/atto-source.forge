//! Lower checked register instructions into ordinary Rust statements. The
//! compiler, never the generated executable, inspects the checked opcodes.
use crate::counter::{Compare, Host, Op, Program, R, Type};
use std::fmt::Write;

fn compare(cmp: Compare, l: usize, h: usize) -> String {
    use Compare::*;
    let op = match cmp {
        Lt | Ult => "<",
        Le | Ule => "<=",
        Gt | Ugt => ">",
        Ge | Uge => ">=",
        Eq => "==",
        Ne => "!=",
    };
    if matches!(cmp, Ult | Ule | Ugt | Uge) {
        format!("((r[{l}] as u64) {op} (r[{h}] as u64)) as i64")
    } else {
        format!("(r[{l}] {op} r[{h}]) as i64")
    }
}

struct Emitter {
    out: String,
    workers: Vec<usize>,
}
impl Emitter {
    fn host(&mut self, h: &Host) -> R<String> {
        Ok(match h {
            Host::Spawn(target) => {
                self.workers.push(*target);
                format!("Host::Spawn({})", self.workers.len())
            }
            Host::Join(slot) => format!("Host::Join({slot})"),
            Host::New { float, automatic } => {
                format!("Host::New {{float:{float},automatic:{automatic}}}")
            }
            // Debug on str emits an escaped Rust string literal. Guest
            // identifiers never become target-language symbols.
            Host::Text(s) => format!("Host::Text({s:?}.into())"),
            Host::Print(Type::Int) => "Host::Print(Type::Int)".into(),
            Host::Print(Type::U64) => "Host::Print(Type::U64)".into(),
            Host::Print(Type::Float) => "Host::Print(Type::Float)".into(),
            Host::Print(_) => return Err("unsupported print type".into()),
            Host::Add => "Host::Add".into(),
            Host::Width => "Host::Width".into(),
            Host::Load => "Host::Load".into(),
            Host::Resize => "Host::Resize".into(),
            Host::Invalid => "Host::Invalid".into(),
            Host::Plus => "Host::Plus".into(),
            Host::Minus => "Host::Minus".into(),
            Host::Mul => "Host::Mul".into(),
            Host::Div => "Host::Div".into(),
            Host::FloatPlus => "Host::FloatPlus".into(),
        })
    }

    fn block(&mut self, ops: &[Op], mut pc: usize, end: usize) -> R<()> {
        while pc < end {
            match ops[pc] {
                Op::Const(d, n) => writeln!(self.out, "r[{d}] = {n};"),
                Op::Copy(d, s) => writeln!(self.out, "r[{d}] = r[{s}];"),
                Op::WrappingAdd(d, l, h) => {
                    writeln!(self.out, "r[{d}] = r[{l}].wrapping_add(r[{h}]);")
                }
                Op::Compare(d, cmp, l, h) => writeln!(self.out, "r[{d}] = {};", compare(cmp, l, h)),
                Op::Host(d, ref host, l, h) => {
                    let op = self.host(host)?;
                    writeln!(self.out, "r[{d}] = frame.host(&{op},r[{l}],r[{h}])?;")
                }
                Op::Call(d, target, ref args) => {
                    write!(self.out, "r[{d}] = f{target}(frame").unwrap();
                    for a in args {
                        write!(self.out, ",r[{a}]").unwrap();
                    }
                    writeln!(self.out, ")?;")
                }
                Op::Return(r) => writeln!(self.out, "return Ok(r[{r}]);"),
                Op::BranchFalse(test, exit) if pc < exit && exit <= end => {
                    // The only backward edge is the canonical counted loop.
                    // Its compare precedes this branch and must run again
                    // after the checked increment. Other branches are ifs,
                    // including short circuit expressions.
                    if matches!(ops[exit-1], Op::Jump(target) if target+1 == pc) {
                        let Op::Compare(d, cmp, l, h) = ops[pc - 1] else {
                            return Err("invalid loop test".into());
                        };
                        if d != test {
                            return Err("invalid loop register".into());
                        }
                        writeln!(self.out, "while r[{test}] != 0 {{").unwrap();
                        self.block(ops, pc + 1, exit - 1)?;
                        writeln!(self.out, "r[{d}] = {};", compare(cmp, l, h)).unwrap();
                    } else {
                        writeln!(self.out, "if r[{test}] != 0 {{").unwrap();
                        self.block(ops, pc + 1, exit)?;
                    }
                    self.out.push_str("}\n");
                    pc = exit;
                    continue;
                }
                Op::BranchFalse(..) | Op::Jump(_) => {
                    return Err("unsupported counter control flow".into());
                }
            }
            .unwrap();
            pc += 1;
        }
        Ok(())
    }
}

pub fn emit(program: &Program) -> R<String> {
    let mut e = Emitter {
        out: "// Forge hosted counter v1\nuse forge_counter_runtime::{Frame, Host, R, Type};\n"
            .into(),
        workers: vec![],
    };
    for (id, f) in program.functions.iter().enumerate() {
        // Library units may contain unused functions. Pure scalar functions
        // may never need the frame and the IR may discard unused results.
        writeln!(
            e.out,
            "#[allow(dead_code, unused_variables, unused_assignments)]"
        )
        .unwrap();
        write!(e.out, "fn f{id}(frame:&mut Frame<'_>").unwrap();
        for i in 1..=f.params.len() {
            write!(e.out, ",p{i}:i64").unwrap();
        }
        writeln!(e.out, ")->R<i64>{{\nlet mut r=[0i64;{}];", f.registers).unwrap();
        for i in 1..=f.params.len() {
            writeln!(e.out, "r[{i}] = p{i};").unwrap();
        }
        e.block(&f.code, 0, f.code.len())?;
        e.out.push_str("}\n");
    }
    let result = match program.functions[program.entry].result {
        Type::Int => "Type::Int",
        Type::Void => "Type::Void",
        _ => return Err("invalid native entry".into()),
    };
    write!(
        e.out,
        "fn main() -> R<()> {{ forge_counter_runtime::run(f{}, &[",
        program.entry
    )
    .unwrap();
    for id in e.workers {
        write!(e.out, "f{id},").unwrap();
    }
    writeln!(e.out, "], {result}) }}").unwrap();
    Ok(e.out)
}
