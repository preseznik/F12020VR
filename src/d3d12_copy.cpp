#include "d3d12_copy.h"
#include <cstring>
#include <utility>

namespace f12020vr {
namespace {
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
}

unsigned FormatFamily(DXGI_FORMAT format) noexcept {
    switch(format) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return 1;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS: case DXGI_FORMAT_B8G8R8A8_UNORM: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return 2;
    default: return 0;
    }
}

DXGI_FORMAT DepthStorage(DXGI_FORMAT format) noexcept {
    switch(format) {
    case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32G8X24_TYPELESS;
    case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24G8_TYPELESS;
    case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_TYPELESS;
    default: return DXGI_FORMAT_UNKNOWN;
    }
}

bool CopyCompatible(DXGI_FORMAT a,DXGI_FORMAT b) noexcept {
    if(a==b) return true;
    if(FormatFamily(a)) return FormatFamily(a)==FormatFamily(b);
    const auto group=[](DXGI_FORMAT format) {
        switch(format) {
        case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return 1;
        case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return 2;
        case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: case DXGI_FORMAT_R32_FLOAT: return 3;
        case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM: case DXGI_FORMAT_R16_UNORM: return 4;
        default: return 0;
        }
    };
    return group(a) && group(a)==group(b);
}

bool D3D12HudTarget::Create(ID3D12Device* device,UINT textureWidth,UINT textureHeight) {
    *this={};
    if(!device || !textureWidth || !textureHeight) return false;
    D3D12_HEAP_PROPERTIES heapType{}; heapType.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=textureWidth; desc.Height=textureHeight; desc.DepthOrArraySize=1; desc.MipLevels=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1; desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    D3D12_CLEAR_VALUE transparent{}; transparent.Format=desc.Format;
    D3D12_DESCRIPTOR_HEAP_DESC views{}; views.Type=D3D12_DESCRIPTOR_HEAP_TYPE_RTV; views.NumDescriptors=1;
    if(FAILED(device->CreateCommittedResource(&heapType,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_RENDER_TARGET,&transparent,IID_PPV_ARGS(&texture))) ||
       FAILED(device->CreateDescriptorHeap(&views,IID_PPV_ARGS(&heap)))) { *this={}; return false; }
    view=heap->GetCPUDescriptorHandleForHeapStart();
    device->CreateRenderTargetView(texture.Get(),nullptr,view);
    width=textureWidth; height=textureHeight;
    return true;
}

Microsoft::WRL::ComPtr<ID3D12Resource> CreateMirror(ID3D12Device* device,const D3D12_RESOURCE_DESC& back) {
    Microsoft::WRL::ComPtr<ID3D12Resource> mirror;
    if(!device || back.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || !FormatFamily(back.Format)) return mirror;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D; desc.Width=back.Width; desc.Height=back.Height; desc.DepthOrArraySize=1; desc.MipLevels=1;
    desc.Format=back.Format; desc.SampleDesc.Count=1;
    if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&mirror)))) mirror.Reset();
    return mirror;
}

bool D3D12Readback::Prepare(ID3D12Device* device,ID3D12Resource* image,UINT copyWidth,UINT copyHeight) {
    if(buffer && width==copyWidth && height==copyHeight) return true;
    *this={};
    const auto desc=image->GetDesc();
    if(!copyWidth || !copyHeight || copyWidth>desc.Width || copyHeight>desc.Height || !FormatFamily(desc.Format)) return false;
    UINT rows{}; UINT64 rowSize{},total{};
    device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&rowSize,&total);
    if(!total || total==~0ull) return false;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC resource{};
    resource.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; resource.Width=total; resource.Height=1; resource.DepthOrArraySize=1; resource.MipLevels=1;
    resource.SampleDesc.Count=1; resource.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&resource,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer)))) {
        *this={}; return false;
    }
    size=total; width=copyWidth; height=copyHeight; rgba=FormatFamily(desc.Format)==1;
    return true;
}

