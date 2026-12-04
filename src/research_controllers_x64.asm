; The lab controller trace's entry on F1_2020_dx12.exe's controller flag setter 123bc20(set, car index, value, flag),
; register-transparent as AGENTS.md requires (research_wheel_x64.asm's frame): saves rax, rcx, rdx, r8-r11 and
; xmm0-xmm5, calls research_controllers.cpp's f12020vrControllerFlagTrace with the four arguments as they came and the
; return address as the fifth, restores every register and tail-jumps into the original.
EXTERN f12020vrControllerFlagTrace:PROC
EXTERN f12020vrRealControllerFlag:QWORD

.code
f12020vrControllerFlagThunk PROC FRAME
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
    ; Entry rsp is 8 mod 16; 7 pushes make it 0 mod 16. 20h shadow space, the fifth argument at 20h (10h with its
    ; padding) and 60h for xmm0-xmm5 keep the call aligned; the return address is then at 90h + 38h.
    sub rsp, 90h
    .allocstack 90h
    .endprolog
    movdqa xmmword ptr [rsp + 30h], xmm0
    movdqa xmmword ptr [rsp + 40h], xmm1
    movdqa xmmword ptr [rsp + 50h], xmm2
    movdqa xmmword ptr [rsp + 60h], xmm3
    movdqa xmmword ptr [rsp + 70h], xmm4
    movdqa xmmword ptr [rsp + 80h], xmm5
    mov rax, qword ptr [rsp + 0C8h]
    mov qword ptr [rsp + 20h], rax
    call f12020vrControllerFlagTrace
    movdqa xmm0, xmmword ptr [rsp + 30h]
    movdqa xmm1, xmmword ptr [rsp + 40h]
    movdqa xmm2, xmmword ptr [rsp + 50h]
    movdqa xmm3, xmmword ptr [rsp + 60h]
    movdqa xmm4, xmmword ptr [rsp + 70h]
    movdqa xmm5, xmmword ptr [rsp + 80h]
    add rsp, 90h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    jmp qword ptr [f12020vrRealControllerFlag]
f12020vrControllerFlagThunk ENDP
END
