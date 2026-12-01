; Entries for hooks on F1_2020.exe's own functions (AGENTS.md): F1_2020.exe is built with whole-program optimisation,
; so a caller may keep live values in registers the x64 convention calls volatile (r10 at 148a6a7 crashed a plain
; C++ detour, 2026-12-01). Each entry saves rax, rcx, rdx and r8-r11, calls its C++ function with the original
; arguments (rcx, rdx, r8) and the caller's return address (r9), restores every register and tail-jumps into the
; original, which then runs exactly as if called directly. Windows x64 has no red zone below rsp.
EXTERN f12020vrCameraCommand:PROC
EXTERN f12020vrRealCameraHandler:QWORD

.code
; The set-camera command handler 148a2e0(handler, command, payload): cockpit_vr.cpp.
f12020vrCameraHandlerThunk PROC FRAME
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
    mov r9, qword ptr [rsp + 20h + 38h]
    call f12020vrCameraCommand
    add rsp, 20h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    jmp qword ptr [f12020vrRealCameraHandler]
f12020vrCameraHandlerThunk ENDP
END
