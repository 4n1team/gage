@ N-Gage layer: import gate, old-style TRAP, register restore. ARM state only.
    .arch armv6
    .syntax unified
    .text
    .arm
    .align 2

@ Every gated import of the old binary lands here with ip = import index.
@ Re-aligns the stack to 8 bytes (old APCS code keeps only 4), copies 8 stack argument words, calls ng_import_table[ip].
    .global ng_gate_common
    .type ng_gate_common, %function
ng_gate_common:
    push {r4, r5, lr}
    ldr r4, =ng_trace_pos
    ldr r5, [r4]
    add r5, r5, #1
    and r5, r5, #255
    str r5, [r4]
    ldr r4, =ng_trace_buf
    str ip, [r4, r5, lsl #2]
    ldr r4, =ng_cur_import
    str ip, [r4]
    mov r4, sp
    sub sp, sp, #32
    bic sp, sp, #7
    ldr lr, [r4, #12]
    str lr, [sp, #0]
    ldr lr, [r4, #16]
    str lr, [sp, #4]
    ldr lr, [r4, #20]
    str lr, [sp, #8]
    ldr lr, [r4, #24]
    str lr, [sp, #12]
    ldr lr, [r4, #28]
    str lr, [sp, #16]
    ldr lr, [r4, #32]
    str lr, [sp, #20]
    ldr lr, [r4, #36]
    str lr, [sp, #24]
    ldr lr, [r4, #40]
    str lr, [sp, #28]
    ldr r5, =ng_import_table
    ldr r5, [r5]
    ldr ip, [r5, ip, lsl #2]
    blx ip
    mov sp, r4
    pop {r4, r5, lr}
    bx lr
    .ltorg

@ TInt TTrap::Trap(TInt& aResult)  - setjmp half. Bound directly into the IAT (no gate) so the saved state is the caller's.
    .global ng_Trap
    .type ng_Trap, %function
ng_Trap:
    stmia r0, {r4-r11}
    str sp, [r0, #32]
    str lr, [r0, #36]
    push {r4, lr}
    mov r4, sp
    bic sp, sp, #7
    bl ng_trap_push
    mov sp, r4
    pop {r4, lr}
    mov r0, #0
    bx lr

    .global ng_trap_resume
    .type ng_trap_resume, %function
ng_trap_resume:
    ldr ip, [r0, #32]
    ldr lr, [r0, #36]
    ldmia r0, {r4-r11}
    mov sp, ip
    mov r0, #1
    bx lr

@ void TTrap::UnTrap()  (static)
    .global ng_UnTrap_gate
    .type ng_UnTrap_gate, %function
ng_UnTrap_gate:
    push {r4, lr}
    mov r4, sp
    bic sp, sp, #7
    bl ng_UnTrap
    mov sp, r4
    pop {r4, lr}
    bx lr

@ void ng_ctx_switch(u32 *save_sp, u32 new_sp): co-operative switch between game threads (each has its own stack)
    .global ng_ctx_switch
    .type ng_ctx_switch, %function
ng_ctx_switch:
    push {r4-r11, lr}
    str sp, [r0]
    mov sp, r1
    pop {r4-r11, lr}
    bx lr

@ first code of a new thread
    .global ng_thread_boot
    .type ng_thread_boot, %function
ng_thread_boot:
    bic sp, sp, #7
    bl ng_thread_main
1:  b 1b
