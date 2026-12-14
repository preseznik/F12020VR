#include "fsr_upscale.h"
#include <cmath>
#include <cstdint>
#include <cstring>
// The shaders (fsr_upscale.hlsl), compiled by fxc at build time.
#include "fsr_easu_cs.h"
#include "fsr_rcas_cs.h"
// AMD's constant setup, the CPU side of the same headers (as in AMD's sample, FSR_Filter.cpp).
#pragma warning(push,0)
#define A_CPU 1
#include "ffx_a.h"
#include "ffx_fsr1.h"
#pragma warning(pop)

namespace f12020vr {
namespace {
using Microsoft::WRL::ComPtr;

D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) noexcept {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource=resource;
    barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore=before; barrier.Transition.StateAfter=after;
    return barrier;
}
D3D12_TEXTURE_COPY_LOCATION Subresource(ID3D12Resource* resource) noexcept {
    D3D12_TEXTURE_COPY_LOCATION location{};
    location.pResource=resource; location.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; location.SubresourceIndex=0;
    return location;
}
ComPtr<ID3D12Resource> Texture(ID3D12Device* device,DXGI_FORMAT format,UINT width,UINT height,bool unordered,D3D12_RESOURCE_STATES state,const wchar_t* name) {
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=width; desc.Height=height; desc.DepthOrArraySize=1; desc.MipLevels=1;
    desc.Format=format; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags=unordered ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    ComPtr<ID3D12Resource> texture;
    if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&texture)))) return nullptr;
    texture->SetName(name);
    return texture;
}
bool TypedStore(ID3D12Device* device,DXGI_FORMAT format) noexcept {
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support{format,{},{}};
    return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT,&support,sizeof(support))) &&
           (support.Support2&D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE);
}
}

bool FsrUpscale::Initialize(ID3D12Device* device,DXGI_FORMAT backFormat,UINT inputWidth,UINT inputHeight,UINT outputWidth,UINT outputHeight,float sharpness) {
    Reset();
    const unsigned family=FormatFamily(backFormat);
    if(!device || !family || !inputWidth || !inputHeight || outputWidth<inputWidth || outputHeight<inputHeight ||
       outputWidth>D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || outputHeight>D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION) return false;
    // The image's byte order: the source keeps the back buffer's, the last pass writes the image's (copies need one
    // family). Typeless storage with UNORM views reads and writes the gamma-encoded bytes as they are.
    const DXGI_FORMAT typeless=family==1 ? DXGI_FORMAT_R8G8B8A8_TYPELESS : DXGI_FORMAT_B8G8R8A8_TYPELESS;
    const DXGI_FORMAT unorm=family==1 ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
    if(!TypedStore(device,unorm) || !TypedStore(device,DXGI_FORMAT_R8G8B8A8_UNORM)) return false;
    try {
        bool created=SUCCEEDED(device->CreateRootSignature(0,g_fsrEASU,sizeof(g_fsrEASU),IID_PPV_ARGS(&root_)));
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature=root_.Get();
        pipeline.CS={g_fsrEASU,sizeof(g_fsrEASU)};
        created=created && SUCCEEDED(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&easu_)));
        pipeline.CS={g_fsrRCAS,sizeof(g_fsrRCAS)};
        created=created && SUCCEEDED(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&rcas_)));
        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.NumDescriptors=4; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        created=created && SUCCEEDED(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&heap_)));
        if(created) {
            source_=Texture(device,typeless,inputWidth,inputHeight,false,D3D12_RESOURCE_STATE_COPY_DEST,L"F12020VR FSR input");
            upscaled_=Texture(device,DXGI_FORMAT_R8G8B8A8_UNORM,outputWidth,outputHeight,true,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,L"F12020VR FSR upscaled");
            sharpened_=Texture(device,typeless,outputWidth,outputHeight,true,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,L"F12020VR FSR sharpened");
            created=source_ && upscaled_ && sharpened_;
        }
        if(!created) { Reset(); return false; }
        // Heap: EASU's table (source SRV, upscaled UAV), then RCAS's (upscaled SRV, sharpened UAV).
        descriptorSize_=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        auto cpu=heap_->GetCPUDescriptorHandleForHeapStart();
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srv.Texture2D.MipLevels=1;
        D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
        uav.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
        srv.Format=unorm; device->CreateShaderResourceView(source_.Get(),&srv,cpu); cpu.ptr+=descriptorSize_;
        uav.Format=DXGI_FORMAT_R8G8B8A8_UNORM; device->CreateUnorderedAccessView(upscaled_.Get(),nullptr,&uav,cpu); cpu.ptr+=descriptorSize_;
        srv.Format=DXGI_FORMAT_R8G8B8A8_UNORM; device->CreateShaderResourceView(upscaled_.Get(),&srv,cpu); cpu.ptr+=descriptorSize_;
        uav.Format=unorm; device->CreateUnorderedAccessView(sharpened_.Get(),nullptr,&uav,cpu);
    } catch(...) { Reset(); return false; }
    inputWidth_=inputWidth; inputHeight_=inputHeight; outputWidth_=outputWidth; outputHeight_=outputHeight;
    AU1 con0[4],con1[4],con2[4],con3[4];
    FsrEasuCon(con0,con1,con2,con3,AF1(inputWidth),AF1(inputHeight),AF1(inputWidth),AF1(inputHeight),AF1(outputWidth),AF1(outputHeight));
    std::memcpy(easuConstants_.data(),con0,16); std::memcpy(easuConstants_.data()+4,con1,16);
    std::memcpy(easuConstants_.data()+8,con2,16); std::memcpy(easuConstants_.data()+12,con3,16);
    AU1 sharp[4];
    FsrRcasCon(sharp,sharpness<0.f ? 0.f : sharpness);
    std::memcpy(rcasConstants_.data(),sharp,16);
    return true;
}