bool D3D12Readback::PrepareWhole(ID3D12Device* device,ID3D12Resource* texture) {
    const auto desc=texture->GetDesc();
    if(buffer && width==desc.Width && height==desc.Height) return true;
    *this={};
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width>16384 || !desc.Height) return false;
    UINT rows{}; UINT64 rowSize{},total{};
    device->GetCopyableFootprints(&desc,0,1,0,&footprint,&rows,&rowSize,&total);
    if(!total || total==~0ull) return false;
    D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC resource{};
    resource.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; resource.Width=total; resource.Height=1; resource.DepthOrArraySize=1; resource.MipLevels=1;
    resource.SampleDesc.Count=1; resource.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&resource,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&buffer)))) {
        *this={}; return false;
    }
    size=total; width=UINT(desc.Width); height=desc.Height; rgba=FormatFamily(desc.Format)==1;
    return true;
}

const uint8_t* D3D12Readback::Map() {
    void* data{};
    const D3D12_RANGE read{0,SIZE_T(size)};
    if(!buffer || FAILED(buffer->Map(0,&read,&data))) return nullptr;
    return static_cast<const uint8_t*>(data);
}
void D3D12Readback::Unmap() noexcept {
    const D3D12_RANGE none{0,0};
    if(buffer) buffer->Unmap(0,&none);
}

bool D3D12QueueCopy::Initialize(ID3D12Device* device,ID3D12CommandQueue* queue) {
    Reset();
    if(!device || !queue || queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT) return false;
    bool created=SUCCEEDED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence_)));
    event_=created ? CreateEventW(nullptr,FALSE,FALSE,nullptr) : nullptr;
    created=created && event_;
    for(auto& allocator:allocators_)
        created=created && SUCCEEDED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&allocator)));
    created=created && SUCCEEDED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,allocators_[0].Get(),nullptr,IID_PPV_ARGS(&list_))) &&
            SUCCEEDED(list_->Close());
    if(!created) { Reset(); return false; }
    queue_=queue;
    return true;
}

bool D3D12QueueCopy::Copy(ID3D12Resource* back,ID3D12Resource* image,UINT width,UINT height,D3D12Readback* readback,
                          ID3D12Resource* mirror,MirrorCopy mirrorCopy,D3D12ImageFilter* filter) {
    if(!queue_ || !back || !image || !width || !height || (mirrorCopy!=MirrorCopy::None && !mirror)) return false;
    if(filter && (filter->InputWidth()!=width || filter->InputHeight()!=height)) return false;
    const UINT imageWidth=filter ? filter->OutputWidth() : width,imageHeight=filter ? filter->OutputHeight() : height;
    if(readback && (!readback->buffer || readback->width!=imageWidth || readback->height!=imageHeight)) return false;
    slot_=(slot_+1)%Slots;
    if(!Wait(pending_[slot_])) return false;
    auto* allocator=allocators_[slot_].Get();
    if(FAILED(allocator->Reset()) || FAILED(list_->Reset(allocator,nullptr))) return false;
    const D3D12_RESOURCE_BARRIER before[]={Transition(back,D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE),
                                           Transition(image,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST)};
    list_->ResourceBarrier(2,before);
    const auto target=Subresource(image),source=Subresource(back);
    const D3D12_BOX box{0,0,0,width,height,1},imageBox{0,0,0,imageWidth,imageHeight,1};
    if(filter) filter->Record(list_.Get(),back,image);
    else list_->CopyTextureRegion(&target,0,0,0,&source,&box);
    auto imageState=D3D12_RESOURCE_STATE_COPY_DEST;
    if(readback) {
        const auto toSource=Transition(image,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);
        list_->ResourceBarrier(1,&toSource);
        imageState=D3D12_RESOURCE_STATE_COPY_SOURCE;
        D3D12_TEXTURE_COPY_LOCATION destination{};
        destination.pResource=readback->buffer.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        destination.PlacedFootprint=readback->footprint;
        list_->CopyTextureRegion(&destination,0,0,0,&target,&imageBox);
    }
    if(mirrorCopy==MirrorCopy::Save) {
        const auto toCopy=Transition(mirror,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST);
        list_->ResourceBarrier(1,&toCopy);
        const auto saved=Subresource(mirror);
        list_->CopyTextureRegion(&saved,0,0,0,&source,&box);
        const auto rest=Transition(mirror,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COMMON);
        list_->ResourceBarrier(1,&rest);
    } else if(mirrorCopy==MirrorCopy::Restore) {
        const D3D12_RESOURCE_BARRIER toCopy[]={Transition(back,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COPY_DEST),
                                               Transition(mirror,D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_SOURCE)};
        list_->ResourceBarrier(2,toCopy);
        const auto saved=Subresource(mirror);
        list_->CopyTextureRegion(&source,0,0,0,&saved,&box);
        const D3D12_RESOURCE_BARRIER rest[]={Transition(back,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE),
                                             Transition(mirror,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_COMMON)};
        list_->ResourceBarrier(2,rest);
    }
    const D3D12_RESOURCE_BARRIER after[]={Transition(back,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_PRESENT),
                                          Transition(image,imageState,D3D12_RESOURCE_STATE_RENDER_TARGET)};
    list_->ResourceBarrier(2,after);
    if(FAILED(list_->Close())) return false;
    ID3D12CommandList* lists[]={list_.Get()};
    queue_->ExecuteCommandLists(1,lists);
    if(FAILED(queue_->Signal(fence_.Get(),signaled_+1))) return false;
    pending_[slot_]=++signaled_;
    return true;
}

