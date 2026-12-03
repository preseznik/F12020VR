; The lab wheel trace's entry on F1_2020_dx12.exe's cockpit update (16d3f0)(car), register-transparent as AGENTS.md
; requires (direct_start_x64.asm's frame): saves rax, rcx, rdx, r8-r11 and xmm0-xmm5, calls research_wheel.cpp's
; f12020vrWheelTrace with the car, restores every register and tail-jumps into the original.
EXTERN f12020vrWheelTrace:PROC
EXTERN f12020vrRealCockpitUpdate:QWORD

.code
f12020vrCockpitUpdateThunk PROC FRAME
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
    call f12020vrWheelTrace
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
    jmp qword ptr [f12020vrRealCockpitUpdate]
f12020vrCockpitUpdateThunk ENDP
END
