#pragma once
#include "base.h"
#include <array>
namespace orbit {
inline R inset(R r,float n) { return {r.left+n,r.top+n,r.right-n,r.bottom-n}; }
// The grip and shell scale independently. Keep the cross square and align
// its centre with START / SELECT. GBA input order is right, left, up, down.
inline R directionKey(int i, R body, float sx, float sy) {
    const float unit = std::min(sx, sy);
    const float cx = body.left + 291 * sx, cy = body.top + 323 * sy;
    const float pitch = 86 * unit, half = 39 * unit;
    const float x = cx + (i == 4 ? pitch : i == 5 ? -pitch : 0);
    const float y = cy + (i == 7 ? pitch : i == 6 ? -pitch : 0);
    return {x - half, y - half, x + half, y + half};
}
inline void star(Canvas& g, float x,float y,float r,UINT color) {
    g.line({x-r,y},{x+r,y},color,r*.3f);
    g.line({x,y-r},{x,y+r},color,r*.3f);
    g.fill(box(x-r*.32f,y-r*.32f,r*.64f,r*.64f),color,r*.32f);
}
inline void sky(Canvas& g,R area,float,bool dark) {
    g.fill(area,dark?0x161932:0xeef3ff);
    const float u=std::min(width(area),height(area))*.01f;
    g.t->PushAxisAlignedClip(area,D2D1_ANTIALIAS_MODE_ALIASED);
    for(int i=0;i<46;i++)
        star(g,area.left+width(area)*((37*i)%101)/101,area.top+height(area)*((67*i)%103)/103,
             u*(.38f+i%4*.31f),i%3==0?0xffabd3:dark?0x7365b2:0xbab9f7);
    g.t->PopAxisAlignedClip();
}
inline Pic mascot() {
    auto res=FindResourceW(nullptr,L"orbit_png",RT_RCDATA);
    if(!res) return {};
    auto data=static_cast<const BYTE*>(LockResource(LoadResource(nullptr,res)));
    if(!data) return {};
    Bytes png(data,data+SizeofResource(nullptr,res));
    return decode({},&png,384);
}
inline void handheld(Canvas& g, R body, R lcd, const std::array<R,10>& keys, ComPtr<ID2D1Bitmap>& sticker,
                     unsigned pressed, int hot) {
    const float p=height(body)/100;
    constexpr UINT outline=0x302957, shine=0xfffcff;
    const bool dark=isDark();
    const float radius=11*p;
    g.fill(body,outline,radius);
    R face=inset(body,p);
    D2D1_GRADIENT_STOP stops[]={{0,D2D1::ColorF(dark?0x303e73:0xa8dcff)},
        {.55f,D2D1::ColorF(dark?0x464379:0xbfbfff)},{1,D2D1::ColorF(dark?0x69477d:0xffc4e1)}};
    ComPtr<ID2D1GradientStopCollection> colors;
    ComPtr<ID2D1LinearGradientBrush> paint;
    check(g.t->CreateGradientStopCollection(stops,3,&colors));
    check(g.t->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(
        {body.left,body.top},{body.right,body.bottom}),colors.Get(),&paint));
    g.t->FillRoundedRectangle(D2D1::RoundedRect(face,radius,radius),paint.Get());
    g.stroke(face,dark?0x9889dc:shine,radius,p*.4f);
    for(int i=1;i<36;++i)
        star(g,face.left+6*p+(width(face)-12*p)*((37*i)%101)/101,
             face.top+5*p+(height(face)-10*p)*((67*i)%103)/103,(1+i%3*.7f)*p,i%3==0?0xff91bd:shine);
    for(int i=0;i<3;i++)
        g.line({body.left+4*p,body.bottom-(10+i*3)*p},{body.right-4*p,body.top+(40-i*3)*p},
               i==1?0xffadd5:0xece5ff,p*(i==1?1.4f:.4f));
    g.fill(inset(lcd,-5*p),outline,4*p);
    g.stroke(inset(lcd,-4*p),0xb5b4ff,3*p,p*.5f);
    const float logoTop=lcd.bottom+5*p;
    if(face.bottom-logoTop>5*p)
        g.text(L"SODA   ADVANCE",box(lcd.left,logoTop,width(lcd),face.bottom-logoTop),
               dark?shine:outline,3.7f*p,true,true);
    static const auto art=mascot();
    const float side=std::min(30*p,(body.right-lcd.right)*.63f);
    if(art) g.bitmap(*art,sticker,box((body.right+lcd.right-side)*.5f,body.bottom-43*p,side,side));
    g.fill(box(lcd.right+8*p,body.top+9*p,3*p,3*p),0x64ffc0,1.5f*p);
    constexpr const wchar_t* names[] = {L"A", L"B", L"SELECT", L"START", L"", L"", L"", L"", L"R", L"L"};
    for (int i = 0; i < 10; i++) {
        R r = keys[i];
        const bool held = (pressed & (1u << i)) != 0, hover = hot == 100 + i;
        float step = std::min(p, height(r) / 10);
        const bool direction = i >= 4 && i <= 7;
        if (held && !direction)
            r.top += step;
        auto color = i < 2 ? 0xff91bd : i < 4 ? 0x302957 : i < 8 ? 0x574598 : 0xfaf4ff;
        if (hover || held)
            color = i >= 2 && i < 8 ? 0x816ae0 : 0x7de4ff;
        float radius = i < 2 ? height(r)*.5f : step*2;
        g.fill(r,outline,radius);
        R key = inset(r, direction && held ? step * 1.3f : step);
        if (!direction && !held)
            key.bottom -= step;
        g.fill(key,color,radius);
        const float cx = (key.left + key.right) / 2, cy = (key.top + key.bottom) / 2;
        if (direction) {
            float t = std::min(width(key), height(key)) / 9;
            for (int j = 0; j < 3; j++) {
                float a = (i % 2 == 0 ? 1.f : -1.f) * (1 - j) * t, b = (j + .5f) * t;
                g.fill(i < 6 ? box(cx + a - t * .5f, cy - b, t, b * 2)
                             : box(cx - b, cy - a - t * .5f, b * 2, t),
                       shine);
            }
        } else {
            g.text(names[i], key, i == 2 || i == 3 ? shine : outline,
                   std::min(height(key) * .69f, width(key) / (i == 2 || i == 3 ? 4.2f : 1.6f)), true, true);
        }
    }
    const float sx = (lcd.right + body.right) * .5f, sy = body.bottom - 10 * p;
    for (int n = -2; n <= 2; n++)
        g.fill(box(sx + n * 3 * p, sy - n * p, 1.1f * p, 4 * p), outline);
}
} // namespace orbit