void FsrUpscale::Reset() noexcept {
    root_.Reset(); easu_.Reset(); rcas_.Reset(); heap_.Reset(); source_.Reset(); upscaled_.Reset(); sharpened_.Reset();
    inputWidth_=inputHeight_=outputWidth_=outputHeight_=0;
}

void FsrUpscale::Record(ID3D12GraphicsCommandList* list,ID3D12Resource* back,ID3D12Resource* image) {
    if(!Ready() || !list || !back || !image) return;
    const auto input=Subresource(source_.Get()),from=Subresource(back);
    const D3D12_BOX inputBox{0,0,0,inputWidth_,inputHeight_,1},outputBox{0,0,0,outputWidth_,outputHeight_,1};
    list->CopyTextureRegion(&input,0,0,0,&from,&inputBox);
    const auto toRead=Transition(source_.Get(),D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1,&toRead);
    ID3D12DescriptorHeap* heaps[]={heap_.Get()};
    list->SetDescriptorHeaps(1,heaps);
    list->SetComputeRootSignature(root_.Get());
    auto table=heap_->GetGPUDescriptorHandleForHeapStart();
    const UINT groupsX=(outputWidth_+15)/16,groupsY=(outputHeight_+15)/16;
    list->SetPipelineState(easu_.Get());
    list->SetComputeRoot32BitConstants(0,UINT(easuConstants_.size()),easuConstants_.data(),0);
    list->SetComputeRootDescriptorTable(1,table);
    list->Dispatch(groupsX,groupsY,1);
    const auto upscaledRead=Transition(upscaled_.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(1,&upscaledRead);
    table.ptr+=2ull*descriptorSize_;
    list->SetPipelineState(rcas_.Get());
    list->SetComputeRoot32BitConstants(0,UINT(rcasConstants_.size()),rcasConstants_.data(),0);
    list->SetComputeRootDescriptorTable(1,table);
    list->Dispatch(groupsX,groupsY,1);
    const D3D12_RESOURCE_BARRIER done[]={Transition(sharpened_.Get(),D3D12_RESOURCE_STATE_UNORDERED_ACCESS,D3D12_RESOURCE_STATE_COPY_SOURCE),
                                         Transition(upscaled_.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                                         Transition(source_.Get(),D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,D3D12_RESOURCE_STATE_COPY_DEST)};
    list->ResourceBarrier(3,done);
    const auto target=Subresource(image),result=Subresource(sharpened_.Get());
    list->CopyTextureRegion(&target,0,0,0,&result,&outputBox);
    const auto rest=Transition(sharpened_.Get(),D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
    list->ResourceBarrier(1,&rest);
}
}
