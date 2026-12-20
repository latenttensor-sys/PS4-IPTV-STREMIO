/* SPDX-License-Identifier: GPL-3.0-only
 * NEXT2 Hardware Lab, profile C: the OpenOrbis crt1.o (toolchain/.../openorbis/lib/crt1.o) rebuilt byte for byte from
 * its objdump (sections, sizes, values, relocations), with ONE difference: the kernel memory parameter's word at 0x10
 * (sceKernelFlexibleMemorySize, fpPS4 ps4_elf.pas / shadPS4's process parameter model) points to a 64-bit size, the
 * flexible memory this process asks the system for (LAB_FLEX_BYTES). OpenOrbis leaves it null (the system default).
 * The lab's build script checks the linked ELF: the process parameter must carry the pointer and the value.
 */
#ifndef LAB_FLEX_BYTES
#error LAB_FLEX_BYTES
#endif

    .text
    .globl _start
_start:
    jmp _start_ps4_c
    .byte 0x0f, 0x1f, 0x00

    .section .text._start_ps4_c,"ax",@progbits
    .globl _start_ps4_c
    .type _start_ps4_c,@function
_start_ps4_c:
    movl (%rdi), %esi
    leaq 8(%rdi), %rdx
    movq main@GOTPCREL(%rip), %rdi
    movq _init@GOTPCREL(%rip), %rcx
    movq _fini@GOTPCREL(%rip), %r8
    xorl %r9d, %r9d
    jmp __libc_start_main@PLT
    .size _start_ps4_c, .-_start_ps4_c
    .weak _init
    .weak _fini

    .data
sceLibcHeapExtendedAlloc:
    .long 1, 0
sceLibcHeapSize:
    .quad 0xffffffffffffffff
sce_libc_heap_delayed_alloc:
    .long 0
sce_libc_heap_extended_alloc:
    .long 0
__dso_handle:
    .quad 0
_sceLibc:
    .quad 0
lab_flexible_size:
    .quad LAB_FLEX_BYTES

    .section .data.rel.ro._sceLibcParam,"aw",@progbits
    .p2align 3
_sceLibcParam:
    .quad 0x90
    .long 0x0c, 1
    .quad sceLibcHeapSize
    .quad 0
    .quad sceLibcHeapExtendedAlloc
    .quad 0
    .quad sceLibcMallocReplace
    .quad sceLibcNewReplace
    .quad 0, 0, 0, 0
    .quad sceLibcMallocReplaceForTls
    .zero 0x90 - 0x68

    .section .data.rel.ro._sceKernelMemParam,"aw",@progbits
    .p2align 3
_sceKernelMemParam:
    .quad 0x30
    .quad 0
    .quad lab_flexible_size
    .zero 0x30 - 0x18

    .section .data.rel.ro._sceKernelFsParam,"aw",@progbits
    .p2align 3
_sceKernelFsParam:
    .quad 0x10
    .quad 0

    .section .data.rel.ro._sceLibcMallocReplace,"aw",@progbits
    .p2align 3
sceLibcMallocReplace:
    .quad 0x70
    .quad 1
    .zero 0x70 - 0x10

    .section .data.rel.ro._sceLibcNewReplace,"aw",@progbits
    .p2align 3
sceLibcNewReplace:
    .quad 0x70
    .quad 2
    .zero 0x70 - 0x10

    .section .data.rel.ro._sceLibcMallocReplaceForTls,"aw",@progbits
    .p2align 3
sceLibcMallocReplaceForTls:
    .quad 0x38
    .quad 1
    .zero 0x38 - 0x10

    .section .data.sce_process_param,"aw",@progbits
    .p2align 3
_sceProcessParam:
    .quad 0x50
    .ascii "ORBI"
    .long 3
    .long 0x04508101
    .long 0
    .zero 0x38 - 0x18
    .quad _sceLibcParam
    .quad _sceKernelMemParam
    .quad _sceKernelFsParam

    .bss
    .globl __ps4Argv
    .p2align 4
    .type __ps4Argv,@object
__ps4Argv:
    .zero 0x20
    .size __ps4Argv, 0x20

    .section .note.GNU-stack,"",@progbits
