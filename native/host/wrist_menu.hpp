#pragma once
#include "menu_logic.hpp"
#include "theater.hpp"
#include <cwchar>
namespace host {
// Raw controller geometry, in centimetres. Mirrors 0.0.49 calibration.lua.
// Neither the scaled model nor corrected wrist poses are sample inputs.
struct ArmFit {
    double left=0,right=0;
    static bool measure(const Frame& f,ArmFit& out){
        if(!f.head.valid||!f.left.valid||!f.right.valid||f.vertical)return false;
        const auto l=f.left.pose.p-f.head.pose.p,r=f.right.pose.p-f.head.pose.p,d=r-l;
        const double span=std::sqrt(d.x*d.x+d.y*d.y);
        if(!(span>=130&&span<=220&&std::abs(d.z)<=16))return false;
        const auto m=(l+r)*.5;
        const double x=d.x/span,y=d.y/span,t=detail::radians(f.rawYawDeg);
        if(y*std::cos(t)-x*std::sin(t)<.94)return false;
        const double width=std::clamp(.23*span,32.,42.),a=.5*(span-width);
        const double zl=l.z+width*.53,zr=r.z+width*.53;
        const double b=m.x*x+m.y*y,z=m.x*y-m.y*x+6;
        if(std::abs(b)>5.5||std::abs(z)>18||std::max(std::abs(zl),std::abs(zr))>14)return false;
        const double L=std::sqrt((a-b)*(a-b)+z*z+zl*zl)-4;
        const double R=std::sqrt((a+b)*(a+b)+z*z+zr*zr)-4;
        if(!(L>=45&&R>=45&&L<=85&&R<=85))return false;
        out={L,R};return true;
    }
};
struct Preferences {
    std::wstring dir;
    // The test hosts use an empty or isolated directory. No access to
    // player preferences from WARP or unattended gesture tests.
    void local(){
        wchar_t buf[4096];
        auto n=GetEnvironmentVariableW(L"LOCALAPPDATA",buf,4096);
        if(n&&n<4096){dir=std::wstring(buf)+L"\\RCVR\\";CreateDirectoryW(dir.c_str(),nullptr);}
    }
    std::string read(const wchar_t* name)const{
        if(dir.empty())return {};
        HANDLE h=CreateFileW((dir+name).c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(h==INVALID_HANDLE_VALUE)return {};
        char buf[64];DWORD n=0;BY_HANDLE_FILE_INFORMATION info{};
        bool ok=GetFileInformationByHandle(h,&info)&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)&&
            !info.nFileSizeHigh&&info.nFileSizeLow<sizeof(buf)&&ReadFile(h,buf,sizeof(buf),&n,nullptr)&&n==info.nFileSizeLow;
        CloseHandle(h);return ok?std::string(buf,n):std::string();
    }
    bool write(const wchar_t* name,const std::string& data)const{
        if(dir.empty())return true;
        auto path=dir+name, tmp=path+L"."+std::to_wstring(GetCurrentProcessId())+L".tmp";
        HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(h==INVALID_HANDLE_VALUE)return false;
        DWORD n=0;
        bool ok=WriteFile(h,data.data(),DWORD(data.size()),&n,nullptr)&&n==data.size();
        CloseHandle(h);
        if(ok&&MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING))return true;
        DeleteFileW(tmp.c_str());return false;
    }
};
struct WristMenu {
    Preferences prefs;
    ArmFit fit{};
    bool open=false,shown=false,dirty=true,simple=false,center=false,confirm=false;
    enum Row { Neutral,Span,Pitch,Roll,Reload,Lighting,Recenter,Reset,Rows };
    int row=0,measure=-1,bars=0,count=0;
    unsigned ready=0;
    XrTime sampleAt=0,attempt=0,last=0;
    double sumL=0,sumR=0;
    Vec3 a{},b{};
    std::wstring note;
    unsigned message() const{
        if(note.empty())return 0;
        if(note==L"Калибровка применена")return 1;
        if(note==L"Режим сохранён")return 2;
        if(note==L"Применится в игре до выхода из VR")return 3;
        if(note==L"Центр установлен")return 4;
        if(confirm)return 5;
        if(note==L"Отменено")return 6;
        if(note==L"Замер отменён. Повторите в удобной позе")return 7;
        return 8;
    }
    void load(Calibration& cal){
        int l=0,r=0,roll=0;
        auto src=prefs.read(L"native-arms.txt");
        char extra=0;
        if(std::sscanf(src.c_str(),"RC1 %d %d %d%c",&l,&r,&roll,&extra)==3&&
            ((l==0&&r==0)||(l>=450&&l<=850&&r>=450&&r<=850))&&roll>=-60&&roll<=60){
            fit={l*.1,r*.1};cal.rollDeg=roll;
        }
    }
    void save(const Calibration& cal,bool pitch){
        auto hand=std::string("RC1 ")+std::to_string(int(std::round(fit.left*10)))+" "+
            std::to_string(int(std::round(fit.right*10)))+" "+std::to_string(int(cal.rollDeg));
        bool ok=prefs.write(L"native-arms.txt",hand);
        if(pitch)ok=prefs.write(L"wrist-pitch.txt",std::to_string(int(cal.pitchDeg)))&&ok;
        note=ok?L"Калибровка применена":L"Только до выхода из VR";
        std::printf("VR FIT pitch=%.0f roll=%.0f reach=%.1f/%.1f saved=%d\n",cal.pitchDeg,cal.rollDeg,fit.left,fit.right,int(ok));
    }
    void restart(){sampleAt=0;count=0;sumL=sumR=0;if(bars){bars=0;dirty=true;}}
    void cancel(){restart();measure=-1;confirm=false;dirty=true;attempt=0;}
    void leave(){cancel();open=shown=center=false;ready=0;last=0;note.clear();}
    void sample(const XR::Input& in,XrTime time,Calibration& cal){
        if(time-attempt>15000000000LL){cancel();note=L"Замер отменён. Повторите в удобной позе";return;}
        const auto& f=in.frame;
        Calibration candidate;
        ArmFit lengths;
        bool ok=in.armsActive&&f.head.valid&&f.left.valid&&f.right.valid;
        if(ok&&measure==Neutral){
            ok=rcvr::neutral({toXR(f.head.pose),true},in.raw[0],in.raw[1],candidate)&&
                candidate.pitchDeg>=-62.5&&candidate.pitchDeg<=-17.5&&std::abs(candidate.rollDeg)<=60;
        }else if(ok)ok=ArmFit::measure(f,lengths);
        if(!ok){restart();return;}
        auto u=f.left.pose.p-f.head.pose.p,v=f.right.pose.p-f.head.pose.p;
        const double x=measure==Neutral?candidate.pitchDeg:lengths.left;
        const double y=measure==Neutral?candidate.rollDeg:lengths.right;
        if(count&&(length(u-a)>3.5||length(v-b)>3.5||std::abs(x-sumL/count)>4||std::abs(y-sumR/count)>4))restart();
        if(!count){sampleAt=time;a=u;b=v;}
        ++count;sumL+=x;sumR+=y;
        int progress=int(std::min<XrTime>(10,(time-sampleAt)/75000000));
        if(bars!=progress){bars=progress;dirty=true;}
        if(bars<10||count<18)return;
        if(measure==Neutral){
            cal.pitchDeg=std::clamp(5.*std::round(sumL/count/5.),-60.,-20.);
            cal.rollDeg=std::round(sumR/count);
        }else fit={sumL/count,sumR/count};
        save(cal,measure==Neutral);cancel();
    }
    // Called only for a focused, flat, non-dialogue game menu.
    bool step(const XR::Input& in,XrTime time,bool hover,Calibration& cal,unsigned& policy,Anchor& anchor){
        if(!shown||time<=last||time-last>180000000){leave();shown=true;}
        last=time;
        const unsigned down=in.uiFace&in.uiActive;
        const unsigned edge=ready&down;
        ready=in.uiActive&~down;
        if(!open){
            if(!(edge&8)&&!(hover&&(edge&1)))return false;
            open=true;dirty=true;row=0;center=false;
            simple=prefs.read(L"native-reload.txt")=="simple";
            report("VR SETTINGS open");
            return true;
        }
        if((edge&(2|8))||in.menu){
            if(measure>=0||confirm){cancel();note=L"Отменено";return true;}
            leave();report("VR SETTINGS close");return true;
        }
        if(measure>=0){sample(in,time,cal);return true;}
        unsigned dir=0;
        for(int i=0;i<2;++i)if(in.stickLive[i]&&!dir)
            dir=ui::direction(in.sticks[i],0);
        if(!dir){
            bool idle=false;
            for(int i=0;i<2;++i)if(in.stickLive[i]){
                if(std::abs(in.sticks[i].x)>.32f||std::abs(in.sticks[i].y)>.32f){idle=false;break;}
                idle=true;
            }
            if(idle)center=true;
        }
        if(!center)dir=0;
        if(dir)center=false;
        if(dir==VK_DOWN||dir==VK_UP){
            row=(row+(dir==VK_DOWN?1:Rows-1))%Rows;
            confirm=false;dirty=true;note.clear();return true;
        }
        const bool tap=(edge&1)!=0;
        if(!dir&&!tap)return true;
        dirty=true;note.clear();
        const int sign=dir==VK_LEFT?-1:1;
        switch(row){
            case Neutral:case Span:
                if(tap){measure=row;attempt=time;restart();}break;
            case Pitch:cal.pitchDeg=std::clamp(cal.pitchDeg+sign*5,-60.,-20.);save(cal,true);break;
            case Roll:cal.rollDeg=std::clamp(cal.rollDeg+sign*2,-60.,60.);save(cal,false);break;
            case Reload:
                // This writes a cross-game preference. Only an A edge on
                // this row may change it, never stick drift or navigation.
                if(!tap)break;
                if(prefs.write(L"native-reload.txt",simple?"manual":"simple")){
                    simple=!simple;note=L"Режим сохранён";
                    report(simple?"VR SETTINGS reload simple":"VR SETTINGS reload manual");
                }else note=L"Не удалось сохранить режим";
                break;
            case Lighting:
                if(policy==1||policy==2){
                    policy=policy==2?1:2;note=L"Применится в игре до выхода из VR";
                }else note=L"Недоступно в этом режиме";
                break;
            case Recenter:
                if(tap&&in.frame.head.valid){
                    anchor.center={in.frame.head.pose.p,detail::spin({0,0,1},detail::radians(in.frame.yawDeg))};
                    anchor.valid=true;note=L"Центр установлен";
                }
                break;
            case Reset:
                if(tap){
                    if(!confirm){confirm=true;note=L"Ещё раз A для сброса калибровки";}
                    else{cal={};fit={};save(cal,true);confirm=false;}
                }
                break;
        }
        return true;
    }
};
}
