#include "performance_display.h"
#include <array>
#include <cstdio>
#include <cstring>

namespace f12020vr {
namespace {
// GRID2VR's 5×7 glyphs for the strip's characters.
std::array<unsigned char,7> Glyph(char c) {
    switch(c) {
    case '0':return {14,17,19,21,25,17,14};case '1':return {4,12,4,4,4,4,14};
    case '2':return {14,17,1,2,4,8,31};case '3':return {30,1,1,14,1,1,30};
    case '4':return {2,6,10,18,31,2,2};case '5':return {31,16,16,30,1,1,30};
    case '6':return {14,16,16,30,17,17,14};case '7':return {31,1,2,4,8,8,8};
    case '8':return {14,17,17,14,17,17,14};case '9':return {14,17,17,15,1,1,14};
    case 'F':return {31,16,16,30,16,16,16};case 'P':return {30,17,17,30,16,16,16};
    case 'S':return {15,16,16,14,1,1,30};case 'G':return {14,17,16,23,17,17,14};
    case 'U':return {17,17,17,17,17,17,14};case 'N':return {17,25,25,21,19,19,17};
    case 'A':return {14,17,17,31,17,17,17};case 'C':return {14,17,16,16,16,17,14};
    case '/':return {1,2,2,4,8,8,16};case 'x':return {0,0,17,10,4,10,17};
    case '.':return {0,0,0,0,0,12,12};case '%':return {25,25,2,4,8,19,19};
    default:return {};
    }
}
}
std::vector<uint32_t> PerformanceStrip::Pixels(double fps,double displayHz,double gpu,double cpu,unsigned multiplier) {
    std::vector<uint32_t> pixels(Width*Height,Background);
    for(unsigned y=0;y<Height;++y) for(unsigned x=0;x<4;++x) pixels[y*Width+x]=Accent;
    char text[80],a[24],rate[24],b[24],c[24];
    if(!(fps>=0)) strcpy_s(a,"N/A"); else sprintf_s(a,"%.1f",fps);
    multiplier=multiplier>1 && multiplier<10 ? multiplier : 1;
    char times[8]{};
    if(multiplier>1) sprintf_s(times,"x%u",multiplier);
    if(displayHz>0 && displayHz<1000) sprintf_s(rate,"%s/%.0f",times,displayHz); else strcpy_s(rate,times);
    if(!(gpu>=0)) strcpy_s(b,"N/A"); else sprintf_s(b,"%.0f%%",gpu);
    if(!(cpu>=0)) strcpy_s(c,"N/A"); else sprintf_s(c,"%.0f%%",cpu);
    sprintf_s(text,"FPS %s%s  GPU %s  CPU %s",a,rate,b,c);
    const size_t fpsEnd=4+strlen(a)+strlen(rate);
    const bool dipping=fps>=0 && displayHz>0 && displayHz<1000 && fps*multiplier<.95*displayHz;
    unsigned left=16;
    for(size_t i=0;text[i] && left+20<Width;++i,left+=24) {
        const auto rows=Glyph(text[i]);
        const uint32_t color=dipping && i<fpsEnd ? Dipping : Text;
        for(unsigned y=0;y<7;++y) for(unsigned x=0;x<5;++x) if(rows[y]&(1u<<(4-x)))
            for(unsigned dy=0;dy<4;++dy) for(unsigned dx=0;dx<4;++dx) pixels[(18+y*4+dy)*Width+left+x*4+dx]=color;
    }
    return pixels;
}
ID3D11Texture2D* PerformanceStrip::Render(ID3D11Device* device,uint64_t now,double gpu,double displayHz,double cpu) noexcept {
    try {
        if(!device) return nullptr;
        if(!texture_) {
            D3D11_TEXTURE2D_DESC desc{}; desc.Width=Width; desc.Height=Height; desc.MipLevels=desc.ArraySize=1;
            desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1; desc.Usage=D3D11_USAGE_DEFAULT; desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            if(FAILED(device->CreateTexture2D(&desc,nullptr,&texture_))) return nullptr;
            drawn_=false;
        }
        if(drawn_ && now-updated_<1000) return texture_.Get();
        const auto pixels=Pixels(rate_.Fps(),displayHz,gpu,cpu);
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context; device->GetImmediateContext(&context);
        // The game may have predication set; the upload must not be skipped by it.
        Microsoft::WRL::ComPtr<ID3D11Predicate> predicate; BOOL predicateValue{};
        context->GetPredication(&predicate,&predicateValue); context->SetPredication(nullptr,FALSE);
        context->UpdateSubresource(texture_.Get(),0,nullptr,pixels.data(),Width*4,0);
        context->SetPredication(predicate.Get(),predicateValue);
        updated_=now; drawn_=true;
        return texture_.Get();
    } catch(...) { return nullptr; }
}
}