bool D3D12QueueCopy::Begin() {
    if(!queue_) return false;
    slot_=(slot_+1)%Slots;
    if(!Wait(pending_[slot_])) return false;
    auto* allocator=allocators_[slot_].Get();
    return SUCCEEDED(allocator->Reset()) && SUCCEEDED(list_->Reset(allocator,nullptr));
}

bool D3D12QueueCopy::Submit() {
    if(FAILED(list_->Close())) return false;
    ID3D12CommandList* lists[]={list_.Get()};
    queue_->ExecuteCommandLists(1,lists);
    if(FAILED(queue_->Signal(fence_.Get(),signaled_+1))) return false;
    pending_[slot_]=++signaled_;
    return true;
}

bool D3D12QueueCopy::DepthPlane(ID3D12Resource* target,D3D12_RESOURCE_STATES targetState,ID3D12Resource* source,D3D12_RESOURCE_STATES sourceState) {
    if(!target || !source || target==source) return false;
    const auto to=target->GetDesc(),from=source->GetDesc();
    if(to.Width!=from.Width || to.Height!=from.Height || !CopyCompatible(to.Format,from.Format)) return false;
    if(!Begin()) return false;
    D3D12_RESOURCE_BARRIER barriers[2]; UINT count{};
    if(targetState!=D3D12_RESOURCE_STATE_COPY_DEST) barriers[count++]=Transition(target,targetState,D3D12_RESOURCE_STATE_COPY_DEST);
    if(sourceState!=D3D12_RESOURCE_STATE_COPY_SOURCE) {
        barriers[count]=Transition(source,sourceState,D3D12_RESOURCE_STATE_COPY_SOURCE); barriers[count].Transition.Subresource=0; ++count;
    }
    if(count) list_->ResourceBarrier(count,barriers);
    D3D12_TEXTURE_COPY_LOCATION destination{},origin{};
    destination.pResource=target; destination.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; destination.SubresourceIndex=0;
    origin.pResource=source; origin.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; origin.SubresourceIndex=0;
    list_->CopyTextureRegion(&destination,0,0,0,&origin,nullptr);
    for(UINT i=0;i<count;++i) std::swap(barriers[i].Transition.StateBefore,barriers[i].Transition.StateAfter);
    if(count) list_->ResourceBarrier(count,barriers);
    return Submit();
}

