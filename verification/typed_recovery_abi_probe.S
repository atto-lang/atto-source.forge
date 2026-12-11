.text
.globl checked_entry
.type checked_entry,@function
checked_entry:
  pushq %rbp
  pushq %rbx
  pushq %r12
  pushq %r13
  pushq %r14
  pushq %r15
  subq $24,%rsp
  movq %rsp,8(%rsp)
  movq $101,%rbp
  movq $102,%rbx
  movq $103,%r12
  movq $104,%r13
  movq $105,%r14
  movq $106,%r15
  call oreslang_scalar_entry
  cmpq %rsp,8(%rsp)
  jne .Lbad
  cmpq $101,%rbp
  jne .Lbad
  cmpq $102,%rbx
  jne .Lbad
  cmpq $103,%r12
  jne .Lbad
  cmpq $104,%r13
  jne .Lbad
  cmpq $105,%r14
  jne .Lbad
  cmpq $106,%r15
  jne .Lbad
  jmp .Ldone
.Lbad:
  ud2
.Ldone:
  addq $24,%rsp
  popq %r15
  popq %r14
  popq %r13
  popq %r12
  popq %rbx
  popq %rbp
  ret
.size checked_entry,.-checked_entry
.section .note.GNU-stack,"",@progbits
