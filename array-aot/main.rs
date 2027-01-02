//! Direct Forge SysV x86-64 emission for checked Atto numeric arrays.
//! No guest identifiers or literal source text enter assembly.
use atto_compiler::ast::{BinOp, Type};
use atto_compiler::check::{TE, TExpr, TStmt, TFunc, TProgram};
use std::collections::BTreeMap;
use std::fmt::Write;
use std::io::{Read as _, Write as _};
use std::path::Path;

type R<T> = Result<T,String>;
const LIMIT: usize = 16 << 20;
const STACK_LIMIT: usize = 1 << 20;

// Each value occupies one 64-bit spill, including doubles in their exact
// IEEE representation. The frame pointer lives in the first spill.
// A function receives the frame in rdi and a pointer to packed args in rsi.
// Its raw result is in rax. The frame's first word holds the failure status.
struct Function {
    code: String,
    prefix: String,
    next: usize,
    peak: usize,
    labels: usize,
    calls: Vec<u32>,
    loops: Vec<(String, String)>,
}

fn slot(i: usize) -> String { format!("-{}(%rbp)", i * 8) }
fn local(i: u32) -> String { slot(2 + i as usize) }

impl Function {
    fn line(&mut self, s: impl std::fmt::Display) {
        writeln!(self.code, "  {s}").unwrap();
    }
    fn temp(&mut self) -> String {
        self.next += 1;
        self.peak = self.peak.max(self.next);
        slot(self.next)
    }
    fn label(&mut self) -> String {
        self.labels += 1;
        format!("{}_b{}", self.prefix, self.labels)
    }
    fn guard(&mut self, branch: &str, code: i32) {
        self.line(format!("{branch} {}_error{code}",self.prefix));
    }
    fn call(&mut self, target: &str) {
        self.line("movq -8(%rbp), %rdi");
        self.line(format!("call {target}"));
        self.line("movq -8(%rbp), %rdx");
        self.line("cmpl $0, (%rdx)");
        self.line(format!("jne {}_fault",self.prefix));
    }
    fn binary(&mut self, op: BinOp, a: &TE, b: &TE) -> R<()> {
        use BinOp::*;
        if a.ty != b.ty { return Err("E_ARRAY_IR: mixed operands".into()); }
        let left = self.expr(a)?;
        let right = self.expr(b)?;
        self.line(format!("movq {left}, %rax"));
        self.line(format!("movq {right}, %rcx"));
        match (a.ty, op) {
            (Type::Int, Add | Sub | Mul) => {
                let inst = match op { Add => "addq", Sub => "subq", _ => "imulq" };
                self.line(format!("{inst} %rcx, %rax"));
                self.guard("jo",1);
            }
            (Type::Int, Shl | AShr | LShr) => {
                self.line("cmpq $64, %rcx");
                self.guard("jae",8);
                let inst = match op { Shl => "shlq", AShr => "sarq", _ => "shrq" };
                self.line(format!("{inst} %cl, %rax"));
            }
            (Type::Int, BitAnd) | (Type::Bool, And) => self.line("andq %rcx, %rax"),
            (Type::Int, BitOr) | (Type::Bool, Or) => self.line("orq %rcx, %rax"),
            (Type::Int, BitXor) | (Type::Bool, Xor) => self.line("xorq %rcx, %rax"),
            (Type::Int | Type::Bool, Eq | Ne | Lt | Le | Gt | Ge) => {
                self.line("cmpq %rcx, %rax");
                let cmp = match op { Eq=>"e", Ne=>"ne", Lt=>"l", Le=>"le", Gt=>"g", _=>"ge" };
                self.line(format!("set{cmp} %al"));
                self.line("movzbq %al, %rax");
            }
            (Type::Float, Add | Sub | Mul | Div) => {
                let inst = match op { Add=>"addsd", Sub=>"subsd", Mul=>"mulsd", _=>"divsd" };
                self.line("movq %rax, %xmm0");
                self.line("movq %rcx, %xmm1");
                self.line(format!("{inst} %xmm1, %xmm0"));
                self.line("movq %xmm0, %rax");
            }
            (Type::Float, Eq | Ne | Lt | Le | Gt | Ge) => {
                // NaN sets CF, PF and ZF. Reverse < and <= to use ordered
                // above comparisons, and qualify equality with parity.
                self.line("movq %rax, %xmm0");
                self.line("movq %rcx, %xmm1");
                if matches!(op,Lt|Le) { self.line("ucomisd %xmm0, %xmm1"); }
                else { self.line("ucomisd %xmm1, %xmm0"); }
                match op {
                    Eq => self.line("sete %al\n  setnp %dl\n  andb %dl, %al"),
                    Ne => self.line("setne %al\n  setp %dl\n  orb %dl, %al"),
                    Lt | Gt => self.line("seta %al"),
                    _ => self.line("setae %al"),
                }
                self.line("movzbq %al, %rax");
            }
            _ => return Err(format!("E_ARRAY_IR: unsupported {op:?}")),
        }
        Ok(())
    }