bool D3D12QueueCopy::ReadSubresource(ID3D12Resource* source,D3D12_RESOURCE_STATES sourceState,D3D12Readback& readback) {
    if(!source || !readback.buffer) return false;
    const auto desc=source->GetDesc();
    if(desc.Width!=readback.width || desc.Height!=readback.height) return false;
    if(!Begin()) return false;
    // Subresource 0 only: a depth-stencil texture's depth plane.
    D3D12_RESOURCE_BARRIER barrier=Transition(source,sourceState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    barrier.Transition.Subresource=0;
    if(sourceState!=D3D12_RESOURCE_STATE_COPY_SOURCE) list_->ResourceBarrier(1,&barrier);
    D3D12_TEXTURE_COPY_LOCATION from{},to{};
    from.pResource=source; from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; from.SubresourceIndex=0;
    to.pResource=readback.buffer.Get(); to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint=readback.footprint;
    list_->CopyTextureRegion(&to,0,0,0,&from,nullptr);
    std::swap(barrier.Transition.StateBefore,barrier.Transition.StateAfter);
    if(sourceState!=D3D12_RESOURCE_STATE_COPY_SOURCE) list_->ResourceBarrier(1,&barrier);
    return Submit();
}

bool D3D12QueueCopy::Whole(ID3D12Resource* target,D3D12_RESOURCE_STATES targetState,ID3D12Resource* source,D3D12_RESOURCE_STATES sourceState) {
    if(!target || !source || target==source) return false;
    const auto to=target->GetDesc(),from=source->GetDesc();
    if(to.Dimension!=from.Dimension || to.Width!=from.Width || to.Height!=from.Height || to.DepthOrArraySize!=from.DepthOrArraySize || to.MipLevels!=from.MipLevels ||
       !CopyCompatible(to.Format,from.Format) || to.SampleDesc.Count!=from.SampleDesc.Count) return false;
    if(!Begin()) return false;
    // A state that already allows the copy needs no barrier (and a barrier to the same state is an error).
    D3D12_RESOURCE_BARRIER barriers[2]; UINT count{};
    if(targetState!=D3D12_RESOURCE_STATE_COPY_DEST) barriers[count++]=Transition(target,targetState,D3D12_RESOURCE_STATE_COPY_DEST);
    if(sourceState!=D3D12_RESOURCE_STATE_COPY_SOURCE) barriers[count++]=Transition(source,sourceState,D3D12_RESOURCE_STATE_COPY_SOURCE);
    if(count) list_->ResourceBarrier(count,barriers);
    list_->CopyResource(target,source);
    for(UINT i=0;i<count;++i) std::swap(barriers[i].Transition.StateBefore,barriers[i].Transition.StateAfter);
    if(count) list_->ResourceBarrier(count,barriers);
    return Submit();
}

bool D3D12QueueCopy::Hud(ID3D12Resource* hud,D3D12_CPU_DESCRIPTOR_HANDLE hudView,ID3D12Resource* image,UINT width,UINT height,D3D12Readback* readback) {
    if(!hud || !hudView.ptr || (image && (!width || !height))) return false;
    if(readback && (!image || !readback->buffer || readback->width!=width || readback->height!=height)) return false;
    if(!Begin()) return false;
    if(image) {
        const D3D12_RESOURCE_BARRIER before[]={Transition(hud,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_SOURCE),
                                               Transition(image,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST)};
        list_->ResourceBarrier(2,before);
        const auto target=Subresource(image),source=Subresource(hud);
        const D3D12_BOX box{0,0,0,width,height,1};
        list_->CopyTextureRegion(&target,0,0,0,&source,&box);
        auto imageState=D3D12_RESOURCE_STATE_COPY_DEST;
        if(readback) {
            const auto toSource=Transition(image,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_COPY_SOURCE);
            list_->ResourceBarrier(1,&toSource);
            imageState=D3D12_RESOURCE_STATE_COPY_SOURCE;
            D3D12_TEXTURE_COPY_LOCATION destination{};
            destination.pResource=readback->buffer.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            destination.PlacedFootprint=readback->footprint;
            list_->CopyTextureRegion(&destination,0,0,0,&target,&box);
        }
        // The coverage probe: five texels of the HUD target (R8G8B8A8, still a copy source) into this slot's readback.
        bool probed=false;
        const auto hudDesc=hud->GetDesc();
        if(hudDesc.Format==DXGI_FORMAT_R8G8B8A8_UNORM && width>=64 && height>=64) {
            if(!probe_) {
                Microsoft::WRL::ComPtr<ID3D12Device> device;
                D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_READBACK;
                D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=UINT64(Slots)*ProbePoints*D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
                buffer.Height=1; buffer.DepthOrArraySize=1; buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
                if(SUCCEEDED(queue_->GetDevice(IID_PPV_ARGS(&device))))
                    device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&probe_));
            }
            if(probe_) {
                const UINT xs[ProbePoints]={width*3/100,width*97/100,width*3/100,width*97/100,width/2};
                const UINT ys[ProbePoints]={height*3/100,height*3/100,height*97/100,height*97/100,height/2};
                for(unsigned i=0;i<ProbePoints;++i) {
                    D3D12_TEXTURE_COPY_LOCATION destination{};
                    destination.pResource=probe_.Get(); destination.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
                    destination.PlacedFootprint.Offset=(UINT64(slot_)*ProbePoints+i)*D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT;
                    destination.PlacedFootprint.Footprint={DXGI_FORMAT_R8G8B8A8_UNORM,1,1,1,D3D12_TEXTURE_DATA_PITCH_ALIGNMENT};
                    const D3D12_BOX texel{xs[i],ys[i],0,xs[i]+1,ys[i]+1,1};
                    list_->CopyTextureRegion(&destination,0,0,0,&source,&texel);
                }
                probed=true;
            }
        }
        const D3D12_RESOURCE_BARRIER after[]={Transition(hud,D3D12_RESOURCE_STATE_COPY_SOURCE,D3D12_RESOURCE_STATE_RENDER_TARGET),
                                              Transition(image,imageState,D3D12_RESOURCE_STATE_RENDER_TARGET)};
        list_->ResourceBarrier(2,after);
        const FLOAT clear[4]{};
        list_->ClearRenderTargetView(hudView,clear,0,nullptr);
        if(!Submit()) return false;
        probeFence_[slot_]=probed ? signaled_ : 0;
        return true;
    }
    probeFence_[slot_]=0;
    const FLOAT clear[4]{};
    list_->ClearRenderTargetView(hudView,clear,0,nullptr);
    return Submit();
}

