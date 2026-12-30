#pragma once
#include "wrist_menu.hpp"

namespace host {
// Attached to the existing menu quad. The dashboard reuses one OpenXR
// texture. No fonts, texture updates or file access during play.
struct WristPanel {
    Swap tex;
    XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    bool disabled=false,badge=true;
    static constexpr int W=1080,H=830,BW=440,BH=80;
    static bool hit(POINT p,RECT r,ui::Signal state={}){
        if(state.embedded){
            if(state.paused)return p.x>=.318*r.right&&p.x<=.680*r.right&&p.y>=.647*r.bottom&&p.y<=.693*r.bottom;
            return p.x>=.065*r.right&&p.x<=.419*r.right&&p.y>=.709*r.bottom&&p.y<=.769*r.bottom;
        }
        return p.x>=.757*r.right&&p.x<=.978*r.right&&p.y>=.88*r.bottom&&p.y<=.958*r.bottom;
    }
    struct Art {
        HDC dc=CreateCompatibleDC(nullptr);
        HBITMAP image{};
        HGDIOBJ original{};
        uint32_t* pixels=nullptr;
        static constexpr auto white=0xe6fcf3u,green=0x6fffadu,muted=0xafd6c9u,base=0x061614u;
        Art(){
            BITMAPINFO b{};
            auto& h=b.bmiHeader;h.biSize=sizeof(h);h.biWidth=W;h.biHeight=-H;
            h.biPlanes=1;h.biBitCount=32;
            void* p=nullptr;
            image=CreateDIBSection(dc,&b,DIB_RGB_COLORS,&p,nullptr,0);
            if(!dc||!p)return;
            pixels=static_cast<uint32_t*>(p);original=SelectObject(dc,image);
            SetBkMode(dc,TRANSPARENT);
        }
        ~Art(){
            if(original)SelectObject(dc,original);
            if(image)DeleteObject(image);
            if(dc)DeleteDC(dc);
        }
        static COLORREF rgb(unsigned c){return RGB(c>>16,c>>8,c);}
        void rect(int x,int y,int w,int h,unsigned color){
            RECT r{x,y,x+w,y+h};auto b=CreateSolidBrush(rgb(color));FillRect(dc,&r,b);DeleteObject(b);
        }
        void label(const std::wstring& s,int x,int y,int w,int height,int size,int weight,unsigned color,UINT align=DT_LEFT){
            auto font=CreateFontW(-size,0,0,0,weight,0,0,0,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,
                CLIP_DEFAULT_PRECIS,ANTIALIASED_QUALITY,DEFAULT_PITCH,L"Segoe UI");
            if(!font)return;
            auto old=SelectObject(dc,font);SetTextColor(dc,rgb(color));
            RECT r{x,y,x+w,y+height};
            DrawTextW(dc,s.c_str(),-1,&r,DT_SINGLELINE|DT_NOPREFIX|DT_VCENTER|align);
            SelectObject(dc,old);DeleteObject(font);
        }
        void paint(const WristMenu& m,const Calibration& cal,unsigned policy){
            rect(0,0,W,H,base);
            if(!m.open){
                rect(0,0,BW,BH,green);rect(4,4,BW-8,BH-8,base);
                rect(18,14,54,52,green);label(L"Y",18,14,54,52,36,800,base,DT_CENTER);
                label(L"НАСТРОЙКИ VR",92,0,334,BH,36,700,white,DT_CENTER);
            }else{
                rect(0,0,W,5,green);
                label(L"НАСТРОЙКИ VR",48,24,740,67,48,700,white);
                label(L"OCP   /   RCVR",780,34,250,49,26,650,green,DT_RIGHT);
                rect(48,108,W-96,2,0x23614a);
                if(m.measure>=0){
                    bool n=m.measure==0;
                    label(n?L"Положение кистей":L"Размах рук",50,156,W-100,77,46,600,green,DT_CENTER);
                    label(n?L"Вытяните руки вперёд на уровне груди":L"Вытяните руки в стороны на уровне плеч",40,271,W-80,62,38,500,white,DT_CENTER);
                    label(n?L"Ладони друг к другу, большие пальцы вверх":L"Смотрите прямо, держите руки ровно",40,342,W-80,60,37,500,white,DT_CENTER);
                    for(int i=0;i<10;++i)rect(80+i*93,476,83,22,i<m.bars?green:0x245044);
                    label(m.bars?L"Сохраняйте положение":L"Удерживайте позу около секунды",40,525,W-80,54,34,500,muted,DT_CENTER);
                    label(L"B    Отменить замер",45,739,W-90,56,30,650,green);
                }else{
                    const wchar_t* names[]={L"Положение кистей",L"Размах рук",L"Наклон кистей",L"Поворот ладоней",L"Перезарядка",L"Освещение",L"Центр обзора",L"Сброс калибровки"};
                    std::wstring reach=L"Замерить";
                    if(m.fit.left>0)reach=L"Л "+std::to_wstring(int(std::round(m.fit.left)))+L"    П "+std::to_wstring(int(std::round(m.fit.right)))+L" см";
                    std::wstring values[]={L"Калибровать",reach,std::to_wstring(int(cal.pitchDeg))+L"°",std::to_wstring(int(cal.rollDeg))+L"°",
                        m.simple?L"По кнопке B":L"Вручную",policy==2?L"Облегчённое":L"С Lumen",L"Установить",m.confirm?L"Подтвердить":L"По умолчанию"};
                    for(int i=0;i<WristMenu::Rows;++i){
                        int top=130+66*i;bool on=i==m.row;
                        if(on){rect(35,top,W-70,62,0x114332);rect(35,top,7,62,green);}
                        label(names[i],62,top,567,60,34,on?650:450,on?green:white);
                        label(values[i],631,top,381,60,33,600,on?green:muted,DT_RIGHT);
                    }
                    const auto hint=m.row==WristMenu::Reload?L"A    Сменить режим перезарядки":
                        L"Стик    ↑ ↓   выбор          ← →   значение";
                    label(m.note.empty()?hint:m.note,55,669,W-110,46,29,500,muted);
                    rect(48,734,W-96,2,0x23614a);
                    label(L"A    Выбрать",55,748,444,55,31,650,green);
                    label(L"B    Назад",604,748,420,55,31,650,green,DT_RIGHT);
                }
            }
            GdiFlush();
        }
    };
    void draw(XR& x,WristMenu& m,const Calibration& cal,unsigned policy){
        if(!m.dirty&&tex.chain&&badge==!m.open)return;
        if(!tex.chain)tex.make(x,W,H,false);
        Art art;if(!art.pixels)fail("VR settings image");
        art.paint(m,cal,policy);
        const bool rgba=x.format==DXGI_FORMAT_R8G8B8A8_UNORM||x.format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        for(int i=0;i<W*H;++i){
            auto& v=art.pixels[i];
            if(rgba)v=((v&255)<<16)|(v&65280)|((v>>16)&255);
            v|=0xff000000;
        }
        tex.draw([&](Surface&,ID3D11Texture2D* dst){x.gfx.context->UpdateSubresource(dst,0,nullptr,art.pixels,W*4,0);});
        badge=!m.open;m.dirty=false;
    }
    const XrCompositionLayerBaseHeader* layer(XR& x,WristMenu& m,Calibration& cal,unsigned policy,const Theater& screen){
        if(disabled||!m.shown)return nullptr;
        try{draw(x,m,cal,policy);}catch(...){
            disabled=true;m.leave();report("VR SETTINGS layer unavailable");return nullptr;
        }
        quad=screen.quad;quad.subImage=tex.layer();
        if(badge){
            quad.subImage.imageRect.extent={BW,BH};
            const auto size=screen.quad.size;
            quad.size.width=.22f*size.width;quad.size.height=quad.size.width*BH/BW;
            auto pose=toUE({{quad.pose.position.x,quad.pose.position.y,quad.pose.position.z},
                {quad.pose.orientation.x,quad.pose.orientation.y,quad.pose.orientation.z,quad.pose.orientation.w}});
            pose.p=pose.p+rotate(pose.q,{0.,36.8*size.width,-41.9*size.height});
            quad.pose=xrPose(toXR(pose));
        }else quad.size={2.75f,2.75f*H/W};
        return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
    }
};
}
