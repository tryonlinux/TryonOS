// The first sector of the disk, run by the BIOS at 0x7c00 in 16-bit real mode. It only has
// room to load the next step: 32 sectors from sector 1 (boot.S) to 0x8000, then jump there.
// (Bytes 440-511 hold the partition table; the Makefile copies only our first 440 bytes.)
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
    ljmp $0, $go                 // some BIOSes start us at 07c0:0000: make CS 0
go:
    mov %dl, drive               // the BIOS says which disk we booted from
    mov $0x41, %ah               // can it read by sector number (LBA)?
    mov $0x55aa, %bx
    int $0x13
    jc fail
    mov $dap, %si
    mov $0x42, %ah               // read
    mov drive, %dl
    int $0x13
    jc fail
    mov drive, %dl
    ljmp $0, $0x8000

fail:
    mov $msg, %si
1:  lodsb
    test %al, %al
    jz 2f
    mov $0x0e, %ah               // print a character
    int $0x10
    jmp 1b
2:  hlt
    jmp 2b

drive: .byte 0
msg:   .asciz "TryonOS: this disk can't be read (no BIOS LBA support)"
.balign 4
dap:   .byte 16, 0               // disk address packet: its size
       .word 32                  // sectors
       .word 0x8000, 0           // to 0000:8000
       .quad 1                   // from sector 1