bool D3D12QueueCopy::TakeCoverage(unsigned& opaque) noexcept {
    try {
        if(!probe_ || !fence_) return false;
        const auto completed=fence_->GetCompletedValue();
        unsigned newest=Slots;
        for(unsigned i=0;i<Slots;++i)
            if(probeFence_[i] && probeFence_[i]<=completed && probeFence_[i]>probeTaken_ && (newest==Slots || probeFence_[i]>probeFence_[newest])) newest=i;
        if(newest==Slots) return false;
        const D3D12_RANGE range{SIZE_T(newest)*ProbePoints*D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT,SIZE_T(newest+1)*ProbePoints*D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT};
        void* mapped{};
        if(FAILED(probe_->Map(0,&range,&mapped)) || !mapped) return false;
        opaque=0;
        for(unsigned i=0;i<ProbePoints;++i) opaque+=static_cast<const uint8_t*>(mapped)[range.Begin+SIZE_T(i)*D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT+3]>=160 ? 1u : 0u;
        const D3D12_RANGE written{};
        probe_->Unmap(0,&written);
        probeTaken_=probeFence_[newest];
        return true;
    } catch(...) { return false; }
}

bool D3D12QueueCopy::Panel(ID3D12Resource* image,const uint8_t* pixels,UINT width,UINT height,PanelSlot slot) {
    if(!queue_ || !image || !width || !height || slot>=PanelSlots) return false;
    auto& panel=panels_[slot];
    const auto desc=image->GetDesc();
    if(desc.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D || desc.Width<width || desc.Height<height || !FormatFamily(desc.Format)) return false;
    if(!panel.upload || panel.width!=width || panel.height!=height || panel.format!=desc.Format) {
        if(panel.upload && !Wait(panel.pending)) return false;
        panel.upload.Reset(); panel.mapped=nullptr; panel.filled=false;
        Microsoft::WRL::ComPtr<ID3D12Device> device;
        if(FAILED(queue_->GetDevice(IID_PPV_ARGS(&device)))) return false;
        auto region=desc; region.Width=width; region.Height=height; region.MipLevels=1; region.DepthOrArraySize=1;
        UINT64 total{};
        device->GetCopyableFootprints(&region,0,1,0,&panel.footprint,nullptr,nullptr,&total);
        D3D12_HEAP_PROPERTIES upload{}; upload.Type=D3D12_HEAP_TYPE_UPLOAD;
        D3D12_RESOURCE_DESC buffer{}; buffer.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER; buffer.Width=total; buffer.Height=1;
        buffer.DepthOrArraySize=1; buffer.MipLevels=1; buffer.SampleDesc.Count=1; buffer.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        void* mapped{};
        if(FAILED(device->CreateCommittedResource(&upload,D3D12_HEAP_FLAG_NONE,&buffer,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&panel.upload))) ||
           FAILED(panel.upload->Map(0,nullptr,&mapped)) || !mapped) { panel.upload.Reset(); return false; }
        panel.mapped=static_cast<uint8_t*>(mapped); panel.width=width; panel.height=height; panel.format=desc.Format;
    }
    if(pixels) {
        // The last copy reads the buffer until it completes.
        if(!Wait(panel.pending)) return false;
        const bool rgba=FormatFamily(panel.format)==1;
        for(UINT row=0;row<height;++row) {
            auto* target=panel.mapped+panel.footprint.Offset+UINT64(row)*panel.footprint.Footprint.RowPitch;
            const auto* source=pixels+size_t(row)*width*4;
            if(!rgba) { std::memcpy(target,source,size_t(width)*4); continue; }
            for(UINT x=0;x<width;++x) { target[x*4]=source[x*4+2]; target[x*4+1]=source[x*4+1]; target[x*4+2]=source[x*4]; target[x*4+3]=source[x*4+3]; }
        }
        panel.filled=true;
    }
    if(!panel.filled || !Begin()) return false;
    const auto toCopy=Transition(image,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_COPY_DEST);
    list_->ResourceBarrier(1,&toCopy);
    const auto target=Subresource(image);
    D3D12_TEXTURE_COPY_LOCATION source{};
    source.pResource=panel.upload.Get(); source.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; source.PlacedFootprint=panel.footprint;
    const D3D12_BOX box{0,0,0,width,height,1};
    list_->CopyTextureRegion(&target,0,0,0,&source,&box);
    const auto back=Transition(image,D3D12_RESOURCE_STATE_COPY_DEST,D3D12_RESOURCE_STATE_RENDER_TARGET);
    list_->ResourceBarrier(1,&back);
    if(!Submit()) return false;
    panel.pending=signaled_;
    return true;
}