    // A completed expression drops its child spills, keeping only the
    // result. Materialize local reads before evaluating the next operand.
    fn expr(&mut self, e: &TE) -> R<String> {
        use TExpr::*;
        let base = self.next;
        match &e.e {
            I64(n) => self.line(format!("movabsq ${n}, %rax")),
            F64(n) => self.line(format!("movabsq $0x{:016x}, %rax",n.to_bits())),
            Bool(n) => self.line(format!("movl ${}, %eax",u8::from(*n))),
            Local(i) => self.line(format!("movq {}, %rax",local(*i))),
            Bin(op,a,b) => self.binary(*op,a,b)?,
            Neg(a) | Not(a) | FNeg(a) | IntToFloat(a) => {
                let v = self.expr(a)?;
                self.line(format!("movq {v}, %rax"));
                match &e.e {
                    Neg(_) => { self.line("negq %rax"); self.guard("jo",1); }
                    Not(_) => self.line("xorq $1, %rax"),
                    FNeg(_) => self.line("btcq $63, %rax"),
                    _ => self.line("cvtsi2sdq %rax, %xmm0\n  movq %xmm0, %rax"),
                }
            }
            Ternary(test,yes,no) => {
                let (other,end) = (self.label(),self.label());
                let c = self.expr(test)?;
                self.line(format!("cmpq $0, {c}\n  je {other}"));
                self.expr(yes)?;
                self.line(format!("jmp {end}\n{other}:"));
                self.expr(no)?;
                self.line(format!("{end}:"));
            }
            Sequence(before,tail) => { self.body(before)?; self.expr(tail)?; }
            Call(i,args) => {
                self.calls.push(*i);
                let values: Vec<_> = args.iter().map(|a| self.expr(a)).collect::<R<_>>()?;
                // The guest sees contiguous slots in increasing address order.
                for value in values.iter().rev() {
                    let s = self.temp();
                    self.line(format!("movq {value}, %rax\n  movq %rax, {s}"));
                }
                self.line(format!("leaq {}, %rsi",slot(self.next)));
                self.call(&format!(".Lf{i}"));
            }
            Alloc(n) => {
                self.line(format!("movq ${n}, %rsi"));
                self.call("forge_reserve");
            }
            FieldGet { obj, offset } => {
                let a = self.expr(obj)?;
                self.line(format!("movq {a}, %rsi\n  addq ${offset}, %rsi"));
                self.call("forge_get");
            }
            ArrayStorage { from,cells,grow,.. } => {
                let a = self.temp();
                self.line(format!("movq {}, %rax\n  movq %rax, {a}",local(*from)));
                let n = self.expr(cells)?;
                self.line(format!("movq {a}, %rsi\n  movq {n}, %rdx\n  movl ${}, %ecx",u8::from(*grow)));
                self.call("forge_storage");
            }
            ArrayCell { array,index,store } => {
                self.line(format!("movq {}, %rsi\n  movq {}, %rdx",local(*array),local(*index)));
                self.call("forge_cell");
                if let Some(arg)=store {
                    let addr = self.temp();
                    self.line(format!("movq %rax, {addr}"));
                    let value = self.expr(arg)?;
                    self.line(format!("movq {addr}, %rsi\n  movq {value}, %rdx"));
                    self.call("forge_put");
                } else {
                    self.line("movq %rax, %rsi");
                    self.call("forge_get");
                }
            }
            AdtNew {tag,payload,..} if e.ty==Type::OptionInt => {
                self.line("movq $16, %rsi");
                self.call("forge_reserve");
                let a = self.temp();
                self.line(format!("movq %rax, {a}\n  movq %rax, %rsi\n  movq ${tag}, %rdx"));
                self.call("forge_put");
                if let Some(arg)=payload {
                    let value = self.expr(arg)?;
                    self.line(format!("movq {a}, %rsi\n  addq $8, %rsi\n  movq {value}, %rdx"));
                    self.call("forge_put");
                }
                self.line(format!("movq {a}, %rax"));
            }
            AdtIs {obj,tag} if obj.ty==Type::OptionInt => {
                let a = self.expr(obj)?;
                self.line(format!("movq {a}, %rsi"));
                self.call("forge_get");
                self.line(format!("cmpq ${tag}, %rax\n  sete %al\n  movzbq %al, %rax"));
            }
            AdtPayload(obj) if obj.ty==Type::OptionInt => {
                let a = self.expr(obj)?;
                self.line(format!("movq {a}, %rsi\n  addq $8, %rsi"));
                self.call("forge_get");
            }
            _ => return Err("E_ARRAY_IR: unsupported expression".into()),
        }
        self.next = base;
        let result = self.temp();
        self.line(format!("movq %rax, {result}"));
        if self.code.len() > LIMIT { return Err("E_SOURCE_LIMIT: assembly size".into()); }
        Ok(result)
    }

