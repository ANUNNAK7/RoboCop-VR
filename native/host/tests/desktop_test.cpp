// Development tool. With --packet, only write synthetic protocol fixtures.
// To inspect a live game, require a matching existing window and installed
// adapter. Never start Steam, load saves, send input or alter player state.
#include "../preview.hpp"
#include "../marker.hpp"
#include "../avatar_link.hpp"

namespace {
using namespace host;
// Deliberately separate from --preview. This opt-in diagnostic replays
// virtual wrist movement, never controller or keyboard input to the game.
wire::Packet handSample(AvatarLink& link, XrTime ns, double t, uint32_t token, uint32_t seq, uint32_t now){
    auto rig=desktopRig(ns);
    for(int i=0;i<2;++i){
        const double side=i?1:-1;
        const double wave=std::sin(t*2+side);
        rig.grips[i]={46+wave*5,side*(21+6*std::cos(t*1.8)),-22+10*wave,
            wave*10,-side*10,side*std::sin(t*2.7)*70,true};
    }
    auto p=wire::pack(rig,token,seq,now,768,768,0);
    for(int i=0;i<4;++i)p.buttons[i]=float(.5+.5*std::sin(3*t+i*1.7));
    if(!link.path.empty())link.poll(p);
    GestureZones zones;
    link.write(p,rig,zones);
    return p;
}
int run(int argc,wchar_t** argv){
    SetProcessDPIAware();
    if(argc==4&&!wcscmp(argv[1],L"--ik")){
        auto* fp=_wfopen(argv[2],L"rb");
        if(!fp)fail("Cannot open bind");
        wire::Skeleton b;
        size_t bytes=fread(&b,1,sizeof b,fp);
        fclose(fp);
        if(bytes!=sizeof b)fail("Missing bind data");
        AvatarLink link;
        auto r=desktopRig(1234567800000LL);
        r.grips[0]={40,-20,-22,0,0,0,true};
        r.grips[1]={44,21,-24,0,0,0,true};
        auto p=wire::pack(r,87,256,1234567,768,768,0);
        auto invalid=b;invalid.token+=1;
        if(link.accept(invalid,p))fail("Accepted foreign bind");
        invalid=b;invalid.tail+=1;
        if(link.accept(invalid,p))fail("Accepted partial bind");
        invalid=b;invalid.eyeHeight=0;
        if(link.accept(invalid,p))fail("Accepted invalid height");
        if(!link.accept(b,p)||link.accept(b,p))fail("Invalid or repeated bind");
        GestureZones zones;
        if(!link.write(p,r,zones))fail("No IK");
        auto* out=_wfopen(argv[3],L"wb");
        if(!out)fail("Cannot open IK fixture");
        size_t written=fwrite(&p,sizeof p,1,out);
        fclose(out);
        if(written!=1)fail("Cannot write IK fixture");
        for(unsigned n=0;n<360;++n){
            auto sample=handSample(link,1234567800000LL+(n+1)*13888889LL,n/72.0,87,257+n,1234567);
            if(sample.valid!=31||sample.ik.seq!=sample.seq||sample.ik.tail!=sample.seq||
               sample.ik.generation!=b.generation)fail("Virtual controller replay");
            for(float button:sample.buttons)if(!(button>=0&&button<=1))fail("Button range");
        }
        report("PASS Lua skeleton -> host IK");
        return 0;
    }
    if(argc==3&&!wcscmp(argv[1],L"--packet")){
        auto r=desktopRig(1234567800000LL);
        auto p=wire::pack(r,87,254,1234567,768,768,wire::desktop);
        if(!r.valid||p.flags!=3||p.valid!=7||std::abs(p.fov-90)>.01)fail("monitor rig");
        auto* out=_wfopen(argv[2],L"wb");
        if(!out)fail("Cannot open fixture");
        auto n=fwrite(&p,sizeof p,1,out);
        fclose(out);
        if(n!=1)fail("Cannot save fixture");
        report("PASS RCV2 protocol fixture");
        return 0;
    }
    if(argc!=5||!gameFile(argv[2],argv[3]))fail("Expected --camera / --pair / --viewport / --avatar, rc|ub, game exe, seconds");
    int seconds=_wtoi(argv[4]);
    if(seconds<1||seconds>180)fail("Duration must be between 1 and 180 seconds");
    std::wstring mode=argv[1],exe=argv[3];
    GameWindow game;game.file=exe;game.find();
    if(!game.hwnd)fail("No matching running game window");
    if(mode==L"--camera"||mode==L"--pair"){
        preview(nullptr,exe,mode==L"--camera"?wire::poseDebug:wire::exportPair|16u,seconds);
        return 0;
    }
    const bool body=mode==L"--avatar";
    if(!body&&mode!=L"--viewport")fail("Unknown mode");
    AvatarLink link;
    if(body)link.path=modDirectory(exe)+L"\\QA\\bind.rcvr";
    Graphics g;
    hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,g.device.put(),nullptr,g.context.put()),"hardware D3D11");
    Capture cap;
    if(!cap.start(game.hwnd,g.device.p))fail(cap.error());
    Channel writer;writer.open(exe);
    ImageQueue images;
    auto start=Clock::now();
    unsigned valid=0,frames=0,poses=0;
    int prev=-1;
    while(game.live()&&Clock::now()-start<std::chrono::seconds(seconds)){
        auto now=Clock::now();
        auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
        auto p=body?handSample(link,ns,std::chrono::duration<double>(now-start).count(),
                              writer.token,++writer.seq,Channel::seconds())
                   :wire::pack(desktopRig(ns),writer.token,++writer.seq,Channel::seconds(),768,768,wire::desktop);
        if(p.ik.seq==p.seq)++poses;
        if(!writer.send(p))fail("Channel write");
        int code=-1;
        if(images.newest(g,code)){
            ++frames;
            if(code>=0&&code!=prev&&((p.seq-unsigned(code))&255)<16){
                ++valid;prev=code;
            }
        }
        if(auto* tex=cap.poll())images.push(g,tex);
        else if(*cap.error())fail(cap.error());
        Sleep(14);
    }
    std::printf("Viewport %ux%u frames=%u distinct markers=%u\n",images.width,images.height,frames,valid);
    std::fflush(stdout);
    writer.clear();
    g.context->Flush();
    cap.stop();
    if(body){
        std::printf("Bind generation=%u IK packets sent=%u, check UE4SS.log for AVATAR pose applied\n",link.generation,poses);
        if(poses<5)return 4;
    }
    return valid>=5?0:3;
}
}
int wmain(int argc,wchar_t** argv){
    try{return run(argc,argv);}
    catch(const std::exception& e){std::printf("ERROR %s\n",e.what());return 1;}
}
