// The second step of booting on a BIOS PC. mbr.S loads this (sectors 1-32) to 0x8000 and jumps
// here in 16-bit real mode. We load the bridge (bridge.c and its drivers: the mini-UEFI that
// TryonOS runs on) from sectors 64-703 to 0x10000, switch the CPU to 64-bit long mode with every
// address below 64 GB mapped to itself, and start the bridge.
//
// We also keep bios_call here: the bridge calls it (from 64-bit mode) to use the BIOS, which
// only works in 16-bit real mode. It drops the CPU back to real mode, does the int, and comes
// back. That's how a 64-bit program reads the disk, sets the screen mode, reads keys... on a
// BIOS PC.
//
// Low memory while TryonOS runs:
//   0x07000-0x07bff  real-mode stack (for BIOS calls)     0x08000  this code
//   0x10000-0x6ffff  the bridge                           0x70000  64 KB for BIOS calls' data
//   0x80000-0x8ffff  the first 64-bit stack               0x100000 page tables (264 KB)

.set BRIDGE,       0x10000
.set BRIDGE_LBA,   64
.set BRIDGE_SECTS, 640            // 320 KB
.set PAGES,        0x100000       // PML4, then a PDPT, then 64 page directories

.code16
.global start
start:
    cli
    xor %ax, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov $0x7c00, %sp
    sti
    mov %dl, boot_drive

load:                             // the bridge, 64 sectors (32 KB) at a time
    mov $dap, %si
    mov $0x42, %ah
    mov boot_drive, %dl
    int $0x13
    jc fail
    addw $0x800, dap_seg
    addl $64, dap_lba
    decw chunks
    jnz load

    mov $0x2401, %ax              // the A20 line on (addresses over 1 MB), via the BIOS...
    int $0x15
    in $0x92, %al                 // ...and the "fast A20" port
    or $2, %al
    and $0xfe, %al
    out %al, $0x92

    cli
    lgdtl gdtr
    mov %cr0, %eax
    or $1, %eax                   // protected mode
    mov %eax, %cr0
    ljmpl $0x08, $pm32

fail:
    mov $msg, %si
1:  lodsb
    test %al, %al
    jz 2f
    mov $0x0e, %ah
    int $0x10
    jmp 1b
2:  hlt
    jmp 2b

.code32
pm32:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %fs
    mov %ax, %gs
    mov %ax, %ss
    mov $0x90000, %esp

    mov $PAGES, %edi              // page tables: clear 66 pages
    xor %eax, %eax
    mov $(66 * 1024), %ecx
    rep stosl
    movl $(PAGES + 0x1003), PAGES // PML4[0] -> the PDPT
    mov $(PAGES + 0x1000), %edi   // PDPT[0..63] -> the 64 page directories
    mov $(PAGES + 0x2003), %eax
    mov $64, %ecx
1:  mov %eax, (%edi)
    add $4096, %eax
    add $8, %edi
    loop 1b
    mov $(PAGES + 0x2000), %edi   // 32768 entries of 2 MB: 0 to 64 GB
    xor %ebx, %ebx
2:  mov %ebx, %eax
    shl $21, %eax
    or $0x83, %eax                // present, writable, 2 MB page
    mov %eax, (%edi)
    mov %ebx, %eax
    shr $11, %eax                 // the address's top half
    mov %eax, 4(%edi)
    add $8, %edi
    inc %ebx
    cmp $32768, %ebx
    jb 2b

    mov %cr4, %eax
    or $0x620, %eax               // PAE, and SSE on (OSFXSR, OSXMMEXCPT)
    mov %eax, %cr4
    mov $PAGES, %eax
    mov %eax, %cr3
    mov $0xc0000080, %ecx         // EFER: long mode on
    rdmsr
    or $0x100, %eax
    wrmsr
    mov %cr0, %eax
    and $0xfffffffb, %eax         // no FPU emulation
    or $0x80000002, %eax          // paging on (that enters long mode), FPU monitoring
    mov %eax, %cr0
    ljmp $0x18, $lm64

.code64
lm64:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %ax, %fs
    mov %ax, %gs
    mov $0x90000, %rsp

    mov $1, %eax                  // AVX on, if the CPU has it (chat uses it)
    cpuid
    bt $26, %ecx                  // XSAVE?
    jnc 4f
    mov %ecx, %esi
    mov %cr4, %rax
    or $(1 << 18), %rax           // OSXSAVE
    mov %rax, %cr4
    mov $3, %eax                  // x87 and SSE state...
    bt $28, %esi
    jnc 3f
    or $4, %eax                   // ...and AVX
3:  xor %edx, %edx
    xor %ecx, %ecx
    xsetbv
4:
    mov $BRIDGE, %ebx             // the bridge's entry point, from its PE header
    mov 0x3c(%rbx), %eax
    add %rbx, %rax
    mov 0x28(%rax), %eax
    add %rbx, %rax
    mov $bootinfo, %ecx           // bridge_main(&bootinfo)
    sub $32, %rsp
    call *%rax
5:  cli
    hlt
    jmp 5b

// ---------------------------------------------------------------- calling the BIOS
// int bios_call(REGS *r): r->intnum with the registers in r; they come back changed.
// REGS: eax ebx ecx edx esi edi ebp (4 bytes each), ds es flags (2 each), intnum (1).
.global bios_call
bios_call:
    push %rbx
    push %rbp
    push %rsi
    push %rdi
    push %r12
    push %r13
    push %r14
    push %r15
    pushfq
    cli
    mov %rsp, saved_rsp
    mov %rcx, saved_regs
    mov %rcx, %rsi
    mov $regs, %edi
    mov $36, %ecx
    rep movsb
    movb regs + 34, %al
    movb %al, intnum              // the int instruction below gets this number
    pushq $0x08                   // to 32-bit code (compatibility mode)
    mov $cm32, %eax
    push %rax
    lretq