bool D3D12QueueCopy::WaitIdle() noexcept { return !fence_ || Wait(signaled_); }

void D3D12QueueCopy::Reset() noexcept {
    if(fence_ && !Wait(signaled_)) {
        list_.Detach();
        for(auto& allocator:allocators_) allocator.Detach();
        for(auto& panel:panels_) panel.upload.Detach(); // a copy may still read it
    }
    panels_={};
    list_.Reset();
    for(auto& allocator:allocators_) allocator.Reset();
    fence_.Reset(); queue_.Reset();
    if(event_) CloseHandle(event_);
    event_={}; pending_={}; signaled_=0; slot_=0;
}

bool D3D12QueueCopy::Wait(uint64_t value) noexcept {
    if(!value || fence_->GetCompletedValue()>=value) return true;
    if(FAILED(fence_->SetEventOnCompletion(value,event_))) return false;
    LARGE_INTEGER start{},end{},frequency{};
    QueryPerformanceCounter(&start);
    const bool done=WaitForSingleObject(event_,FenceTimeout)==WAIT_OBJECT_0 || fence_->GetCompletedValue()>=value;
    QueryPerformanceCounter(&end); QueryPerformanceFrequency(&frequency);
    if(frequency.QuadPart) waitedMs_+=1000.0*double(end.QuadPart-start.QuadPart)/double(frequency.QuadPart);
    return done;
}
}