    fn body(&mut self, stmts: &[TStmt]) -> R<()> {
        for stmt in stmts {
            let before = self.next;
            match stmt {
                TStmt::Set(i,arg) => {
                    self.expr(arg)?;
                    self.line(format!("movq %rax, {}",local(*i)));
                }
                TStmt::FieldSet {obj,offset,value,..} => {
                    let base = self.expr(obj)?;
                    let v = self.expr(value)?;
                    self.line(format!("movq {base}, %rsi\n  addq ${offset}, %rsi\n  movq {v}, %rdx"));
                    self.call("forge_put");
                }
                TStmt::Expr(e) => { self.expr(e)?; }
                TStmt::Return(arg) => {
                    if let Some(e)=arg { self.expr(e)?; }
                    else { self.line("xorl %eax, %eax"); }
                    self.line("leave\n  ret");
                }
                TStmt::If(arms,other) => {
                    let end = self.label();
                    for (cond,body) in arms {
                        let next = self.label();
                        self.expr(cond)?;
                        self.line(format!("testq %rax, %rax\n  je {next}"));
                        self.body(body)?;
                        self.line(format!("jmp {end}\n{next}:"));
                    }
                    if let Some(body)=other { self.body(body)?; }
                    self.line(format!("{end}:"));
                }
                TStmt::Loop { cond, body, update } => {
                    let (test,step,end) = (self.label(),self.label(),self.label());
                    self.line(format!("{test}:"));
                    if let Some(c)=cond {
                        self.expr(c)?;
                        self.line(format!("testq %rax, %rax\n  je {end}"));
                    }
                    self.loops.push((step.clone(),end.clone()));
                    self.body(body)?;
                    self.loops.pop();
                    self.line(format!("{step}:"));
                    self.body(update)?;
                    self.line(format!("jmp {test}\n{end}:"));
                }
                TStmt::Block(body) => self.body(body)?,
                TStmt::Continue | TStmt::Break => {
                    let (step,end) = self.loops.last().ok_or("E_ARRAY_IR: loop control")?;
                    let dest = if matches!(stmt,TStmt::Continue) { step } else { end };
                    self.line(format!("jmp {dest}"));
                }
                TStmt::Panic(code) => self.line(format!(
                    "movq -8(%rbp), %rdx\n  movl ${code}, (%rdx)\n  jmp {}_fault",self.prefix)),
                TStmt::Unreachable => self.guard("jmp",11),
                _ => return Err("E_ARRAY_IR: unsupported statement".into()),
            }
            self.next = before;
            if self.code.len() > LIMIT { return Err("E_SOURCE_LIMIT: assembly size".into()); }
        }
        Ok(())
    }
}

