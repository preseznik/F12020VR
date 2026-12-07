; The direct start's entries on F1_2020_dx12.exe. First GameModeBenchmark::update (e07210)(mode, timing), register-transparent
; as AGENTS.md requires (the frame of game_hooks_x64.asm's camera handler entry): saves rax, rcx, rdx, r8-r11 and
; xmm0-xmm5, calls direct_start.cpp's f12020vrBenchmarkUpdate with the mode, restores every register and tail-jumps
; into the original, which then runs exactly as if called directly. Windows x64 has no red zone below rsp.
EXTERN f12020vrBenchmarkUpdate:PROC
EXTERN f12020vrRealBenchmarkUpdate:QWORD
EXTERN f12020vrRealSetting:QWORD
EXTERN f12020vrSettingOverrides:DWORD
EXTERN f12020vrSettingReads:DWORD

.code
f12020vrBenchmarkUpdateThunk PROC FRAME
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
    call f12020vrBenchmarkUpdate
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
    jmp qword ptr [f12020vrRealBenchmarkUpdate]
f12020vrBenchmarkUpdateThunk ENDP

; The direct start's difficulty and assists (Launcher > Difficulty and assists) on F1_2020_dx12.exe's
; DifficultySystem::getSetting (adb0b0)(system, index, player) -> eax: for the primary player (r8d 0) and an index below
; 20h whose f12020vrSettingOverrides entry is not -1, counts the read in f12020vrSettingReads and returns the entry;
; otherwise tail-jumps into the original with every argument as it came (rdx only zero-extended: the original reads
; edx alone). It changes rax, the upper half of rdx and the flags, a subset of what the original changes (rax, rcx, rdx,
; r8-r11, flags), and reads no stack, so callers that keep values in volatile registers see what they would see.
f12020vrSettingThunk PROC
    cmp edx, 20h
    jae original
    test r8d, r8d
    jne original
    mov edx, edx
    lea rax, f12020vrSettingOverrides
    cmp dword ptr [rax + rdx*4], -1
    je original
    lea rax, f12020vrSettingReads
    inc dword ptr [rax + rdx*4]
    lea rax, f12020vrSettingOverrides
    mov eax, dword ptr [rax + rdx*4]
    ret
original:
    jmp qword ptr [f12020vrRealSetting]
f12020vrSettingThunk ENDP
END
