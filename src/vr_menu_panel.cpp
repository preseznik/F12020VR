#include "vr_menu_panel.h"
#include <windows.h>
#include <algorithm>
#include <objidl.h>
namespace Gdiplus { using std::min; using std::max; } // gdiplus.h expects min/max; the build defines NOMINMAX.
#include <gdiplus.h>
#include <cstring>
#include <cwchar>
#include <string>

namespace f12020vr {
struct MenuPanelImage::Gdi {
    ULONG_PTR token{};
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
    ~Gdi() { bitmap.reset(); if(token) Gdiplus::GdiplusShutdown(token); }
};
namespace {
using namespace Gdiplus;
std::wstring Centimetres(int millimetres) {
    wchar_t text[32]{}; swprintf_s(text,L"%+.1f cm",millimetres/10.0); return text;
}
void Row(Graphics& g,const Font& label,const Font& value,const Brush& dim,const Brush& bright,float y,const wchar_t* name,const std::wstring& text) {
    g.DrawString(name,-1,&label,PointF(64,y),&dim);
    g.DrawString(text.c_str(),-1,&value,PointF(420,y),&bright);
}
void Hint(Graphics& g,const Font& font,const Brush& key,const Brush& text,float y,const wchar_t* keys,const wchar_t* what) {
    g.DrawString(keys,-1,&font,PointF(64,y),&key);
    g.DrawString(what,-1,&font,PointF(360,y),&text);
}
}

MenuPanelImage::MenuPanelImage()=default;
MenuPanelImage::~MenuPanelImage()=default;

const uint8_t* MenuPanelImage::Render(const vrmenu::Menu& menu,bool& changed) noexcept {
    changed=false;
    try {
        if(!gdi_) {
            auto gdi=std::make_unique<Gdi>();
            GdiplusStartupInput startup;
            if(GdiplusStartup(&gdi->token,&startup,nullptr)!=Ok) { gdi->token=0; return nullptr; }
            gdi->bitmap=std::make_unique<Bitmap>(INT(Width),INT(Height),PixelFormat32bppPARGB);
            gdi_=std::move(gdi);
            pixels_.assign(size_t(Width)*Height*4,0);
        }
        if(drawn_==menu.Version()) return pixels_.data();
        auto& bitmap=*gdi_->bitmap;
        {
            Graphics g(&bitmap);
            g.SetSmoothingMode(SmoothingModeAntiAlias);
            g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
            g.Clear(Color(0,0,0,0));
            // A dark rounded card.
            GraphicsPath card;
            const REAL r=36,w=REAL(Width)-8,h=REAL(Height)-8;
            card.AddArc(4.f,4.f,2*r,2*r,180,90); card.AddArc(4+w-2*r,4.f,2*r,2*r,270,90);
            card.AddArc(4+w-2*r,4+h-2*r,2*r,2*r,0,90); card.AddArc(4.f,4+h-2*r,2*r,2*r,90,90); card.CloseFigure();
            SolidBrush back(Color(225,18,20,24));
            g.FillPath(&back,&card);
            Pen edge(Color(255,90,96,108),3);
            g.DrawPath(&edge,&card);

            FontFamily family(L"Segoe UI");
            Font title(&family,46,FontStyleBold,UnitPixel),tab(&family,34,FontStyleBold,UnitPixel),label(&family,32,FontStyleRegular,UnitPixel),
                 value(&family,36,FontStyleBold,UnitPixel),hintFont(&family,27,FontStyleRegular,UnitPixel);
            SolidBrush bright(Color(255,240,242,245)),dim(Color(255,160,166,176)),accent(Color(255,225,6,0)),keys(Color(255,255,206,84));

            const bool seatPage=menu.CurrentPage()==vrmenu::PageKind::Seat;
            g.DrawString(L"F12020VR",-1,&title,PointF(56,40),&bright);
            // The two pages as tabs; the open one underlined.
            g.DrawString(L"SEAT",-1,&tab,PointF(64,128),seatPage ? &bright : &dim);
            g.DrawString(L"HUD",-1,&tab,PointF(220,128),seatPage ? &dim : &bright);
            g.FillRectangle(&accent,seatPage ? 64.f : 220.f,176.f,seatPage ? 110.f : 86.f,6.f);

            float y=230;
            if(seatPage) {
                const auto& seat=menu.CurrentSeat();
                Row(g,label,value,dim,bright,y,L"Up / down",Centimetres(seat.up)); y+=60;
                Row(g,label,value,dim,bright,y,L"Forward / back",Centimetres(seat.forward)); y+=60;
                Row(g,label,value,dim,bright,y,L"Right / left",Centimetres(seat.right)); y+=100;
                Hint(g,hintFont,keys,dim,y,L"\u2191 \u2193",L"up / down"); y+=46;
                Hint(g,hintFont,keys,dim,y,L"\u2190 \u2192",menu.SidewaysHeld() ? L"left / right" : L"back / forward"); y+=46;
                Hint(g,hintFont,keys,dim,y,L"Shift + \u2190 \u2192",L"left / right"); y+=46;
            } else {
                const auto& hud=menu.CurrentHud();
                wchar_t distance[32]{},size[32]{};
                swprintf_s(distance,L"%.2f m",double(hud.distance)); swprintf_s(size,L"%d %%",hud.size);
                Row(g,label,value,dim,bright,y,L"Distance",distance); y+=60;
                Row(g,label,value,dim,bright,y,L"Size",size); y+=60;
                Row(g,label,value,dim,bright,y,L"Right / left",Centimetres(hud.right*10)); y+=60;
                Row(g,label,value,dim,bright,y,L"Up / down",Centimetres(hud.up*10)); y+=60;
                Row(g,label,value,dim,bright,y,L"Follows the view",hud.follow ? L"yes" : L"no"); y+=100;
                Hint(g,hintFont,keys,dim,y,L"\u2191 \u2193 \u2190 \u2192",L"move"); y+=46;
                Hint(g,hintFont,keys,dim,y,L"Page Up / Down",L"closer / further"); y+=46;
                Hint(g,hintFont,keys,dim,y,L"\u2212 / +",L"smaller / larger"); y+=46;
                Hint(g,hintFont,keys,dim,y,L"F",L"follow the view"); y+=46;
            }
            Hint(g,hintFont,keys,dim,y,L"Backspace",L"reset this page"); y+=46;
            Hint(g,hintFont,keys,dim,y,L"H",seatPage ? L"HUD page" : L"seat page"); y+=46;
            Hint(g,hintFont,keys,dim,y,L"Tab / Enter",L"save and close"); y+=46;
            Hint(g,hintFont,keys,dim,y,L"Esc",L"close without saving");
        }
        BitmapData data{};
        Rect all(0,0,INT(Width),INT(Height));
        if(bitmap.LockBits(&all,ImageLockModeRead,PixelFormat32bppPARGB,&data)!=Ok) return nullptr;
        for(unsigned row=0;row<Height;++row)
            std::memcpy(pixels_.data()+size_t(row)*Width*4,static_cast<const uint8_t*>(data.Scan0)+ptrdiff_t(row)*data.Stride,size_t(Width)*4);
        bitmap.UnlockBits(&data);
        drawn_=menu.Version(); changed=true;
        return pixels_.data();
    } catch(...) { return nullptr; }
}
}
