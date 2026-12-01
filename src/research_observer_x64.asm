; Research proxy only: transparent entry thunk for the passive projection observer (research_patch.cpp).
;
; F1_2020.exe is built with whole-program optimisation, so callers may keep live values in registers
; the Microsoft x64 convention calls volatile when the compiler knows the callee leaves them alone: the
; first observer, a plain C++ detour, clobbered r10 that 148a2e0 still used after calling 153aed0, and
; the game crashed (2026-12-01). This thunk therefore saves rax, rcx, rdx, r8-r11, records the call, puts
; every register back and tail-jumps into the original, which then runs exactly as if called directly
; and returns straight to the game's caller. Windows x64 has no red zone, so the stack below rsp is free.
EXTERN f12020vrRecordProjection:PROC
EXTERN f12020vrRealProjection:QWORD
EXTERN f12020vrRecordCameraCommand:PROC
EXTERN f12020vrRealCameraCommand:QWORD

; The same entry for every passive observer: save the registers a whole-program-optimised caller may rely on,
; call the recorder with the original arguments (rcx, rdx, r8) and the caller's return address (r9), restore,
; tail-jump into the original.
OBSERVER_THUNK MACRO thunkName, recorder, original
thunkName PROC FRAME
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
    sub rsp, 20h
    .allocstack 20h
    .endprolog
    mov r9, qword ptr [rsp + 20h + 38h]
    call recorder
    add rsp, 20h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    jmp qword ptr [original]
thunkName ENDP
ENDM

.code
; The set-camera command handler 148a2e0(handler, command, payload): see research_patch.cpp.
OBSERVER_THUNK f12020vrCameraCommandThunk, f12020vrRecordCameraCommand, f12020vrRealCameraCommand

f12020vrProjectionThunk PROC FRAME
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
    ; Entry rsp is 8 mod 16; 7 pushes make it 0 mod 16, and 20h shadow space keeps the call aligned.
    sub rsp, 20h
    .allocstack 20h
    .endprolog
    mov r9, qword ptr [rsp + 20h + 38h] ; the game caller's return address
    call f12020vrRecordProjection       ; (params rcx, out rdx, flag r8b, return address r9)
    add rsp, 20h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    jmp qword ptr [f12020vrRealProjection]
f12020vrProjectionThunk ENDP
END
