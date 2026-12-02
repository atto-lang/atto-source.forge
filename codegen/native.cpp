#include "codegen/native.hpp"
#include <bit>
#include <algorithm>
#include <cstdint>
#include <sstream>
#include <stdexcept>
namespace oresforge {
Arch parse_arch(std::string_view name) {
  if (name=="x86_64" || name=="amd64") return Arch::X86_64;
  if (name=="arm64" || name=="aarch64") return Arch::ARM64;
  throw std::runtime_error("unsupported architecture");
}
std::string emit_asm(const Program& p,Arch arch) {
  // Entire supported source subset is constant arithmetic. Evaluate with
  // checked semantics first; do not emit unchecked native arithmetic.
  if (arch != Arch::X86_64 && arch != Arch::ARM64)
    throw std::runtime_error("unsupported architecture");
  const std::int64_t value=interpret(p);
  std::ostringstream out;
  out<<".text\n.globl oresforge_entry\noresforge_entry:\n";
  if (arch==Arch::X86_64) {
    out<<"  movabs $"<<value<<", %rax\n";
  } else {
    std::uint64_t bits=std::bit_cast<std::uint64_t>(value);
    out<<"  movz x0, #"<<(bits&0xffffULL)<<"\n";
    for (unsigned shift=16;shift<64;shift+=16)
      out<<"  movk x0, #"<<((bits>>shift)&0xffffULL)<<", lsl #"<<shift<<"\n";
  }
  out<<"  ret\n";
  out<<(arch==Arch::X86_64?".section .note.GNU-stack,\"\",@progbits\n":".section .note.GNU-stack,\"\",%progbits\n");
  return out.str();
}
// Linux System V x86-64 and AAPCS64 integer-argument ABI only.
// Computed SSA results have 8-byte slots; immutable incoming parameters
// stay in ABI registers in this call-free leaf. No calls, frame pointer,
// heap allocation, register allocator, or generated helper-function ABI yet.
// FULL_GUEST_AOT_TODO (platform-conformance #321): This emitter handles a
// bounded scalar instruction frame, not an entire statically closed .atto
// module graph. Preserve the working native arithmetic lane while adding
// separately verified call/receiver dispatch, typed ownership, actors,
// async continuations, exception cleanup and transitive native linking.
// The constant-folding emit_asm path above must not be counted as compiled
// runtime guest execution for a general application.
// ZERO_TRACING_GC_TODO: No heap use in this scalar frame does not certify
// process/FFI zero GC. Add actor-owned bounded arenas, 32-bit relative
// handles with generation fences, checked borrow/drop and cancellation/
// supervisor retirement proofs before advertising full zero-GC AOT.
static std::string emit_runtime_asm_impl(const Program& p,Arch arch,bool cache_layout) {
  if (arch != Arch::X86_64 && arch != Arch::ARM64)
    throw std::runtime_error("unsupported architecture");
  verify(p);
  if (p.instructions.size()>4096)
    throw std::runtime_error("runtime native instruction budget exceeded");
  for (const auto& ins:p.instructions)
    if (ins.op==Op::Div)
      throw std::runtime_error("runtime i64 division lowering not supported");
  // The verified IR is straight-line, with one terminal return and no
  // calls. Arithmetic scratch registers never overlap the incoming ABI
  // registers. Allocate slots only for computed values, not parameters
  // or the return instruction.
  std::vector<std::size_t> offsets(p.instructions.size());
  std::size_t slot_count=0;
  for (std::size_t i=0;i<p.instructions.size();++i) {
    const auto op=p.instructions[i].op;
    if (cache_layout || (op!=Op::Parameter && op!=Op::Return)) offsets[i]=8u*slot_count++;
  }
  const std::size_t bytes=((slot_count*8u+15u)/16u)*16u;
  if (bytes>32768u) throw std::runtime_error("runtime native frame budget exceeded");
  std::ostringstream out;
  out<<".text\n.globl oresforge_entry\n.type oresforge_entry, @function\noresforge_entry:\n";
  if (arch==Arch::X86_64) {
    if (bytes) out<<"  subq $"<<bytes<<", %rsp\n";
    constexpr const char* params[]={"%rdi","%rsi","%rdx","%rcx"};
    for (std::size_t i=0;i<p.instructions.size();++i) {
      const auto& ins=p.instructions[i];
      const auto slot=[&](int index) {
        return std::to_string(offsets[static_cast<std::size_t>(index)])+"(%rsp)";
      };
      const auto operand=[&](int index) -> std::string {
        const auto& value=p.instructions[static_cast<std::size_t>(index)];
        if (!cache_layout && value.op==Op::Parameter) return params[static_cast<std::size_t>(value.value)];
        return slot(index);
      };
      if (ins.op==Op::Constant) {
        out<<"  movabs $"<<ins.value<<", %rax\n"
           <<"  movq %rax, "<<slot(static_cast<int>(i))<<"\n";
      } else if (ins.op==Op::Parameter) {
        if (cache_layout) out<<"  movq "<<params[static_cast<std::size_t>(ins.value)]<<", "<<slot(static_cast<int>(i))<<"\n";
        continue;
      } else if (ins.op==Op::Return) {
        out<<"  movq "<<operand(ins.a)<<", %rax\n";
        if (bytes) out<<"  addq $"<<bytes<<", %rsp\n";
        out<<"  ret\n";
      } else {
        out<<"  movq "<<operand(ins.a)<<", %rax\n";
        switch(ins.op) {
          case Op::Add: out<<"  addq ";break;
          case Op::Sub: out<<"  subq ";break;
          case Op::Mul: out<<"  imulq ";break;
          default: throw std::runtime_error("unexpected runtime opcode");
        }
        out<<operand(ins.b)<<", %rax\n"
           <<"  jo .Loresforge_overflow\n"
           <<"  movq %rax, "<<slot(static_cast<int>(i))<<"\n";
      }
    }
    out<<".Loresforge_overflow:\n  ud2\n";
  } else {
    // AArch64 load/store unsigned scaled offsets reach up to 32760 bytes.
    // Split SP adjustments into 16-byte multiples representable as immediates.
    auto adjust=[&](bool down){
      std::size_t remaining=bytes;
      while(remaining) {
        const auto part=std::min<std::size_t>(remaining,4080u);
        out<<(down?"  sub sp, sp, #":"  add sp, sp, #")<<part<<"\n";
        remaining-=part;
      }
    };
    auto slot=[&](int index){
      return "[sp, #"+std::to_string(offsets[static_cast<std::size_t>(index)])+"]";
    };
    const auto read=[&](int index,const std::string& target){
      const auto& value=p.instructions[static_cast<std::size_t>(index)];
      if (value.op==Op::Parameter) {
        const auto incoming="x"+std::to_string(value.value);
        if (incoming!=target) out<<"  mov "<<target<<", "<<incoming<<"\n";
      } else {
        out<<"  ldr "<<target<<", "<<slot(index)<<"\n";
      }
    };
    adjust(true);
    for (std::size_t i=0;i<p.instructions.size();++i) {
      const auto& ins=p.instructions[i];
      if (ins.op==Op::Constant) {
        const auto bits=std::bit_cast<std::uint64_t>(ins.value);
        out<<"  movz x11, #"<<(bits&0xffffULL)<<"\n";
        for (unsigned shift=16;shift<64;shift+=16)
          out<<"  movk x11, #"<<((bits>>shift)&0xffffULL)<<", lsl #"<<shift<<"\n";
        out<<"  str x11, "<<slot(static_cast<int>(i))<<"\n";
      } else if (ins.op==Op::Parameter) {
        continue;
      } else if (ins.op==Op::Return) {
        read(ins.a,"x0");
        adjust(false);
        out<<"  ret\n";
      } else {
        read(ins.a,"x9");
        read(ins.b,"x10");
        if (ins.op==Op::Add) out<<"  adds x11, x9, x10\n  b.vs .Loresforge_overflow\n";
        else if (ins.op==Op::Sub) out<<"  subs x11, x9, x10\n  b.vs .Loresforge_overflow\n";
        else if (ins.op==Op::Mul) {
          out<<"  mul x11, x9, x10\n"
             <<"  smulh x12, x9, x10\n"
             <<"  asr x13, x11, #63\n"
             <<"  cmp x12, x13\n"
             <<"  b.ne .Loresforge_overflow\n";
        } else throw std::runtime_error("unexpected runtime opcode");
        out<<"  str x11, "<<slot(static_cast<int>(i))<<"\n";
      }
    }
    out<<".Loresforge_overflow:\n  brk #0\n";
  }
  out<<".size oresforge_entry, .-oresforge_entry\n";
  out<<(arch==Arch::X86_64?".section .note.GNU-stack,\"\",@progbits\n":".section .note.GNU-stack,\"\",%progbits\n");
  return out.str();
}

std::string emit_runtime_asm(const Program& p,Arch arch) {
  return emit_runtime_asm_impl(p,arch,false);
}

// Retain the existing cache admission grammar and its reserved return slot.
// The ordinary runtime emitter continues to use register operands.
std::string emit_cache_scalar_asm(const Program& p) {
  return emit_runtime_asm_impl(p,Arch::X86_64,true);
}

static std::string emit_actor_scalar_asm(const Program& p,Arch arch,bool multiblock) {
  if(arch!=Arch::X86_64) throw std::runtime_error("actor leaf requires x86_64");
  verify(p);
  if(p.instructions.size()>(multiblock?1024u:128u))
    throw std::runtime_error(multiblock?"actor blocks exceed 1024-work admission limit":
                                        "actor leaf exceeds 128-work admission limit");
  for(const auto& ins:p.instructions)
    if(ins.op==Op::Div) throw std::runtime_error("actor leaf division unsupported");
  // SysV: ctx, out, four i64 parameters. Spill all live arguments before
  // the admission call; it may cooperatively park on this native stack.
  // A single bounded leaf is precharged before any arithmetic or result
  // publication. A failed admission/trap leaves the output untouched.
  // Output, four arguments and context occupy the first 48 bytes.
  const std::size_t bytes=((48+p.instructions.size()*8+15)/16)*16+8;
  std::ostringstream out;
  const char* symbol=multiblock?"oresforge_actor_blocks":"oresforge_actor_leaf";
  out<<".text\n.globl "<<symbol<<"\n.type "<<symbol<<",@function\n"
     <<symbol<<":\n  testq %rdi, %rdi\n  jz .Lactor_invalid\n"
     <<"  testq %rsi, %rsi\n  jz .Lactor_invalid\n  subq $"<<bytes<<", %rsp\n"
     <<"  movq %rsi, 0(%rsp)\n  movq %rdx, 8(%rsp)\n  movq %rcx, 16(%rsp)\n"
     <<"  movq %r8, 24(%rsp)\n  movq %r9, 32(%rsp)\n  movq %rdi, 40(%rsp)\n";
  const auto slot=[](std::size_t i){return std::to_string(48+i*8)+"(%rsp)";};
  for(std::size_t i=0;i<p.instructions.size();++i) {
    // All live SSA values and context survive caller-clobbered registers
    // and a parked native continuation. Return is charged like any op.
    if(i%128==0) {
      const auto weight=std::min<std::size_t>(128,p.instructions.size()-i);
      out<<"  movq 40(%rsp), %rdi\n  movl $"<<weight<<", %esi\n"
         <<"  call oresforge_actor_admit_work@PLT\n  testl %eax, %eax\n  jnz .Lactor_denied\n";
    }
    const auto& ins=p.instructions[i];
    if(ins.op==Op::Constant) out<<"  movabs $"<<ins.value<<", %rax\n";
    else if(ins.op==Op::Parameter) out<<"  movq "<<8+8*ins.value<<"(%rsp), %rax\n";
    else if(ins.op==Op::Return) {
      out<<"  movq "<<slot(static_cast<std::size_t>(ins.a))<<", %rax\n"
         <<"  movq 0(%rsp), %rdx\n  movq %rax, (%rdx)\n  xorl %eax, %eax\n"
         <<"  jmp .Lactor_done\n";
      continue;
    } else {
      out<<"  movq "<<slot(static_cast<std::size_t>(ins.a))<<", %rax\n";
      switch(ins.op) {
        case Op::Add: out<<"  addq ";break;
        case Op::Sub: out<<"  subq ";break;
        case Op::Mul: out<<"  imulq ";break;
        default: throw std::runtime_error("unexpected actor leaf opcode");
      }
      out<<slot(static_cast<std::size_t>(ins.b))<<", %rax\n  jo .Lactor_overflow\n";
    }
    out<<"  movq %rax, "<<slot(i)<<"\n";
  }
  out<<".Lactor_denied:\n  movl $1, %eax\n  jmp .Lactor_done\n"
     <<".Lactor_overflow:\n  movl $2, %eax\n.Lactor_done:\n  addq $"<<bytes<<", %rsp\n  ret\n"
     <<".Lactor_invalid:\n  movl $3, %eax\n  ret\n"
     <<".size "<<symbol<<", .-"<<symbol<<"\n.section .note.GNU-stack,\"\",@progbits\n";
  return out.str();
}

std::string emit_actor_leaf_asm(const Program& p,Arch arch) {
  return emit_actor_scalar_asm(p,arch,false);
}
std::string emit_actor_blocks_asm(const Program& p,Arch arch) {
  return emit_actor_scalar_asm(p,arch,true);
}

}
