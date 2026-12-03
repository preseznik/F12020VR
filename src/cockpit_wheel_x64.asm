; Follow (cockpit_wheel.cpp): entered by MinHook's jump inside F1_2020_dx12.exe's steering clip setter (16a570) at
; 16a5d6, where rbx is the car and xmm6 the steering clip's phase (0..1, 0.5 centred) for the two calls that follow.
; Computes the phase in place, without a call or the stack:
;     if [car+125a] (the game's steering animation on): xmm6 = 0.5 - 0.5 * clamp([car+f60] * scale, -1, 1)
; then jumps into the trampoline (the moved lea rdx,[rcx+598h], then back to 16a5dd). Only xmm6, which 16a570 saved in
; its prologue and owns, and the flags change; the flags are dead there (the next instructions are lea, movaps and a
; call). A NaN steering gives -1 from maxss (the second operand), so the phase stays within 0..1.
EXTERN f12020vrWheelScale:DWORD
EXTERN f12020vrRealSteeringPhase:QWORD

.const
wheelHalf      DWORD 3F000000h ; 0.5
wheelMinusHalf DWORD 0BF000000h ; -0.5
wheelOne       DWORD 3F800000h ; 1.0
wheelMinusOne  DWORD 0BF800000h ; -1.0

.code
f12020vrSteeringPhaseThunk PROC
    cmp byte ptr [rbx + 125Ah], 0
    je original
    movss xmm6, dword ptr [rbx + 0F60h]
    mulss xmm6, dword ptr [f12020vrWheelScale]
    maxss xmm6, dword ptr [wheelMinusOne]
    minss xmm6, dword ptr [wheelOne]
    mulss xmm6, dword ptr [wheelMinusHalf]
    addss xmm6, dword ptr [wheelHalf]
original:
    jmp qword ptr [f12020vrRealSteeringPhase]
f12020vrSteeringPhaseThunk ENDP
END
