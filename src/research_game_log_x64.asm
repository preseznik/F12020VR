; The lab game log (research_game_log.cpp) on F1_2020_dx12.exe's own logger.
;
; f12020vrLogEnabledThunk, on 225850(channel hash) -> al (the channel is enabled): answers al = 1 for the requested
; channels' hashes (f12020vrGameLogChannels, 8 slots, 0 unused) and otherwise tail-jumps into the original. It changes
; only al and the flags, a subset of what the original changes (rax, rcx, rdx, r8-r11, flags).
;
; f12020vrLogWriteThunk, on 225900(channel name, format, ...): stores r8 and r9 in their home slots (as the original's
; own first instructions do), then, register-transparent as AGENTS.md requires (research_wheel_x64.asm's frame), calls
; f12020vrGameLogWrite(channel, format, the variable arguments from the home slot of the third, the return address),
; restores every register and tail-jumps into the original, or returns when the message's channel is one this trace
; turned on (the original is void).
EXTERN f12020vrGameLogChannels:DWORD
EXTERN f12020vrRealLogEnabled:QWORD
EXTERN f12020vrRealLogWrite:QWORD
EXTERN f12020vrGameLogWrite:PROC

.code
f12020vrLogEnabledThunk PROC
    test ecx, ecx
    je original
    cmp ecx, dword ptr [f12020vrGameLogChannels]
    je enabled
    cmp ecx, dword ptr [f12020vrGameLogChannels + 4]
    je enabled
    cmp ecx, dword ptr [f12020vrGameLogChannels + 8]
    je enabled
    cmp ecx, dword ptr [f12020vrGameLogChannels + 12]
    je enabled
    cmp ecx, dword ptr [f12020vrGameLogChannels + 16]
    je enabled
    cmp ecx, dword ptr [f12020vrGameLogChannels + 20]
    je enabled
    cmp ecx, dword ptr [f12020vrGameLogChannels + 24]
    je enabled
    cmp ecx, dword ptr [f12020vrGameLogChannels + 28]
    je enabled
original:
    jmp qword ptr [f12020vrRealLogEnabled]
enabled:
    mov al, 1
    ret
f12020vrLogEnabledThunk ENDP

f12020vrLogWriteThunk PROC FRAME
    mov qword ptr [rsp + 18h], r8
    mov qword ptr [rsp + 20h], r9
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
    ; The third argument's home slot: the entry rsp + 18h = rsp + 80h + 38h + 18h.
    lea r8, [rsp + 0D0h]
    ; The return address: the entry rsp = rsp + 80h + 38h.
    mov r9, qword ptr [rsp + 0B8h]
    call f12020vrGameLogWrite
    ; Nonzero: a channel this trace turned on, written here; the game's writer is skipped (it needs state that exists
    ; only later in startup, [2485618], and is void). The flags carry the answer past lea and the pops.
    mov dword ptr [rsp], eax
    movdqa xmm0, xmmword ptr [rsp + 20h]
    movdqa xmm1, xmmword ptr [rsp + 30h]
    movdqa xmm2, xmmword ptr [rsp + 40h]
    movdqa xmm3, xmmword ptr [rsp + 50h]
    movdqa xmm4, xmmword ptr [rsp + 60h]
    movdqa xmm5, xmmword ptr [rsp + 70h]
    cmp dword ptr [rsp], 0
    lea rsp, [rsp + 80h]
    pop r11
    pop r10
    pop r9
    pop r8
    pop rdx
    pop rcx
    pop rax
    jne consumed
    jmp qword ptr [f12020vrRealLogWrite]
consumed:
    ret
f12020vrLogWriteThunk ENDP
END
