#include "frame_reprojection.h"
#include "d3d12_copy.h"
#include "reproject_clear_cs.h"
#include "reproject_splat_cs.h"
#include "reproject_fill_cs.h"
#include "reproject_resolve_cs.h"
#include <cmath>
#include <cstring>

namespace f12020vr {
namespace {
using Microsoft::WRL::ComPtr;
// frame_reprojection.hlsl's cbuffer: eight row-major matrices, five float4, two uint4.
struct Constants {
    float matrices[8][16];
    float fovB[4],fovA[4],fovG[4],planesB[4],planesA[4];
    uint32_t size[4],flags[4];
};
constexpr UINT ConstantStride=(sizeof(Constants)+255)&~255u;
constexpr UINT TableDescriptors=7; // t0-t3, u0-u2

D3D12_RESOURCE_BARRIER Transition(ID3D12Resource* resource,D3D12_RESOURCE_STATES before,D3D12_RESOURCE_STATES after) noexcept {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource=resource; barrier.Transition.Subresource=D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore=before; barrier.Transition.StateAfter=after;
    return barrier;
}
D3D12_RESOURCE_BARRIER Unordered() noexcept {
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type=D3D12_RESOURCE_BARRIER_TYPE_UAV; // every UAV access before against every one after
    return barrier;
}
ComPtr<ID3D12Resource> Texture(ID3D12Device* device,DXGI_FORMAT format,UINT width,UINT height,const wchar_t* name) {
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=width; desc.Height=height; desc.DepthOrArraySize=1; desc.MipLevels=1;
    desc.Format=format; desc.SampleDesc.Count=1; desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    ComPtr<ID3D12Resource> texture;
    if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,nullptr,IID_PPV_ARGS(&texture)))) return nullptr;
    texture->SetName(name);
    return texture;
}
bool TypedStore(ID3D12Device* device,DXGI_FORMAT format) noexcept {
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support{format,{},{}};
    return SUCCEEDED(device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT,&support,sizeof(support))) &&
           (support.Support2&D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE);
}
// The view that reads a depth copy's depth plane as floats.
DXGI_FORMAT DepthView(DXGI_FORMAT storage) noexcept {
    switch(storage) {
    case DXGI_FORMAT_R32G8X24_TYPELESS: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
    case DXGI_FORMAT_R24G8_TYPELESS: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
    case DXGI_FORMAT_R32_TYPELESS: return DXGI_FORMAT_R32_FLOAT;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}
void Tangents(float* out,const XrFovf& fov) {
    out[0]=std::tan(fov.angleLeft); out[1]=std::tan(fov.angleRight); out[2]=std::tan(fov.angleUp); out[3]=std::tan(fov.angleDown);
}
}

bool FrameReprojection::Initialize(ID3D12Device* device,DXGI_FORMAT colorFormat,UINT width,UINT height) {
    Reset();
    const unsigned family=FormatFamily(colorFormat);
    if(!device || !family || !width || !height || width>D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION || height>D3D12_REQ_TEXTURE2D_U_OR_V_DIMENSION) return false;
    const DXGI_FORMAT typeless=family==1 ? DXGI_FORMAT_R8G8B8A8_TYPELESS : DXGI_FORMAT_B8G8R8A8_TYPELESS;
    unorm_=family==1 ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
    if(!TypedStore(device,unorm_)) return false;
    try {
        bool created=SUCCEEDED(device->CreateRootSignature(0,g_reprojectClear,sizeof(g_reprojectClear),IID_PPV_ARGS(&root_)));
        D3D12_COMPUTE_PIPELINE_STATE_DESC pipeline{};
        pipeline.pRootSignature=root_.Get();
        const auto pso=[&](const BYTE* code,size_t size,ComPtr<ID3D12PipelineState>& state) {
            pipeline.CS={code,size};
            return created && SUCCEEDED(device->CreateComputePipelineState(&pipeline,IID_PPV_ARGS(&state)));
        };
        created=pso(g_reprojectClear,sizeof(g_reprojectClear),clear_) && pso(g_reprojectSplat,sizeof(g_reprojectSplat),splat_) &&
                pso(g_reprojectFill,sizeof(g_reprojectFill),fill_) && pso(g_reprojectResolve,sizeof(g_reprojectResolve),resolve_);
        D3D12_DESCRIPTOR_HEAP_DESC heap{};
        heap.Type=D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; heap.NumDescriptors=Tables*TableDescriptors; heap.Flags=D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        created=created && SUCCEEDED(device->CreateDescriptorHeap(&heap,IID_PPV_ARGS(&heap_)));
        if(created) {
            keys_=Texture(device,DXGI_FORMAT_R32_UINT,width,height,L"F12020VR reprojection keys");
            filled_=Texture(device,DXGI_FORMAT_R32_UINT,width,height,L"F12020VR reprojection filled");
            output_[0]=Texture(device,typeless,width,height,L"F12020VR generated left eye");
            output_[1]=Texture(device,typeless,width,height,L"F12020VR generated right eye");
            D3D12_HEAP_PROPERTIES upload{}; upload.Type=D3D12_HEAP_TYPE_UPLOAD;
            D3D12_RESOURCE_DESC buffer{};
            buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=UINT64(ConstantStride)*Tables; buffer.Height=1; buffer.DepthOrArraySize=1;
            buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            created=keys_ && filled_ && output_[0] && output_[1] &&
                    SUCCEEDED(device->CreateCommittedResource(&upload,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&constants_)));
            const D3D12_RANGE none{0,0};
            void* data{};
            created=created && SUCCEEDED(constants_->Map(0,&none,&data));
            mapped_=static_cast<uint8_t*>(data);
        }
        if(!created) { Reset(); return false; }
    } catch(...) { Reset(); return false; }
    device_=device; width_=width; height_=height;
    descriptorSize_=device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    return true;
}