.code32
cm32:
    mov %cr0, %eax                // paging off: out of long mode
    and $0x7fffffff, %eax
    mov %eax, %cr0
    mov $0xc0000080, %ecx
    rdmsr
    and $0xfffffeff, %eax
    wrmsr
    ljmp $0x20, $pm16             // to 16-bit protected mode
.code16
pm16:
    mov $0x28, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %ax, %fs
    mov %ax, %gs
    mov %cr0, %eax                // protected mode off: real mode
    and $0xfffffffe, %eax
    mov %eax, %cr0
    ljmp $0, $rm16
rm16:
    xor %ax, %ax
    mov %ax, %ds
    mov %ax, %ss
    mov %ax, %fs
    mov %ax, %gs
    mov $0x7c00, %sp
    lidtl rm_idtr                 // the BIOS's interrupt table at address 0
    mov regs + 30, %ax
    mov %ax, %es
    mov regs + 0, %eax
    mov regs + 4, %ebx
    mov regs + 8, %ecx
    mov regs + 12, %edx
    mov regs + 16, %esi
    mov regs + 20, %edi
    mov regs + 24, %ebp
    mov regs + 28, %ds
    sti
    .byte 0xcd                    // int ...
intnum: .byte 0
    cli
    mov %eax, %cs:regs + 0
    mov %ebx, %cs:regs + 4
    mov %ecx, %cs:regs + 8
    mov %edx, %cs:regs + 12
    mov %esi, %cs:regs + 16
    mov %edi, %cs:regs + 20
    mov %ebp, %cs:regs + 24
    mov %ds, %cs:regs + 28
    mov %es, %cs:regs + 30
    pushfw
    popw %cs:regs + 32
    xor %ax, %ax                  // and back to long mode
    mov %ax, %ds
    lgdtl gdtr
    mov %cr0, %eax
    or $1, %eax
    mov %eax, %cr0
    ljmpl $0x08, $pm32b
.code32
pm32b:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov %ax, %fs
    mov %ax, %gs
    mov $0xc0000080, %ecx
    rdmsr
    or $0x100, %eax
    wrmsr
    mov %cr0, %eax
    or $0x80000000, %eax
    mov %eax, %cr0
    ljmp $0x18, $lm64b
.code64
lm64b:
    mov $0x10, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    lidt lm_idtr
    mov saved_rsp, %rsp
    mov saved_regs, %rdi
    mov $regs, %esi
    mov $36, %ecx
    rep movsb
    popfq
    pop %r15
    pop %r14
    pop %r13
    pop %r12
    pop %rdi
    pop %rsi
    pop %rbp
    pop %rbx
    ret

// ---------------------------------------------------------------- crashes
// The CPU's exceptions (divide by zero, bad memory access...) come to these 32 stubs, which
// call the bridge's handler with: vector, error code, then what the CPU pushed (rip, cs,
// rflags, rsp, ss). The bridge fills in the interrupt table (IDT) and lm_idtr.
.macro ISR n, err
isr\n:
.if \err == 0
    push $0
.endif
    push $\n
    jmp isr_common
.endm
ISR 0,0
ISR 1,0
ISR 2,0
ISR 3,0
ISR 4,0
ISR 5,0
ISR 6,0
ISR 7,0
ISR 8,1
ISR 9,0
ISR 10,1
ISR 11,1
ISR 12,1
ISR 13,1
ISR 14,1
ISR 15,0
ISR 16,0
ISR 17,1
ISR 18,0
ISR 19,0
ISR 20,0
ISR 21,1
ISR 22,0
ISR 23,0
ISR 24,0
ISR 25,0
ISR 26,0
ISR 27,0
ISR 28,0
ISR 29,1
ISR 30,1
ISR 31,0
isr_common:
    mov %rsp, %rcx
    and $-16, %rsp
    sub $32, %rsp
    mov exc_handler, %rax
    call *%rax
1:  cli
    hlt
    jmp 1b

// ---------------------------------------------------------------- data
.balign 8
// What the bridge gets: how to call the BIOS, the disk we booted from, the crash stubs.
bootinfo:
    .quad bios_call
    .quad isr_table
    .quad lm_idtr
exc_handler:
    .quad 0
boot_drive:
    .byte 0
.balign 8
isr_table:
    .quad isr0, isr1, isr2, isr3, isr4, isr5, isr6, isr7, isr8, isr9, isr10, isr11
    .quad isr12, isr13, isr14, isr15, isr16, isr17, isr18, isr19, isr20, isr21, isr22, isr23
    .quad isr24, isr25, isr26, isr27, isr28, isr29, isr30, isr31
saved_rsp:  .quad 0
saved_regs: .quad 0
regs:       .space 36
.balign 8
gdt:
    .quad 0
    .quad 0x00cf9a000000ffff      // 0x08: 32-bit code
    .quad 0x00cf92000000ffff      // 0x10: data
    .quad 0x00af9a000000ffff      // 0x18: 64-bit code
    .quad 0x00009a000000ffff      // 0x20: 16-bit code
    .quad 0x000092000000ffff      // 0x28: 16-bit data
gdt_end:
gdtr:    .word gdt_end - gdt - 1
         .long gdt
rm_idtr: .word 0x3ff
         .long 0
.balign 8
lm_idtr: .word 0
         .quad 0
.balign 4
dap:     .byte 16, 0
         .word 64
         .word 0
dap_seg: .word BRIDGE >> 4
dap_lba: .quad BRIDGE_LBA
chunks:  .word BRIDGE_SECTS / 64
msg:     .asciz "TryonOS: can't read the bridge from the disk"
