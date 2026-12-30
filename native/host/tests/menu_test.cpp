// Standalone. No window messages sent and no game, runtime or headset needed.
#include "../menu.hpp"
#include <cstdlib>

namespace {
using namespace host;
using ui::Mode;
#define EXPECT(c) do{if(!(c)){std::fprintf(stderr,"FAIL menu line %d\n",__LINE__);std::exit(1);}}while(false)
void navigation(){
    ui::Navigation nav;
    XR::Input i;
    i.uiActive=15;i.menuActive=true;
    i.stickLive[0]=i.stickLive[1]=true;
    auto step=[&](Mode mode,int ms){
        i.face=i.uiFace;i.sticksActive=true;
        return nav.next(mode,i,ms*1000000LL);
    };
    i.uiFace=1;i.sticks[0]={0,-1};
    EXPECT(!step(Mode::menu,0));
    EXPECT(!step(Mode::menu,100));
    i.uiFace=0;i.sticks[0]={};
    EXPECT(!step(Mode::menu,110));
    i.sticks[0]={0,-.8f};
    EXPECT(step(Mode::menu,120)==VK_DOWN);
    i.sticks[0]={0,-.4f};
    EXPECT(!step(Mode::menu,509));
    EXPECT(step(Mode::menu,510)==VK_DOWN);
    EXPECT(!step(Mode::menu,644));
    EXPECT(step(Mode::menu,645)==VK_DOWN);
    i.sticks[0]={.75f,-.71f};
    EXPECT(!step(Mode::menu,655));
    i.sticks[0]={.76f,-.25f};
    EXPECT(step(Mode::menu,665)==VK_RIGHT);
    i.sticks[0]={};i.sticks[1]={-1,0};
    EXPECT(step(Mode::menu,675)==VK_LEFT);
    i.uiFace=1;
    EXPECT(step(Mode::menu,685)==VK_RETURN);
    EXPECT(!step(Mode::menu,695));
    i.uiActive=0;
    EXPECT(!step(Mode::menu,705));
    i.uiActive=15;
    EXPECT(!step(Mode::menu,715));
    EXPECT(!step(Mode::game,725));
    EXPECT(!i.face&&i.sticksActive&&i.sticks[1].x==0);
    i.uiFace=0;i.sticks[1]={};
    EXPECT(!step(Mode::game,735)&&i.sticksActive);
    i.uiFace=3;
    EXPECT(!step(Mode::game,745)&&i.face==3);
    i.menu=true;
    EXPECT(!step(Mode::game,755));
    i.menu=false;
    EXPECT(step(Mode::game,760)==VK_ESCAPE);
    EXPECT(!step(Mode::menu,765));
    i.menu=false;i.uiFace=0;
    EXPECT(!step(Mode::menu,775));
    i.uiFace=2;
    EXPECT(step(Mode::menu,785)==VK_ESCAPE);
    EXPECT(!step(Mode::dialogue,795));
    i.uiFace=0;
    EXPECT(!step(Mode::dialogue,805));
    i.uiFace=1;
    EXPECT(!step(Mode::dialogue,815));
    i.uiFace=0;
    i.sticks[0]={0,1};
    EXPECT(step(Mode::dialogue,825)==VK_RETURN);
    i.sticks[0]={};
    EXPECT(!step(Mode::dialogue,835));
    i.sticks[0]={0,1};
    EXPECT(step(Mode::dialogue,845)==VK_UP);
    EXPECT(!step(Mode::none,855));
    EXPECT(!step(Mode::menu,865));
    EXPECT(!step(Mode::game,870));
    i.menu=true;
    EXPECT(!step(Mode::game,875));
    EXPECT(!step(Mode::game,1374));
    EXPECT(step(Mode::game,1375)=='M');
    EXPECT(!step(Mode::game,1380));
    i.menu=false;
    EXPECT(!step(Mode::game,1385));
    i.menu=true;
    EXPECT(!step(Mode::game,1390));
    i.menuActive=false;
    i.menu=false;
    EXPECT(!step(Mode::game,1400));
    i.menuActive=true;
    EXPECT(!step(Mode::game,1410));
}
void inventory(){
    auto signal=ui::parse("8 MONO TABS\n",8);
    EXPECT(signal.tabs&&signal.mode==Mode::menu&&!signal.permitsSettings()&&!signal.film());
    EXPECT(!ui::parse("8 MONO TABS 2\n",8).tabs&&!ui::parse("7 MONO TABS\n",8).tabs);
    ui::Navigation nav;
    XR::Input i{};
    i.uiActive=15;i.stickLive[0]=i.stickLive[1]=true;
    i.armsActive=true;
    auto next=[&](uint32_t seq,int ms,float trigger,float grip,unsigned face=0){
        i.uiFace=face;i.trigger[1]=trigger;i.squeeze[1]=grip;
        const auto key=nav.next(Mode::tabs,i,ms*1000000LL);
        nav.pages.update(i,ms*1000000LL,seq);
        EXPECT(i.tabs);
        return key;
    };
    EXPECT(!next(1,0,1,1,1)&&!i.tabDirection);
    EXPECT(!next(2,12,1,1)&&!i.tabDirection);
    EXPECT(!next(3,25,.1f,1)&&!i.tabDirection);
    EXPECT(!next(4,38,.85f,1)&&i.tabDirection==1&&i.tabSeq==4);
    EXPECT(!next(5,55,.8f,1)&&i.tabDirection==1&&i.tabSeq==4);
    EXPECT(!next(17,220,.8f,1)&&!i.tabDirection);
    EXPECT(!next(18,230,0,0)&&!i.tabDirection);
    EXPECT(!next(19,246,0,1)&&i.tabDirection==-1&&i.tabSeq==19);
    EXPECT(next(20,260,0,1,2)==VK_ESCAPE&&!i.tabDirection);
    EXPECT(!next(21,275,0,1)&&!i.tabDirection);
    i.sticks[1]={1,0};
    EXPECT(!next(22,290,0,0));
    i.sticks[0]={0,-1};
    EXPECT(next(23,300,0,0)==VK_DOWN);
    i.sticks[0]={};
    EXPECT(next(24,315,0,0,1)==VK_RETURN);
    EXPECT(!next(25,325,0,0));
    EXPECT(!next(26,340,1,1)&&!i.tabDirection);
    i.armsActive=false;
    EXPECT(!next(27,355,0,0)&&!i.tabDirection);
    i.rightOnly=true;
    EXPECT(!next(28,370,0,1)&&!i.tabDirection);
    EXPECT(!next(29,380,0,0)&&!i.tabDirection);
    EXPECT(!next(30,395,0,1)&&i.tabDirection==-1);
    EXPECT(!nav.next(Mode::game,i,410000000));
    EXPECT(!next(32,425,0,1)&&!i.tabDirection);
    ui::PageCarry carry;
    i.tabDirection=1;i.trigger[1]=.9f;
    carry.apply(i);
    EXPECT(i.trigger[1]==0&&i.squeeze[1]==1);
    i.tabs=false;i.tabDirection=0;i.rightOnly=false;
    carry.apply(i);
    i.trigger[1]=1;i.armsActive=true;
    carry.apply(i);
    EXPECT(i.trigger[1]==0&&i.squeeze[1]==1);
    i.trigger[1]=.1f;carry.apply(i);
    i.trigger[1]=1;carry.apply(i);
    EXPECT(i.trigger[1]==1);
    i.tabs=true;i.tabDirection=-1;carry.apply(i);
    EXPECT(i.trigger[1]==1&&i.squeeze[1]==0);
    i.tabs=false;i.tabDirection=0;i.squeeze[1]=1;carry.apply(i);
    EXPECT(i.trigger[1]==1&&i.squeeze[1]==0);
    std::puts("PASS inventory: explicit tabs, two sticks, A/B, page arming, jitter, held and lost grip");
}
void cutscenes(){
    using namespace host::ui;
    EXPECT(parse("18 STEREO CUT\n",18).mode==Mode::cinema);
    EXPECT(!parse("18 STEREO CUT\n",18).permitsSettings());
    EXPECT(parse("19 STEREO CUT\n",18).mode==Mode::none);
    EXPECT(parse("18 STEREO CUT 23\n",18).mode==Mode::none);
    for(const Mode mode:{Mode::movie,Mode::cinema}){
        Navigation nav;
        XR::Input i{};
        i.uiActive=15;i.menuActive=true;
        i.stickLive[1]=true;
        auto frame=[&](Mode m,int ms,unsigned button){
            i.face=i.uiFace=button;
            return nav.next(m,i,ms*1000000LL);
        };
        EXPECT(!frame(Mode::game,50,0));
        EXPECT(!frame(Mode::game,75,1)&&i.face==1);
        EXPECT(!frame(mode,120,1)&&!nav.skipHeld); // A held when a story trigger starts
        EXPECT(!frame(mode,160,0));
        i.sticks[1]={0,1};
        EXPECT(!frame(mode,200,1)&&nav.skipHeld);
        for(int ms=210;ms<=1390;ms+=10){
            EXPECT(!frame(mode,ms,1)&&nav.skipHeld&&nav.skipAt==200000000LL);
        }
        EXPECT(!frame(mode,1400,0)&&!nav.skipHeld);
        EXPECT(!frame(mode,1430,1)&&nav.skipHeld);
        EXPECT(!frame(Mode::game,1500,1)&&!nav.skipHeld&&!i.face);
        EXPECT(!frame(Mode::game,1510,1)&&!i.face);
        EXPECT(!frame(Mode::game,1520,0));
        EXPECT(!frame(Mode::game,1530,1)&&i.face==1);
        i.sticks[1]={};
        EXPECT(!frame(mode,1600,0));
        EXPECT(!frame(mode,1610,1)&&nav.skipHeld);
        i.uiActive=14;
        EXPECT(!frame(mode,1620,1)&&!nav.skipHeld);
        i.uiActive=15;
        EXPECT(!frame(mode,1630,1)&&!nav.skipHeld);
        EXPECT(!frame(mode,1650,0));
        EXPECT(!frame(mode,1670,3)&&!nav.skipHeld);
        EXPECT(!frame(mode,1680,1)&&!nav.skipHeld);
        EXPECT(!frame(mode,1690,0));
        EXPECT(!frame(mode,1700,1)&&nav.skipHeld);
        EXPECT(!frame(mode,4700,1)&&!nav.skipHeld);
        EXPECT(!frame(mode,4800,1)&&!nav.skipHeld);
        EXPECT(!frame(mode,4900,0));
        EXPECT(!frame(mode,5000,1)&&nav.skipHeld);
        EXPECT(!frame(Mode::dialogue,5200,1)&&nav.skipHeld==(mode==Mode::cinema));
        EXPECT(!frame(Mode::dialogue,5220,0));
        EXPECT(!frame(Mode::dialogue,5240,1));
        EXPECT(frame(Mode::dialogue,5280,0)==VK_RETURN);
        EXPECT(!frame(mode,5300,0));
        EXPECT(!frame(mode,5320,1)&&nav.skipHeld);
        EXPECT(!frame(Mode::menu,5400,1)&&!nav.skipHeld);
        EXPECT(!frame(Mode::menu,5420,0));
        EXPECT(frame(Mode::menu,5440,1)==VK_RETURN);
        EXPECT(!frame(Mode::dialogue,5500,0));
        EXPECT(!frame(Mode::dialogue,5510,1)&&!nav.skipHeld);
        EXPECT(!frame(Mode::dialogue,5749,1)&&!nav.skipHeld);
        EXPECT(!frame(Mode::dialogue,5750,1)&&nav.skipHeld);
        EXPECT(!frame(Mode::cinema,6000,1)&&nav.skipHeld);
        EXPECT(!frame(Mode::dialogue,6800,1)&&nav.skipHeld);
        EXPECT(!frame(Mode::dialogue,6900,0)&&!nav.skipHeld);
        EXPECT(!frame(Mode::dialogue,7000,1));
        i.uiActive=14;
        EXPECT(!frame(Mode::dialogue,7020,0));
        i.uiActive=15;
        EXPECT(!frame(Mode::dialogue,7060,0));
        EXPECT(!frame(Mode::dialogue,7090,1));
        EXPECT(!frame(Mode::cinema,7140,1)&&nav.skipHeld);
        EXPECT(!frame(Mode::game,7200,1)&&!nav.skipHeld&&!i.face);
        EXPECT(!frame(Mode::dialogue,7300,1)&&!nav.skipHeld);
        EXPECT(!frame(Mode::dialogue,7700,1)&&!nav.skipHeld);
        EXPECT(!frame(Mode::dialogue,7800,0));
        EXPECT(!frame(Mode::dialogue,7850,1));
        EXPECT(!frame(Mode::dialogue,7890,3));
        EXPECT(!frame(Mode::dialogue,7900,0));
    }
    std::puts("PASS film hold: cinematic and movie, taps, dialogue, grip carry, focus and time limit");
}
void commands(){
    constexpr uint32_t token=2345678910u;
    auto parse=[](std::string_view message){return ui::parse(message,token);};
    EXPECT(parse("2345678910 STEREO DIALOG\n").mode==Mode::dialogue);
    EXPECT(parse("2345678910 MONO\r\n").mode==Mode::menu);
    EXPECT(!parse("2345678910 MONO\r\n").fullCanvas());
    EXPECT(parse("2345678910 MONO MENU\n").fullCanvas());
    EXPECT(parse("2345678910 MONO MENU\n").permitsSettings());
    EXPECT(!parse("2345678910 MONO MENU INVALID\n").fullCanvas());
    EXPECT(!parse("2345678910 MONO CUT\n").fullCanvas());
    EXPECT(parse("2345678910 MONO MOVIE\n").fullCanvas());
    EXPECT(parse("2345678910 STEREO\n").mode==Mode::game);
    for(const auto& item:ui::commands){
        auto sig=parse(std::string("2345678910 STEREO ")+item.name+" 2501\n");
        EXPECT(sig.action==&item&&sig.seq==2501);
    }
    for(auto line:{"","123 STEREO HEAL 42\n","2345678910 MONO HEAL 42\n",
            "2345678910 STEREO HEAL 42","2345678910 STEREO X 125\n",
            "2345678910 STEREO HEAL 42\n123 MONO\n","2345678910 STEREO DASH 0\n",
            "2345678910 STEREO HEAL 4294967296\n","2345678910 STEREO DASH -5\n",
            "2345678910 STEREO HEAL 3;\n","2345678910 STEREO HEAL 399999999999\n"}){
        EXPECT(parse(line).mode==Mode::none);
    }
    ui::Pulses pulses;
    auto sig=parse("2345678910 STEREO HEAL 42\n");
    EXPECT(!pulses.next(sig,40,1));
    EXPECT(!pulses.next({},42,15000000));
    EXPECT(pulses.next(sig,44,33000000)->key=='H');
    EXPECT(!pulses.next(sig,45,45000000));
    pulses={};
    EXPECT(!pulses.next({},42,1));
    EXPECT(!pulses.next(sig,68,300000002));
    pulses={};
    EXPECT(!pulses.next(sig,45,9000000));
}
void popups(){
    auto parse=[](std::string_view message){return ui::parse(message,8);};
    auto popup=parse("8 MONO POPUP\n");
    EXPECT(popup.popup&&popup.mode==Mode::menu&&!popup.permitsSettings()&&!popup.action);
    for(auto line:{"8 MONO\n","8 MONO VR\n","8 MONO VRP\n"})
        EXPECT(!parse(line).popup&&parse(line).permitsSettings());
    for(auto line:{"8 MONO MOVIE\n","8 STEREO\n","8 STEREO DIALOG\n","8 MONO POPUP VR\n","7 MONO POPUP\n"})
        EXPECT(!parse(line).popup&&!parse(line).permitsSettings());
    XR::Input input{};
    ui::Navigation nav;
    input.uiActive=input.uiFace=1;
    EXPECT(!nav.next(popup.mode,input,1));
    input.uiFace=0;
    EXPECT(!nav.next(popup.mode,input,2));
    input.uiFace=1;
    EXPECT(nav.next(popup.mode,input,3)==VK_RETURN);
    EXPECT(!nav.next(popup.mode,input,4));
    input.face=1;
    EXPECT(!nav.next(Mode::game,input,5)&&!input.face);

    PopupPanel panel;
    XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    quad.subImage.imageRect.extent={1920,1080};
    panel.fit(quad,input);
    EXPECT(std::abs(quad.pose.position.z+2.75f)<.001f);
    EXPECT(std::abs(quad.size.width-3.35f)<.001f&&std::abs(quad.size.width/quad.size.height-16.f/9.f)<.001f);
    EXPECT(quad.subImage.imageRect.extent.width==1920&&quad.subImage.imageRect.extent.height==1080);
    input.frame.yawDeg=90;
    panel.fit(quad,input);
    EXPECT(std::abs(quad.pose.position.z+2.75f)<.001f);
    panel.placed=false;
    quad.subImage.imageRect.extent={900,900};
    panel.fit(quad,input);
    EXPECT(std::abs(quad.pose.position.z)<.001f&&std::abs(quad.size.height-2.04f)<.001f);
}
void cinemaPanel(){
    auto parse=[](std::string_view message){return ui::parse(message,8);};
    EXPECT(parse("8 MONO CUT\n").mode==Mode::cinema);
    EXPECT(parse("8 MONO DIALOG\n").mode==Mode::dialogue);
    EXPECT(parse("8 STEREO ACTION\n").firstPerson);
    EXPECT(parse("8 STEREO ACTION\n").mode==Mode::cinema);
    EXPECT(!parse("8 STEREO ACTION\n").film());
    EXPECT(parse("8 MONO MOVIE\n").film()&&!parse("8 MONO MOVIE\n").director());
    for(auto line:{"8 MONO\n","8 MONO POPUP\n","8 STEREO\n","8 MONO VRP\n","8 MONO ACTION\n",
                   "8 STEREO ACTION 23\n","8 MONO CUT bogus\n","9 MONO DIALOG\n"})
        EXPECT(!parse(line).firstPerson&&!parse(line).film());
    for(auto line:{"8 MONO CUT\n","8 MONO DIALOG\n","8 STEREO CUT\n","8 STEREO DIALOG\n"})
        EXPECT(parse(line).director()&&parse(line).film()&&!parse(line).permitsSettings());
    for(float aspect:{0.f,4.f/3.f,8.f/9.f}){
        CinemaPanel panel;
        panel.packed=aspect>0;
        XR::Input input{};
        input.frame.head.pose.p.z=165;
        XrCompositionLayerQuad q{XR_TYPE_COMPOSITION_LAYER_QUAD};
        for(int w:{1536,4224}){
            q.subImage.imageRect={{0,0},{w,w*9/16}};
            q.eyeVisibility=XR_EYE_VISIBILITY_LEFT;
            panel.fit(q,input,aspect);
            const auto& r=q.subImage.imageRect;
            EXPECT(q.eyeVisibility==XR_EYE_VISIBILITY_BOTH);
            EXPECT(r.offset.x==(panel.packed?w/2:0)&&r.offset.y==0);
            EXPECT(r.offset.x+r.extent.width==w&&r.extent.height==w*9/16);
            EXPECT(std::abs(q.pose.position.y-1.6f)<.001f&&std::abs(q.pose.position.z+2.45f)<.001f);
            EXPECT(std::abs(q.size.width/q.size.height-(aspect?aspect:16.f/9.f))<.001f);
            EXPECT(q.size.width>3.4f&&q.size.height>2.9f);
            input.frame.yawDeg=90;
            input.frame.head.pose.p.z=110;
        }
        panel={};
        panel.fit(q,input,0);
        EXPECT(std::abs(q.pose.position.z)<.001f&&std::abs(q.pose.position.y-1.05f)<.001f);
    }
    std::puts("PASS flat cinema: cut, dialogue, movie, single BOTH panel, full right Family, anchor, action routing");
}
void polling(){
    XR x;
    x.focused=x.menuControls=true;
    x.hands[0]=1;x.hands[1]=2;
    x.view=reinterpret_cast<XrSpace>(1);
    x.primary=reinterpret_cast<XrAction>(3);
    x.secondary=reinterpret_cast<XrAction>(4);
    x.menuClick=reinterpret_cast<XrAction>(5);
    x.thumbstick=reinterpret_cast<XrAction>(6);
    x.xrSyncActions=[](XrSession,const XrActionsSyncInfo*){return XR_SUCCESS;};
    x.xrGetActionStatePose=[](XrSession,const XrActionStateGetInfo*,XrActionStatePose* s){
        s->isActive=XR_FALSE;return XR_SUCCESS;
    };
    x.xrGetActionStateFloat=[](XrSession,const XrActionStateGetInfo*,XrActionStateFloat* s){
        s->isActive=XR_FALSE;return XR_SUCCESS;
    };
    x.xrGetActionStateBoolean=[](XrSession,const XrActionStateGetInfo* i,XrActionStateBoolean* s){
        s->isActive=XR_TRUE;
        s->currentState=(i->subactionPath==1&&i->action==reinterpret_cast<XrAction>(5))||
                        (i->subactionPath==2&&i->action==reinterpret_cast<XrAction>(3));
        return XR_SUCCESS;
    };
    x.xrGetActionStateVector2f=[](XrSession,const XrActionStateGetInfo* i,XrActionStateVector2f* s){
        s->isActive=i->subactionPath==1;
        s->currentState={0,-1};
        return XR_SUCCESS;
    };
    x.xrLocateSpace=[](XrSpace,XrSpace,XrTime time,XrSpaceLocation* loc){
        loc->pose=identity();
        loc->locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
        if(time==1)loc->locationFlags|=XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
        return XR_SUCCESS;
    };
    auto active=x.input(1,false,{},true);
    EXPECT(!active.armsActive&&active.sticksActive&&!active.face);
    EXPECT(active.menuInput&&active.menuActive&&active.menu&&active.uiFace==1);
    EXPECT(active.stickLive[0]&&!active.stickLive[1]&&active.sticks[0].y==-1);
    EXPECT(!x.input(2,false,{},true).menuInput);
    EXPECT(!x.input(1,true,{},true).menuInput);
    EXPECT(!x.input(1,false,{}).menuInput);
    x.focused=false;
    EXPECT(!x.input(1,false,{},true).menuInput);
    x.focused=true;
    x.xrSyncActions=[](XrSession,const XrActionsSyncInfo*){return XR_SESSION_NOT_FOCUSED;};
    EXPECT(!x.input(1,false,{},true).menuInput);
    EXPECT(!MenuRouter::target(GameWindow{}));
}
}
int main(){
    navigation();inventory();cutscenes();commands();popups();cinemaPanel();polling();
    std::puts("PASS menu: held edges, repeats, transitions, command whitelist and age, pose loss, XR focus");
}
