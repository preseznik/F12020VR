; In F1_2020_dx12.exe's surface effect at 1978b4e (wheel_surface.cpp). Only the
; steering lane of xmm0 changes. rdi is the surface effect, rbp the effect device,
; and al contains the updated sign bit. The original applies the device lane mask.
EXTERN f12020vrSurfaceForce:PROC
EXTERN f12020vrRealSurface:QWORD

.code
f12020vrSurfaceThunk PROC FRAME
    ; Mid-function rsp is 16-byte aligned (push rdi, sub rsp,60h). Save the flags and
    ; every volatile register before calling C++, including the three other lanes.
    pushfq
    .allocstack 8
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
    sub rsp,80h
    .allocstack 80h
    .endprolog
    movdqa xmmword ptr [rsp+20h],xmm0
    movdqa xmmword ptr [rsp+30h],xmm1
    movdqa xmmword ptr [rsp+40h],xmm2
    movdqa xmmword ptr [rsp+50h],xmm3
    movdqa xmmword ptr [rsp+60h],xmm4
    movdqa xmmword ptr [rsp+70h],xmm5
    cmp byte ptr [rbp+0C0h],0   ; the game's unsigned gamepad mix
    jne restore
    mov rdx,rdi
    mov r8,[rbp]
    movzx r9d,al
    call f12020vrSurfaceForce
    movss dword ptr [rsp+20h],xmm0
restore:
    movdqa xmm0,xmmword ptr [rsp+20h]
    movdqa xmm1,xmmword ptr [rsp+30h]
    movdqa xmm2,xmmword ptr [rsp+40h]
    movdqa xmm3,xmmword ptr [rsp+50h]
    movdqa xmm4,xmmword ptr [rsp+60h]
    movdqa xmm5,xmmword ptr [rsp+70h]
    add rsp,80h
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    popfq
    jmp qword ptr [f12020vrRealSurface]
f12020vrSurfaceThunk ENDP
END