fn visit(p:&TProgram, i:u32, depth:usize, seen:&mut BTreeMap<u32,(usize,usize)>, out:&mut String) -> R<(usize,usize)> {
    if depth >= 64 { return Err("E_ARRAY_IR: maximum call depth".into()); }
    if let Some(&(n,bytes))=seen.get(&i) {
        if n==0 || n+depth>64 { return Err("E_ARRAY_IR: recursive or deep call".into()); }
        return Ok((n,bytes));
    }
    seen.insert(i,(0,0));
    let f = p.funcs.get(i as usize).ok_or("E_ARRAY_IR: invalid call")?;
    let scalars = |t| matches!(t,Type::Int|Type::Class(_)|Type::Bool|Type::Float|Type::OptionInt);
    if f.params.len()+f.locals.len()>1024 || (f.ret!=Type::Void && !scalars(f.ret))
        || !f.params.iter().chain(&f.locals).all(|&t|scalars(t)) {
        return Err("E_ARRAY_IR: unsupported frame".into());
    }
    let slots = 1 + f.params.len() + f.locals.len();
    let mut fun = Function {
        code:String::new(), prefix:format!(".Lf{i}"), next:slots, peak:slots,
        labels:0, calls:Vec::new(), loops:Vec::new(),
    };
    for j in 0..f.params.len() {
        fun.line(format!("movq {}(%rsi), %rax\n  movq %rax, {}",j*8,slot(2+j)));
    }
    for j in 0..f.locals.len() {
        fun.line(format!("movq $0, {}",slot(2+f.params.len()+j)));
    }
    fun.body(&f.body)?;
    if f.ret==Type::Void { fun.line("xorl %eax, %eax\n  leave\n  ret"); }
    for error in [11,1,8] {
        fun.line(format!(".Lf{i}_error{error}:\n  movq -8(%rbp), %rdx\n  movl ${error}, (%rdx)\n  jmp .Lf{i}_fault"));
    }
    fun.line(format!(".Lf{i}_fault:\n  xorl %eax, %eax\n  leave\n  ret"));
    let frame = (8*fun.peak + 15) & !15;
    writeln!(out, ".Lf{i}:\n  pushq %rbp\n  movq %rsp, %rbp\n  subq ${frame}, %rsp\n  movq %rdi, -8(%rbp)").unwrap();
    out.push_str(&fun.code);
    if out.len()>LIMIT { return Err("E_SOURCE_LIMIT: assembly size".into()); }
    let (mut length,mut stack) = (1,0);
    for j in fun.calls {
        let (n,bytes) = visit(p,j,depth+1,seen,out)?;
        length=length.max(1+n);
        stack=stack.max(bytes);
    }
    stack += frame + 16;
    if stack>STACK_LIMIT { return Err("E_ARRAY_IR: cumulative stack budget".into()); }
    seen.insert(i,(length,stack));
    Ok((length,stack))
}

fn compile(source:&str,unit:u32) -> R<String> {
    let p=atto_compiler::check_hosted_ir(source).map_err(|e| e.to_string())?;
    let entry=p.funcs.get(p.main as usize).ok_or("E_ARRAY_IR: missing entry")?;
    if !entry.params.is_empty() || entry.ret!=Type::Int || !p.data.is_empty() || !p.heap {
        return Err("E_ARRAY_IR: expected closed hosted numeric array program with main(): int".into());
    }
    let mut out = format!(".text\n.globl atto_forge_array_{unit}\n.type atto_forge_array_{unit}, @function\natto_forge_array_{unit}:\n");
    visit(&p,p.main,0,&mut BTreeMap::new(),&mut out)?;
    out.push_str(".section .note.GNU-stack,\"\",@progbits\n");
    Ok(out)
}

fn run() -> R<()> {
    let args: Vec<_> = std::env::args_os().collect();
    if args.len()!=4 || args[2]!="-o" || !Path::new(&args[1]).extension().is_some_and(|x|x=="atto")
        || !Path::new(&args[3]).extension().is_some_and(|x|x=="s") {
        return Err("usage: atto-forge-array input.atto -o GuestN.s".into());
    }
    let mut source = String::new();
    std::fs::File::open(&args[1]).map_err(|e| e.to_string())?
        .take(atto_compiler::SOURCE_CAP as u64 + 1)
        .read_to_string(&mut source).map_err(|e| e.to_string())?;
    let unit = Path::new(&args[3]).file_stem().and_then(|v| v.to_str())
        .and_then(|v| v.strip_prefix("Guest")).and_then(|v| v.parse::<u32>().ok())
        .ok_or("E_ARRAY_IR: output must be GuestN.s with numeric N")?;
    let ir = compile(&source,unit)?;
    let mut file = std::fs::OpenOptions::new().write(true).create_new(true)
        .open(&args[3]).map_err(|e| e.to_string())?;
    if let Err(e) = file.write_all(ir.as_bytes()).and_then(|_|file.sync_all()) {
        drop(file);
        let _ = std::fs::remove_file(&args[3]);
        return Err(e.to_string());
    }
    Ok(())
}
fn main() {
    if let Err(message) = run() { eprintln!("{message}"); std::process::exit(1); }
}