void FrameReprojection::Reset() noexcept {
    if(constants_ && mapped_) constants_->Unmap(0,nullptr);
    mapped_=nullptr;
    device_.Reset(); root_.Reset(); clear_.Reset(); splat_.Reset(); fill_.Reset(); resolve_.Reset(); heap_.Reset();
    keys_.Reset(); filled_.Reset(); constants_.Reset(); output_[0].Reset(); output_[1].Reset();
    width_=height_=descriptorSize_=0; next_=0; unorm_=DXGI_FORMAT_UNKNOWN;
}

bool FrameReprojection::Record(ID3D12GraphicsCommandList* list,unsigned eye,const Eye& b,const Eye& a,const XrFovf& g,const Motion& motion) {
    if(!Ready() || !list || eye>1 || !b.color || !b.depth) return false;
    const auto colorDesc=b.color->GetDesc(),depthDesc=b.depth->GetDesc();
    const DXGI_FORMAT depthView=DepthView(depthDesc.Format);
    if(colorDesc.Width!=width_ || colorDesc.Height!=height_ || depthView==DXGI_FORMAT_UNKNOWN) return false;
    const bool haveA=a.color && a.depth && a.color!=b.color && DepthView(a.depth->GetDesc().Format)==depthView &&
                     a.color->GetDesc().Width==width_ && a.color->GetDesc().Height==height_;
    const Eye& older=haveA ? a : b;

    // This recording's constants and descriptor table: the oldest of the ring.
    const unsigned table=next_++%Tables;
    Constants c{};
    const std::array<const std::array<Matrix,2>*,4> sets{&motion.bToG,&motion.bToA,&motion.gToB,&motion.gToA};
    for(unsigned set=0;set<4;++set) for(unsigned i=0;i<2;++i) std::memcpy(c.matrices[set*2+i],(*sets[set])[i].data(),sizeof(c.matrices[0]));
    Tangents(c.fovB,b.fov); Tangents(c.fovA,older.fov); Tangents(c.fovG,g);
    c.planesB[0]=b.nearPlane; c.planesB[1]=b.farPlane; c.planesA[0]=older.nearPlane; c.planesA[1]=older.farPlane;
    c.size[0]=width_; c.size[1]=height_;
    c.size[2]=b.depthWidth && b.depthWidth<depthDesc.Width ? b.depthWidth : UINT(depthDesc.Width);
    c.size[3]=b.depthHeight && b.depthHeight<depthDesc.Height ? b.depthHeight : depthDesc.Height;
    c.flags[0]=haveA ? 1u : 0u;
    std::memcpy(mapped_+size_t(table)*ConstantStride,&c,sizeof(c));

    auto cpu=heap_->GetCPUDescriptorHandleForHeapStart();
    cpu.ptr+=SIZE_T(table)*TableDescriptors*descriptorSize_;
    auto gpu=heap_->GetGPUDescriptorHandleForHeapStart();
    gpu.ptr+=UINT64(table)*TableDescriptors*descriptorSize_;
    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.ViewDimension=D3D12_SRV_DIMENSION_TEXTURE2D; srv.Shader4ComponentMapping=D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; srv.Texture2D.MipLevels=1;
    auto at=cpu;
    srv.Format=unorm_; device_->CreateShaderResourceView(b.color,&srv,at); at.ptr+=descriptorSize_;
    srv.Format=depthView; device_->CreateShaderResourceView(b.depth,&srv,at); at.ptr+=descriptorSize_;
    srv.Format=unorm_; device_->CreateShaderResourceView(older.color,&srv,at); at.ptr+=descriptorSize_;
    srv.Format=depthView; device_->CreateShaderResourceView(older.depth,&srv,at); at.ptr+=descriptorSize_;
    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
    uav.ViewDimension=D3D12_UAV_DIMENSION_TEXTURE2D;
    uav.Format=DXGI_FORMAT_R32_UINT; device_->CreateUnorderedAccessView(keys_.Get(),nullptr,&uav,at); at.ptr+=descriptorSize_;
    device_->CreateUnorderedAccessView(filled_.Get(),nullptr,&uav,at); at.ptr+=descriptorSize_;
    uav.Format=unorm_; device_->CreateUnorderedAccessView(output_[eye].Get(),nullptr,&uav,at);

    D3D12_RESOURCE_BARRIER toRead[2]; UINT reads{};
    toRead[reads++]=Transition(b.color,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    if(haveA) toRead[reads++]=Transition(a.color,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
    list->ResourceBarrier(reads,toRead);
    const auto between=Unordered();
    list->ResourceBarrier(1,&between); // the last recording's use of the shared targets
    ID3D12DescriptorHeap* heaps[]={heap_.Get()};
    list->SetDescriptorHeaps(1,heaps);
    list->SetComputeRootSignature(root_.Get());
    list->SetComputeRootConstantBufferView(0,constants_->GetGPUVirtualAddress()+UINT64(table)*ConstantStride);
    list->SetComputeRootDescriptorTable(1,gpu);
    const UINT groupsX=(width_+7)/8,groupsY=(height_+7)/8;
    for(auto* pass:{clear_.Get(),splat_.Get(),fill_.Get(),resolve_.Get()}) {
        list->SetPipelineState(pass);
        list->Dispatch(groupsX,groupsY,1);
        list->ResourceBarrier(1,&between);
    }
    for(UINT i=0;i<reads;++i) std::swap(toRead[i].Transition.StateBefore,toRead[i].Transition.StateAfter);
    list->ResourceBarrier(reads,toRead);
    return true;
}
}
