"""Independent checker for the deliberately narrow emitted AMD64 scalar ABI.

Consumes verified textual IR and the entire assembler artifact. Not a general
x86 decoder, proof of the assembler/linker, or runtime guest security gate.
"""
import re

def verify_native_scalar_artifact(ir, asm, multiblock):
    ops=ir.strip().splitlines()
    n=len(ops)
    limit=1024 if multiblock else 128
    if not 2<=n<=limit:
        raise ValueError("IR size outside profile")
    symbol="oresforge_actor_blocks" if multiblock else "oresforge_actor_leaf"
    frame=((48+8*n+15)//16)*16+8
    lines=asm.splitlines()
    pos=0
    def expect(*expected):
        nonlocal pos
        for line in expected:
            if pos>=len(lines) or lines[pos].strip()!=line:
                raise ValueError(f"artifact mismatch at line {pos+1}: expected {line!r}")
            pos+=1
    def slot(i):
        return f"{48+8*i}(%rsp)"
    def operand(x, i):
        v=int(x)
        if not 0<=v<i: raise ValueError("IR operand not previously defined")
        return slot(v)
    expect(".text",f".globl {symbol}",f".type {symbol},@function",f"{symbol}:",
           "testq %rdi, %rdi","jz .Lactor_invalid","testq %rsi, %rsi","jz .Lactor_invalid",
           f"subq ${frame}, %rsp","movq %rsi, 0(%rsp)","movq %rdx, 8(%rsp)",
           "movq %rcx, 16(%rsp)","movq %r8, 24(%rsp)","movq %r9, 32(%rsp)","movq %rdi, 40(%rsp)")
    for i,op in enumerate(ops):
        if i%128==0:
            expect("movq 40(%rsp), %rdi",f"movl ${min(n-i,128)}, %esi",
                   "call oresforge_actor_admit_work@PLT","testl %eax, %eax","jnz .Lactor_denied")
        if i==n-1:
            match=re.fullmatch(r"ret %(\d+)",op)
            if not match:raise ValueError("missing terminal return")
            expect(f"movq {operand(match[1],i)}, %rax","movq 0(%rsp), %rdx","movq %rax, (%rdx)",
                   "xorl %eax, %eax","jmp .Lactor_done")
            continue
        match=re.fullmatch(r"%(\d+) = (const\.i64|param\.i64) (-?\d+)",op)
        if match:
            if int(match[1])!=i: raise ValueError("IR definition order")
            v=int(match[3])
            if match[2]=="const.i64":
                if not -(1<<63)<=v<(1<<63): raise ValueError("IR constant range")
                expect(f"movabs ${v}, %rax")
            else:
                if not 0<=v<4: raise ValueError("IR parameter index")
                expect(f"movq {8+8*v}(%rsp), %rax")
        else:
            match=re.fullmatch(r"%(\d+) = (add|sub|mul)\.i64\.checked %(\d+), %(\d+)",op)
            if not match or int(match[1])!=i: raise ValueError("unsupported IR definition")
            mnemonic={"add":"addq","sub":"subq","mul":"imulq"}[match[2]]
            expect(f"movq {operand(match[3],i)}, %rax",
                   f"{mnemonic} {operand(match[4],i)}, %rax","jo .Lactor_overflow")
        expect(f"movq %rax, {slot(i)}")
    expect(".Lactor_denied:","movl $1, %eax","jmp .Lactor_done",".Lactor_overflow:",
           "movl $2, %eax",".Lactor_done:",f"addq ${frame}, %rsp","ret",
           ".Lactor_invalid:","movl $3, %eax","ret",f".size {symbol}, .-{symbol}",
           '.section .note.GNU-stack,"",@progbits')
    if pos!=len(lines):raise ValueError("unexpected trailing assembly")

def check_mutations(ir, asm, multiblock):
    mutations=[
        ("call oresforge_actor_admit_work@PLT","nop"),
        ("jnz .Lactor_denied","jz .Lactor_denied"),
        ("testl %eax, %eax","xorl %eax, %eax"),
        ("movq 40(%rsp), %rdi","movq 0(%rsp), %rdi"),
        ("movq %rsi, 0(%rsp)","movq %rsi, 8(%rsp)"),
        ("movq %rax, 48(%rsp)","movq %rax, 0(%rsp)"),
        ("movq %rax, (%rdx)","nop"),
        ("jmp .Lactor_done","jmp .Lactor_invalid"),
        ("jo .Lactor_overflow","jno .Lactor_overflow"),
        ("movl $2, %eax","xorl %eax, %eax"),
        ("movl $1, %eax","xorl %eax, %eax"),
        ("call oresforge_actor_admit_work@PLT","call oresforge_actor_admit_work@PLT\n  movq %rax, (%rdx)"),
    ]
    weight=re.search(r"movl \$(\d+), %esi",asm)
    if not weight:raise ValueError("missing weight")
    mutations.append((weight[0], "movl $0, %esi"))
    for old,new in mutations:
        if old not in asm:raise ValueError(f"missing mutation anchor {old}")
        try:verify_native_scalar_artifact(ir,asm.replace(old,new,1),multiblock)
        except ValueError:continue
        raise ValueError(f"mutation accepted: {old}")
    try:verify_native_scalar_artifact(ir,asm+"  nop\n",multiblock)
    except ValueError:return len(mutations)+1
    raise ValueError("trailing instruction accepted")
