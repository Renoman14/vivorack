/* Runs a function under a Windows structured-exception frame. A crash inside a
   plugin (access violation, divide by zero, uncaught C++ exception...) returns the
   exception code instead of ending the program. Handlers inside the plugin run first,
   so copy-protection code that relies on its own exceptions keeps working. */
#if defined(_WIN32) && defined(__x86_64__) && defined(__GNUC__)
__asm__(
"    .text\n"
"    .p2align 4\n"
"    .globl vr_guarded_call\n"
"    .def vr_guarded_call; .scl 2; .type 32; .endef\n"
"    .seh_proc vr_guarded_call\n"
"vr_guarded_call:\n"
"    pushq %rbx\n"
"    .seh_pushreg %rbx\n"
"    subq $32, %rsp\n"
"    .seh_stackalloc 32\n"
"    .seh_endprologue\n"
"    .seh_handler __C_specific_handler, @except\n"
"    .seh_handlerdata\n"
"    .long 1\n"
"    .rva .Lvr_begin, .Lvr_end\n"
"    .long 1\n"
"    .rva .Lvr_except\n"
"    .text\n"
"    movq %rcx, %rax\n"
"    movq %rdx, %rcx\n"
".Lvr_begin:\n"
"    call *%rax\n"
"    nop\n"
".Lvr_end:\n"
"    xorl %eax, %eax\n"
"    jmp .Lvr_out\n"
".Lvr_except:\n"
"    testl %eax, %eax\n"
"    jne .Lvr_out\n"
"    movl $1, %eax\n"
".Lvr_out:\n"
"    addq $32, %rsp\n"
"    popq %rbx\n"
"    ret\n"
"    .seh_endproc\n");
#endif
