/* SPDX-License-Identifier: GPL-2.0 */
/*
 * Minimal ARM64 DTB-override shim for Onyx Boox C69HD (QCS2290 / ABL)
 *
 * Qualcomm's ABL enforces ufdt_apply_overlay(stock_dtbo_a) on boot images,
 * rejecting any mainline DTB passed via fastboot boot. We pass the stock DTB
 * to satisfy ABL, then replace x0 with our embedded mainline DTB and jump
 * straight into the mainline ARM64 Linux Image (with embedded initramfs).
 *
 * Layout:
 *   0x000000 .. 0x000fff : ARM64 Image header + trampoline
 *   0x001000 .. 0x1fffff : embedded mainline DTB (qcs2290-onyx-c69.dtb)
 *   0x200000 .. end      : mainline Linux ARM64 Image (2 MiB aligned!)
 */

.section .text.head, "ax"
.global _start
_start:
    /* Standard 64-byte ARM64 Linux Image header */
    b       real_start          /* 0x00: code0 (jump past header) */
    .long   0                   /* 0x04: code1 */
    .quad   0                   /* 0x08: text_offset */
    .quad   0x02a00000          /* 0x10: image_size (42 MiB — covers 2M + kernel + bss) */
    .quad   0x0000000a          /* 0x18: flags (LE, 4K pages, place anywhere) */
    .quad   0                   /* 0x20: res2 */
    .quad   0                   /* 0x28: res3 */
    .quad   0                   /* 0x30: res4 */
    .ascii  "ARM\x64"           /* 0x38: magic */
    .long   0                   /* 0x3c: res5 */

real_start:
    /* Wait — x0 currently holds ABL's stock+dtbo DTB; replace with ours! */
    adr     x0, _dtb_start
    mov     x1, xzr
    mov     x2, xzr
    mov     x3, xzr

    /* Ensure instruction fetch sees clean trampoline state, jump to Image */
    b       _kernel_start

.balign 0x1000
_dtb_start:
    .incbin "DTB_PATH"
_dtb_end:

.balign 0x200000
_kernel_start:
    .incbin "IMAGE_PATH"
_kernel_end:
