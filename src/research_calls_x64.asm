; Research proxy only: generic entries for the call recorder (research_patch.cpp, F12020VR_RESEARCH_CALLS=1).
; Each entry saves rax, rcx, rdx, r8-r11 and xmm0-xmm3 (D3D11 passes floats in them, e.g. ClearDepthStencilView),
; calls f12020vrRecordCall with its slot number and the call's first three register arguments, restores everything
; and tail-jumps into the slot's original.
EXTERN f12020vrRecordCall:PROC
EXTERN f12020vrCallOriginals:QWORD

CALL_THUNK MACRO slot
f12020vrCallThunk&slot& PROC FRAME
    push rax
    .pushreg rax
    push rcx
    .pushreg rcx
    push rdx
    .pushreg rdx
    push r8
    .pushreg r8
    push r9
    .pushreg r9
    push r10
    .pushreg r10
    push r11
    .pushreg r11
    ; Entry rsp is 8 mod 16; seven pushes make it 0 mod 16. 20h shadow space and four xmm saves keep it aligned.
    sub rsp, 60h
    .allocstack 60h
    movdqa xmmword ptr [rsp + 20h], xmm0
    .savexmm128 xmm0, 20h
    movdqa xmmword ptr [rsp + 30h], xmm1
    .savexmm128 xmm1, 30h
    movdqa xmmword ptr [rsp + 40h], xmm2
    .savexmm128 xmm2, 40h
    movdqa xmmword ptr [rsp + 50h], xmm3
    .savexmm128 xmm3, 50h
    .endprolog
    ; f12020vrRecordCall(slot, this, first argument, second argument)
    mov r9, r8
    mov r8, rdx
    mov rdx, rcx
    mov ecx, slot
    call f12020vrRecordCall
    movdqa xmm0, xmmword ptr [rsp + 20h]
    movdqa xmm1, xmmword ptr [rsp + 30h]
    movdqa xmm2, xmmword ptr [rsp + 40h]
    movdqa xmm3, xmmword ptr [rsp + 50h]
    add rsp, 60h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    jmp qword ptr [f12020vrCallOriginals + slot * 8]
f12020vrCallThunk&slot& ENDP
ENDM

THUNK_ADDRESS MACRO slot
    DQ f12020vrCallThunk&slot&
ENDM

.code
counter = 0
REPT 256
    CALL_THUNK %counter
    counter = counter + 1
ENDM

.const
PUBLIC f12020vrCallThunks
f12020vrCallThunks LABEL QWORD
counter = 0
REPT 256
    THUNK_ADDRESS %counter
    counter = counter + 1
ENDM
END
