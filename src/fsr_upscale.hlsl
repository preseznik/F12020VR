// AMD FidelityFX Super Resolution 1 (MIT, .deps/FidelityFX-FSR v1.0.2) for the 3D eyes (fsr_upscale.h): EASU upscales
// the game's smaller frame to the eye image's size, RCAS sharpens it. Compiled twice by fxc (shader model 5.1, the
// 32-bit path that every D3D12 GPU runs): FSR_EASU=1 and FSR_RCAS=1. Input and output are the game's gamma-encoded
// 8-bit colour, the perceptual space both passes expect. AMD's sample (FSR_Pass.hlsl) has the same structure.
#define FsrRootSignature "RootConstants(num32BitConstants=16, b0), DescriptorTable(SRV(t0), UAV(u0)), " \
    "StaticSampler(s0, filter=FILTER_MIN_MAG_MIP_LINEAR, addressU=TEXTURE_ADDRESS_CLAMP, addressV=TEXTURE_ADDRESS_CLAMP, addressW=TEXTURE_ADDRESS_CLAMP)"

cbuffer Constants : register(b0) {
    uint4 Const0;
    uint4 Const1;
    uint4 Const2;
    uint4 Const3;
};

#define A_GPU 1
#define A_HLSL 1
#include "ffx_a.h"

SamplerState Linear : register(s0);
Texture2D Input : register(t0);
RWTexture2D<float4> Output : register(u0);

#ifdef FSR_EASU
#define FSR_EASU_F 1
AF4 FsrEasuRF(AF2 p) { return Input.GatherRed(Linear,p,int2(0,0)); }
AF4 FsrEasuGF(AF2 p) { return Input.GatherGreen(Linear,p,int2(0,0)); }
AF4 FsrEasuBF(AF2 p) { return Input.GatherBlue(Linear,p,int2(0,0)); }
#else
#define FSR_RCAS_F 1
AF4 FsrRcasLoadF(ASU2 p) { return Input.Load(int3(ASU2(p),0)); }
void FsrRcasInputF(inout AF1 r,inout AF1 g,inout AF1 b) {}
#endif

#include "ffx_fsr1.h"

void Filter(AU2 position) {
    AF3 colour;
#ifdef FSR_EASU
    FsrEasuF(colour,position,Const0,Const1,Const2,Const3);
#else
    FsrRcasF(colour.r,colour.g,colour.b,position,Const0);
#endif
    Output[position]=float4(colour,1);
}

// 64 threads, each four pixels of a 16x16 tile (AMD's swizzle). Writes outside the image are dropped.
[RootSignature(FsrRootSignature)]
[numthreads(64,1,1)]
void main(uint3 local : SV_GroupThreadID,uint3 group : SV_GroupID) {
    AU2 position=ARmp8x8(local.x)+AU2(group.x<<4u,group.y<<4u);
    Filter(position);
    position.x+=8u;
    Filter(position);
    position.y+=8u;
    Filter(position);
    position.x-=8u;
    Filter(position);
}
