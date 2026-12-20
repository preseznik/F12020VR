; Entries for hooks on F1_2020.exe's own functions (AGENTS.md): F1_2020.exe is built with whole-program optimisation,
; so a caller may keep live values in registers the x64 convention calls volatile (r10 at 148a6a7 crashed a plain
; C++ detour, 2026-12-01). Each entry saves rax, rcx, rdx and r8-r11, calls its C++ function with the original
; arguments (rcx, rdx, r8) and the caller's return address (r9), restores every register and tail-jumps into the
; original, which then runs exactly as if called directly. xmm0-xmm5 are saved too: the C++ side does float maths,
; and a caller that knows the callee may keep live values there. Windows x64 has no red zone below rsp.
EXTERN f12020vrCameraCommand:PROC
EXTERN f12020vrRealCameraHandler:QWORD

.code
; The set-camera command handler (F1_2020.exe 148a2e0, F1_2020_dx12.exe 1497ae0)(handler, command, payload):
; cockpit_vr.cpp.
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
    ; Entry rsp is 8 mod 16; 7 pushes make it 0 mod 16. 60h for xmm0-xmm5 and 20h shadow space keep the call aligned.
    sub rsp, 80h
    .allocstack 80h
    .endprolog
    movdqa xmmword ptr [rsp + 20h], xmm0
    movdqa xmmword ptr [rsp + 30h], xmm1
    movdqa xmmword ptr [rsp + 40h], xmm2
    movdqa xmmword ptr [rsp + 50h], xmm3
    movdqa xmmword ptr [rsp + 60h], xmm4
    movdqa xmmword ptr [rsp + 70h], xmm5
    mov r9, qword ptr [rsp + 80h + 38h]
    call f12020vrCameraCommand
    movdqa xmm0, xmmword ptr [rsp + 20h]
    movdqa xmm1, xmmword ptr [rsp + 30h]
    movdqa xmm2, xmmword ptr [rsp + 40h]
    movdqa xmm3, xmmword ptr [rsp + 50h]
    movdqa xmm4, xmmword ptr [rsp + 60h]
    movdqa xmm5, xmmword ptr [rsp + 70h]
    add rsp, 80h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    jmp qword ptr [f12020vrRealCameraHandler]
f12020vrCameraHandlerThunk ENDP

; Research (F12020VR_RESEARCH_TAA_FILL=1): the TAA pass's constant fill (F1_2020_dx12.exe 1534930, vtable 22236a8 slot 2),
; read-only (cockpit_vr.cpp, TaaFill).
EXTERN f12020vrTaaFill:PROC
EXTERN f12020vrRealTaaFill:QWORD
f12020vrTaaFillThunk PROC FRAME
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
    sub rsp, 80h
    .allocstack 80h
    .endprolog
    movdqa xmmword ptr [rsp + 20h], xmm0
    movdqa xmmword ptr [rsp + 30h], xmm1
    movdqa xmmword ptr [rsp + 40h], xmm2
    movdqa xmmword ptr [rsp + 50h], xmm3
    movdqa xmmword ptr [rsp + 60h], xmm4
    movdqa xmmword ptr [rsp + 70h], xmm5
    mov r9, qword ptr [rsp + 80h + 38h]
    call f12020vrTaaFill
    movdqa xmm0, xmmword ptr [rsp + 20h]
    movdqa xmm1, xmmword ptr [rsp + 30h]
    movdqa xmm2, xmmword ptr [rsp + 40h]
    movdqa xmm3, xmmword ptr [rsp + 50h]
    movdqa xmm4, xmmword ptr [rsp + 60h]
    movdqa xmm5, xmmword ptr [rsp + 70h]
    add rsp, 80h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    jmp qword ptr [f12020vrRealTaaFill]
f12020vrTaaFillThunk ENDP
END
