#pragma once
#include "channel.hpp"
#include "wrist_menu.hpp"
#include "avatar_link.hpp"
#include "marker.hpp"
#include "theater.hpp"
#include "direct.hpp"
#include "mirror.hpp"
#include "family_optics.hpp"
#include "../core/gesture.hpp"

namespace host {
// A rejected but advancing game pose can prove that the *same* stream is
// alive. It never replaces a released XR image, its pose, or the input clock.
struct FamilyDisplayHold {
    static constexpr XrDuration maxGap=160000000,limit=1600000000,maxLag=400000000;
    LONG64 generation=0;
    XrSpace space{};
    XrSwapchain chain{};
    XrTime delivered=0,observed=0,source=0;
    std::uint32_t seq=0;
    void clear() noexcept {*this={};}
    void arm(LONG64 gen,XrSpace local,XrSwapchain image,std::uint32_t id,XrTime stamp,XrTime now) noexcept {
        clear();
        if(!gen||!local||!image||!id||stamp<=0||stamp>now)return;
        generation=gen;space=local;chain=image;seq=id;source=stamp;observed=delivered=now;
    }
    bool live(XrTime now)const noexcept {
        return generation&&now>=observed&&now-observed<=maxGap&&now-delivered<=limit;
    }
    void rejected(const PairInfo& p,int code,std::uint32_t sent,XrTime now) noexcept {
        if(!live(now)||code<0||code>255||(p.seq&255u)!=unsigned(code)||p.seq>sent||
           sent-p.seq>=256||p.predicted<=0||p.predicted>now||now-p.predicted>maxLag||
           now-p.predicted<=ViewHistory::maxAge){clear();return;}
        if(p.seq==seq&&p.predicted==source)return; // repeats never extend the hold
        if(p.seq<=seq||p.predicted<=source){clear();return;}
        seq=p.seq;source=p.predicted;observed=now;
    }
    bool check(XrTime now,LONG64 gen,XrSpace local,XrSwapchain image,bool gameplay,bool projected=false) noexcept {
        // A later matching handle or a return to gameplay cannot resurrect
        // the old projection. Only a new real stereo release can arm it.
        if(!gameplay||generation!=gen||space!=local||chain!=image||!live(now))clear();
        // A temporary prediction cannot be submitted as a safety layer.
        // Keep tracking progress until the real image is restored.
        return !projected&&observed>delivered;
    }
};
// Request a 72 FPS engine limit only after four valid 72 Hz XR intervals.
// A change of headset rate must withdraw it in the first outgoing packet.
struct FamilyRateGate {
    bool requested=false;
    unsigned matched=0;
    bool update(FamilyOptics::Model game,XrDuration period) noexcept {
        if(!requested||game!=FamilyOptics::Model::rogueCity||period<13850000||period>13920000) {
            matched=0;
            return false;
        }
        if(matched<4) ++matched;
        return matched==4;
    }
};
// Distinguish the format of the image that actually reached the swapchain
// from a possibly newer Lua mode notification. Never use an unmarked image
// as a projection. Never submit the packed two-eye canvas as a single movie.
struct FamilyPanel {
    bool fullCanvas=false,packed=false;
    XrTime firstUnknown{},delivered{};
    static constexpr XrDuration wait=110000000,expiry=420000000;
    bool uncertain(bool director,bool sawStereo)const noexcept{
        return !director&&!fullCanvas&&(sawStereo||packed);
    }
    bool allow(XrTime now,bool menu,bool director,bool sawStereo,bool switching) noexcept{
        if(!menu&&(switching||sawStereo||packed)){firstUnknown=0;return false;}
        if(!switching||!uncertain(director,sawStereo)){firstUnknown=0;return true;}
        // Three presents at 120 Hz are only 25 ms. Do not change projection
        // type for a transient camera teardown. This delay does not make
        // the previously released pose live for a single additional tick.
        if(!firstUnknown||now<firstUnknown)firstUnknown=now;
        return now-firstUnknown>=wait;
    }
    void flat(bool rightOnly,XrTime now) noexcept{
        firstUnknown=0;packed=rightOnly;delivered=rightOnly?now:0;
    }
    bool live(XrTime now)const noexcept{
        return !packed||(delivered>0&&now>=delivered&&now-delivered<=expiry);
    }
};
struct StereoFeed {
#ifdef RCVR_VENDOR_FG
    // Direct chooses an ordinal inside receive(). The pre-UI input must be
    // checked while that lease is still active, before history.submitted moves.
    struct SelectionObserver {
        virtual void pollSource(const StereoFeed&,XrTime)=0;
        virtual ~SelectionObserver()=default;
    };
    SelectionObserver* observer{};
    void pollSelected(XrTime time){
        if(observer&&family&&gpu.waiting>gpu.read&&gpu.waiting>0)observer->pollSource(*this,time);
    }
#endif
    Channel output;
    ViewHistory history;
    ApertureOrigin apertureOrigin;
    ImageQueue images;
    Direct gpu;
    Mirror mirror;
    bool mirrorEnabled=false,resizeInProgress=false,desktopReported=false;
    bool family=false,familyMenu=false,familyDirector=false,familyAction=false,filmRequested=false;
    FamilyActionPose actionPose;
    std::uint32_t familyLatency=0;
    std::uint32_t familyGraphics=0;
    FamilyRateGate rateGate;
    FamilyOptics::Model familyModel=FamilyOptics::Model::rogueCity;
    float directorAspect(unsigned w,unsigned h)const noexcept{
        return familyModel==FamilyOptics::Model::rogueCity?4.f/3.f:float(w/2)/h;
    }
    unsigned familyPairs=0;
    unsigned familyLast=0;
    FamilyDisplayHold displayHold;
    FamilyPanel panel;
    bool holdEnabled=false;
    unsigned heldLayers=0;
#ifdef RCVR_TEST_SPECTATOR
    inline static XrTime measuredPoseTime=0;
    inline static bool measuredHold=false;
#endif
    unsigned missingMarkers=0,badMarkers=0,repeatedMarkers=0,staleMarkers=0;
    double staleAgeMs=0;
    void desktopRequest(bool on){
        if(!gpu.raw()||!gpu.link||direct::load(gpu.link->token)!=gpu.token)return;
        const auto mask=gpu.eyeRequest|(on?direct::spectatorRequest:0);
        if(direct::load(gpu.link->eyeRequest)!=mask)direct::store(gpu.link->eyeRequest,mask);
    }
    XrTime firstRejected=0,lastDelivery=0,stalledSince=0,retryAt=0;
    bool needsRestart(XrTime time,bool used){
        if(!gpu.raw()||!gpu.connectedOnce||!output.active||time<retryAt||used){stalledSince=0;return false;}
        if(!stalledSince||time<stalledSince)stalledSince=time;
        return time-stalledSince>=2500000000LL;
    }
    // The marker timestamp identifies the original rendered pose. Keep its
    // real pose for reprojection. The time it reached XR measures stalls.
    bool recent(XrTime time,XrDuration hold)const{
        return paired&&!hidden&&history.submitted&&lastDelivery&&time>=lastDelivery&&
            time-lastDelivery<=hold&&time>=history.submitted&&
            time-history.submitted<=ViewHistory::maxAge+hold;
    }
    bool streamExpired(XrTime time,bool used){
        if(used||!output.active){firstRejected=0;return false;}
        if(!firstRejected||time<firstRejected)firstRejected=time;
        return time-firstRejected>=(gpu.raw()?4000000000LL:650000000LL);
    }
    XrDuration interval=0;
    float motionGain=0;
    bool predict(XR& x,Theater& screen,GpuTimer& timer,XrTime time){
        auto& motion=screen.blit.motion;
        if(!paired||hidden||!x.focused||(!gpu.raw()&&!family)||!screen.screen.chain||
           motion.width!=screen.screen.w||motion.height!=screen.screen.h)return false;
        const bool current=motion.frames==2&&!resizeInProgress&&!monoCount&&motionGain>0&&
            !familyMenu&&!familyDirector&&!familyAction&&!filmRequested&&time>=history.submitted&&
            time-history.submitted<=100000000&&
            interval>=6000000&&interval<=42000000&&time>lastDelivery;
        const float fraction=current&&recent(time,motion.projected?22500000:18000000)
            ?motion.forecast(motionGain,float(time-lastDelivery)/float(interval)):0.f;
        // At 90/120 Hz, reverting to the previous real image after a single miss
        // causes a visible backwards jump. Hold briefly, then restore on a stall.
        if(!fraction&&(!motion.projected||(current&&recent(time,32000000))))return false;
        screen.screen.draw([&](Surface& s,ID3D11Texture2D*){
            timer.start(x.gfx);
            motion.draw(x.gfx,s,fraction);
            timer.stop(x.gfx);
        });
        return fraction>0;
    }
    bool omitMain=true;
    const bool cinematicFX=[]{
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"RCVR_FAMILY_CINEMATIC",value,2)==1&&value[0]==L'1';
    }();
    const bool familyScale80=[]{
        wchar_t value[3]{};
        return GetEnvironmentVariableW(L"RCVR_FAMILY_SCALE",value,3)==2&&value[0]==L'8'&&value[1]==L'0';
    }();
    const bool fullEffects=[]{
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"RCVR_FULL_FX",value,2)==1&&value[0]==L'1';
    }();
    const bool stableShadows=[]{
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"RCVR_VSM",value,2)!=1||value[0]!=L'1';
    }();
    unsigned policy=0,rawPairs=0,windowPolls=0,otherPairs=0;
    unsigned size=1536,height=1536;
    unsigned activeWidth=0,activeHeight=0;
    double eyeZero=0;
    bool anchored=false;
    // Keep the 512-byte channel fixed. Four 6-bit insets per eye, in
    // 1/256 units, remove optical overscan before the desktop downsample.
    // Preserve the metadata strip and filter guards on the outer edges.
    struct Packing {
        unsigned word[2]{};
        bool valid=false;
        static unsigned inset(double fraction,double guard){
            return unsigned(std::clamp(int((fraction-guard)*256),0,63));
        }
        void apply(Rig& rig,wire::Packet& packet){
            for(int i=0;i<2;++i){
                auto& uv=rig.uv[i];
                // Direct renders at least 1152 px per eye. Recover one
                // horizontal quantization step per edge, leaving >4 texels
                // on either side. Keep the vertical marker strip intact.
                constexpr double guardX=.008-1./256.;
                if(!valid)word[i]=inset(uv.u0,guardX)|(inset(uv.v0,.026)<<6)|
                    (inset(1.-uv.u1,guardX)<<12)|(inset(1.-uv.v1,.008)<<18);
                const double l=(word[i]&63)/256.,t=((word[i]>>6)&63)/256.;
                const double w=1.-l-((word[i]>>12)&63)/256.,h=1.-t-((word[i]>>18)&63)/256.;
                uv={(uv.u0-l)/w,(uv.v0-t)/h,(uv.u1-l)/w,(uv.v1-t)/h};
            }
            valid=true;
            packet.flags|=64u|(word[0]<<8);
            packet.gestures|=word[1]<<8;
        }
    } packing;
    struct AxisRun {
        XrTime last=0;
        uint8_t run=0;
        void write(wire::Packet& packet,const XR::Input& input,XrTime time,bool focused){
            if(!focused||!input.sticksActive||input.recenter){*this={};return;}
            if(time<=last||time-last>55000000)run=0;
            last=time;
            if(run<255)++run;
            wire::writeSticks(packet,input.sticks[0].x,input.sticks[0].y,input.sticks[1].x,input.sticks[1].y,run);
            if(!(packet.valid&wire::sticksValid))*this={};
        }
    } axes;
    unsigned samples=0,noAxes=0,noRight=0,leftOnlyLost=0,staleVideo=0;
    GestureState state{};
    GripStabilizer gripStability;
    AvatarLink avatar;
    Samples pairAge;
    PairPacing pacing;
    XrDuration displayPeriod=0;
    std::uint32_t shoulderDraws=0,hipDraws=0,hipPresses=0;
    XrCompositionLayerProjectionView views[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                              {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    bool paired=false,hidden=false,printedViewport=false;
    int monoCount=0;
    Clock::time_point warning=Clock::now();
    unsigned dropped=0;
    int lastCode=marker::missing;
    void reset(){
        displayHold.clear();
        panel={};
        apertureOrigin={};
        actionPose={};
        desktopRequest(false);desktopReported=false;
        mirror.hide();
        stalledSince=firstRejected=lastDelivery=0;
        pacing.clear();displayPeriod=0;rateGate.matched=0;
        history.reset();images.reset();state={};gripStability={};axes={};avatar.reset();pairAge.count=0;anchored=false;
        if(paired)hidden=true;
        paired=false;monoCount=0;
    }
    void suspend(){
        displayHold.clear();
        if(output.active){output.clear();reset();}
    }
    bool publish(XR& x,XrTime time,const XR::Input& input,const Anchor& anchor,XrDuration period=0,
                 Calibration calibration={},const WristMenu* menu=nullptr){
        if(!x.focused||!anchor.valid||!input.frame.head.valid)return false;
        if(displayPeriod!=period){pacing.clear();displayPeriod=period;}
        XrViewLocateInfo info{XR_TYPE_VIEW_LOCATE_INFO};
        info.space=x.local;info.displayTime=time;info.viewConfigurationType=stereo;
        XrViewState vs{XR_TYPE_VIEW_STATE};
        XrView eyes[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        uint32_t count=0;
        check(x.xrLocateViews(x.session,&info,&vs,2,&count,eyes),"game views");
        const auto valid=XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT;
        if(count!=2||(vs.viewStateFlags&valid)!=valid)return false;
        RigInput raw;
        raw.predictedNs=raw.controllerNs=time;
        raw.head={toXR(input.frame.head.pose),true};
        for(int i=0;i<2;++i){
            const auto& a=eyes[i].fov;
            raw.eyes[i]={sample(eyes[i].pose),{a.angleLeft,a.angleRight,a.angleUp,a.angleDown},time};
            raw.grips[i]=input.raw[i];raw.aims[i]=input.aim[i];
        }
        // The compositor maps the packed rectangles to the measured FOV.
        RigOrigin origin{anchor.center,true};
        // The menu may have been opened while standing and the mission
        // started seated. Zero once at entry. Later crouching remains 1:1.
        if(!anchored||(!paired&&!hidden)){
            eyeZero=input.frame.head.pose.p.z;
            anchored=true;
        }
        origin.center.p.z=eyeZero;
        const bool tracked=recent(time,100000000);
        // Stabilize the common source of the wire grips, avatar IK and
        // gestures. Never change menu calibration samples or preview poses.
        gripStability.apply(raw,tracked&&!x.previewHands&&!input.recenter&&!input.menu&&
            !(menu&&menu->shown)&&(input.armsActive||input.rightOnly));
        // buildRig consumes raw grips, independent of the room preview's
        // already calibrated input.frame. Both use the same correction once.
        Rig rig=buildRig(raw,origin,size,height,calibration,1.06);
        if(!rig.valid)return false;
        if(family&&!FamilyOptics::prepare(familyModel,raw,rig,eyes))return false;
        const auto seq=++output.seq;
        // A continuous disable stalled L02 after several seconds. Every
        // fourth pose at 72 Hz or sixth at 90 Hz refreshes the world,
        // as does a late or missing pair. Lua also enforces a local limit.
        const unsigned cadence=period>0&&period<=12000000?6u:4u;
        const bool skip=omitMain&&(policy||seq%cadence!=0)&&recent(time,80000000);
        auto packet=wire::pack(rig,output.token,seq,Channel::seconds(),size,height,skip?32:0);
        // No movement or firing during a real video stall. A pair that
        // just arrived after 150 ms still covers the next refresh period.
        // Keep only proof of continuous thumb input through one short
        // delivery hitch. A stale view never carries executable controls.
        const auto& left=input.sticks[0];
        const auto& right=input.sticks[1];
        const bool walkGap=!tracked&&recent(time,160000000)&&axes.run>0&&
            !x.previewHands&&!input.menu&&input.stickLive[0]&&
            left.x*left.x+left.y*left.y>.20f*.20f&&
            right.x*right.x+right.y*right.y<.22f*.22f;
        axes.write(packet,input,time,tracked||walkGap);
        if(!tracked)packet.valid&=~wire::sticksValid;
        if(tracked&&!input.recenter&&(input.armsActive||input.rightOnly||x.previewHands))
            wire::writeHands(packet,input.face|(input.stickClick[0]?16u:0u)|(input.stickClick[1]?32u:0u),
                             input.armsActive||input.rightOnly,input.rightOnly);
        if(paired&&!hidden&&!x.previewHands){
            ++samples;
            noAxes+=!input.sticksActive;
            noRight+=!(input.armsActive||input.rightOnly);
            leftOnlyLost+=input.rightOnly;
            staleVideo+=!tracked;
        }
        const bool hands=tracked&&!input.recenter&&rig.grips[0].valid&&rig.grips[1].valid;
        if(hands||(packet.valid&wire::armsValid))for(int i=0;i<2;++i){
            packet.buttons[i]=input.squeeze[i];packet.buttons[2+i]=input.trigger[i];
        }
        GestureZones zones;
        if(paired&&!hidden){
            avatar.poll(packet);
            avatar.write(packet,rig,zones);
        }else avatar.state={};
        auto g=stepGestures(state,rig,input.squeeze[1],input.trigger[1],hands,zones);
        packet.shoulderDraws=shoulderDraws+=unsigned(g.shoulderDraw);
        packet.hipDraws=hipDraws+=unsigned(g.hipDraw);
        packet.hipPresses=hipPresses+=unsigned(g.hipPressed);
        packet.gestures=unsigned(g.valid)|(unsigned(g.shoulderNear)<<1)|(unsigned(g.shoulderDraw)<<2)|
            (unsigned(g.hipNear)<<3)|(unsigned(g.hipOpen)<<4)|(unsigned(g.hipDraw)<<5)|
            (unsigned(g.triggerConsumed)<<6)|(unsigned(g.hipPressed)<<7);
        if(family){
            packet.flags=0x46534dd9u;
            packet.hipDraws&=~(wire::stableShadows|wire::fullEffects|wire::familyCinematic|wire::familyScale80|
                               wire::familyReflex|wire::familyShortQueue|wire::familyGraphics|wire::familyPacing);
            packet.hipDraws|=familyLatency|(familyGraphics&wire::familyGraphics);
            if(rateGate.update(familyModel,period))packet.hipDraws|=wire::familyPacing;
            if(cinematicFX)packet.hipDraws|=wire::familyCinematic;
            if(familyScale80)packet.hipDraws|=wire::familyScale80;
            if(stableShadows)packet.hipDraws|=wire::stableShadows;
            if(fullEffects)packet.hipDraws|=wire::fullEffects;
            // Both native views share the full viewport. Keep the marker
            // row outside the submitted rect and never apply Slate's trims.
            for(int i=0;i<2;++i)rig.uv[i]={0.,.026,1.,1.};
        }else if(size>=1152){
            packing.apply(rig,packet);
            if(policy>=1&&policy<=3){
                packet.flags|=128u|((policy-1)<<3);
                if(gpu.eyeRequest&&!gpu.disabled){
                    packet.flags|=(gpu.raw()&&(gpu.lastEyeState&direct::eyesReady))?4u:6u;
                    packet.hipDraws&=~(wire::stableShadows|wire::fullEffects);
                    if(fullEffects&&policy!=3)packet.hipDraws|=wire::fullEffects;
                    if(stableShadows&&policy!=3&&gpu.raw())packet.hipDraws|=wire::stableShadows;
                }
            }
        }
        // The skeleton slot is idle in the flat menus. Only indices and
        // bounded numbers cross this channel. Both ends check the pose seq.
        if(!paired&&!hidden&&input.tabs){
            auto& data=packet.ik;
            std::memcpy(data.magic,"VRT1",4);
            data.seq=packet.seq;data.tail=~packet.seq;
            data.generation=input.tabSeq;
            data.x=float(input.tabDirection);
        }else if(!paired&&!hidden&&menu&&menu->shown){
            auto& data=packet.ik;
            std::memcpy(data.magic,"VRM1",4);
            data.seq=packet.seq;data.tail=~packet.seq;
            data.generation=unsigned(menu->open)|(unsigned(menu->row)<<1)|
                (unsigned(menu->measure+1)<<4)|(unsigned(menu->bars)<<6)|
                (unsigned(menu->simple)<<10)|(unsigned(policy==2)<<11)|
                (unsigned(menu->confirm)<<12)|(unsigned(menu->message())<<13);
            data.x=float(calibration.pitchDeg);data.y=float(calibration.rollDeg);
            data.z=float(menu->fit.left);data.yaw=float(menu->fit.right);
        }
#ifdef RCVR_TEST_SPECTATOR
        // Instrumented host only. Keep the physical test rig and IPD
        // checks intact, request a matched-origin diagnostic capture.
        static const int twins=_wgetenv(L"RCVR_QA_TWIN")?_wtoi(_wgetenv(L"RCVR_QA_TWIN")):0;
        static const bool brawl=_wgetenv(L"RCVR_QA_BRAWL")!=nullptr;
        if(brawl)packet.gestures=(packet.gestures&~255u)|253;
        if(twins&&paired&&!hidden){
            if(!std::memcmp(packet.ik.magic,"IK02",4))std::memcpy(packet.ik.magic,"QAE2",4);
            else{
                std::memcpy(packet.ik.magic,"QAE1",4);
                packet.ik.seq=packet.seq;packet.ik.tail=~packet.seq;
            }
            packet.gestures=(packet.gestures&~255u)|unsigned(240+std::clamp(twins,1,15));
        }
#endif
        if(!output.send(packet))fail("Cannot publish game pose");
        history.save(packet.seq,rig,eyes);
#ifdef RCVR_QA_POSE_LOG
        if(packet.seq<=512){
            std::printf("RCVR_HISTORY seq=%u ns=%lld",packet.seq,(long long)rig.predictedNs);
            for(auto& c:{rig.head,rig.eyes[0],rig.eyes[1]})
                std::printf(" %.15g %.15g %.15g %.15g %.15g %.15g",c.x,c.y,c.z,c.pitch,c.yaw,c.roll);
            for(int i=0;i<2;++i){
                const auto& p=eyes[i].pose;
                const auto& f=eyes[i].fov;
                std::printf(" %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g",
                    p.position.x,p.position.y,p.position.z,p.orientation.x,p.orientation.y,p.orientation.z,p.orientation.w,
                    f.angleLeft,f.angleRight,f.angleUp,f.angleDown);
            }
            std::printf("\n");
        }
#endif
        return true;
    }
    // The RGB10 shader samples absolute SV_Position, so it only needs the
    // union of the two submitted crops plus a bilinear filtering guard.
    // Flat and WGC fallback paths still populate the entire screen.
    static D3D11_VIEWPORT region(const XrRect2Di (&r)[2],int width,int height){
        const int x=std::max(0,std::min(r[0].offset.x,r[1].offset.x)-4);
        const int y=std::max(0,std::min(r[0].offset.y,r[1].offset.y)-4);
        const int endX=std::min(width,4+std::max(r[0].offset.x+r[0].extent.width,r[1].offset.x+r[1].extent.width));
        const int endY=std::min(height,4+std::max(r[0].offset.y+r[0].extent.height,r[1].offset.y+r[1].extent.height));
        return {float(x),float(y),float(endX-x),float(endY-y),0,1};
    }
    bool consume(XR& x,Theater& screen,GpuTimer& timer,XrTime time,ID3D11Texture2D* image,int code){
        if(!image)return false;
        if(displayHold.generation&&(code<0||code>255))displayHold.clear();
        const int age=code>=0&&(code&marker::cinemaTag)?code>>10:-1;
        if(age>=0)code&=marker::cinemaTag-1;
        const bool raw=code>=marker::rawTag;
        if(raw)code-=marker::rawTag;
        // A raw packet is valid only on its own fenced generation. Never
        // submit a HUD-only surface, low-resolution warmup or old pose as VR.
        if((raw&&(!gpu.raw()||!gpu.eyePair))||
           (gpu.raw()&&((code>=0&&!raw)||(gpu.eyePair&&!raw)))){++dropped;return false;}
        lastCode=code;
        if(code==marker::bad){panel.firstUnknown=0;++dropped;++badMarkers;return false;}
        if(code==marker::missing){
            if(paired)++missingMarkers;
            // A dropped marker during tracking cannot authorize a flat
            // transition. The game must confirm that a menu or movie took over.
            if(family&&!panel.allow(time,familyMenu,familyDirector,familyPairs!=0,paired||hidden)){
                monoCount=0;return false;
            }
            const bool packed=family&&(familyDirector||panel.uncertain(familyDirector,familyPairs!=0));
            // A single unreadable marker must not show both views as one
            // wide flat image. Allow a return to the flat menu after 3 frames.
            // In Direct Classic the add-on waits for transient eye loss
            // before switching generations. A confirmed film plus a new
            // desktop generation is decisive. Never mistake an unmarked
            // raw composite for the flat game viewport (see guard above).
            const bool desktopFilm=filmRequested&&gpu.raw()&&!gpu.eyePair;
            if(paired&&resizeInProgress&&!desktopFilm)return false;
            if((paired||hidden)&&!desktopFilm&&++monoCount<3)return false;
            if(paired||hidden){
                desktopRequest(false);desktopReported=false;
                mirror.hide();
                screen.blit.dropSources();
            }
            const bool transition=paired||hidden||!screen.captured;
            if(!screen.copy(x,timer,image))return false;
            if(transition)report("MONO");
            actionPose={};
            paired=hidden=false;state={};axes={};lastDelivery=0;pairAge.count=0;
            if(family){
                if(transition||panel.packed!=packed)report(packed?"FAMILY screen right":"FAMILY screen full");
                panel.flat(packed,time);
            }
            if(packed&&mirrorEnabled&&screen.screen.h&&
               screen.screen.w&&screen.screen.w%2==0){
                mirror.show(x,screen.game,image,{},{},directorAspect(screen.screen.w,screen.screen.h));
            }
            return true;
        }
        panel.firstUnknown=0;
        monoCount=0;
        // A marked frame queued before a cut or a real menu cannot switch
        // the user's view back to stereo while that screen is still active.
        if(family&&(familyDirector||panel.fullCanvas))return false;
        auto* p=history.get(code,time,recent(time,90000000));
        if(!p){
            ++dropped;
            if(family&&code>=0&&code<256){
                const auto t=history.entries[code].predicted;
                if(t&&t<=history.submitted)++repeatedMarkers;
                else{
                    ++staleMarkers;
                    if(t&&time>=t)staleAgeMs=double(time-t)*1.e-6;
                    if(displayHold.generation)
                        displayHold.rejected(history.entries[code],code,output.seq,time);
                }
            }
            return false;
        }
        // Never hold across a failed release, resize or projection change.
        if(displayHold.generation)displayHold.clear();
        D3D11_TEXTURE2D_DESC desc{};image->GetDesc(&desc);
        if(family&&(desc.Width%2||desc.Width<1024||desc.Height<480))return false;
        XrRect2Di rect[2];
        for(int i=0;i<2;++i){
            rect[i]=cropEye(i,desc.Width,desc.Height,p->crop[i]);
            if(rect[i].extent.width<16||rect[i].extent.height<16||rect[i].offset.y<=int(marker::row(desc.Height)))
                return false;
        }
        PairInfo projected;
        if(family){
            projected=*p;
            if(!FamilyOptics::crop(familyModel,projected,desc.Width,desc.Height,rect))return false;
            if(familyAction)actionPose.apply(projected);
            p=&projected;
        }
        const auto vp=region(rect,int(desc.Width),int(desc.Height));
        if(!paired||activeWidth!=desc.Width||activeHeight!=desc.Height){
            activeWidth=desc.Width;activeHeight=desc.Height;
            std::printf("SURFACE %u %u\nEYE %d %d\n",activeWidth,activeHeight,
                rect[0].extent.width,rect[0].extent.height);
            std::printf("EYE capture=%u output=%dx%d offsetZ=%.1f\n",size,
                rect[0].extent.width,rect[0].extent.height,eyeZero);
            for(int i=0;i<2;++i){
                // Local derivative at the optical axis. This describes the
                // projection sent to XR, before distortion or VD compression.
                const auto f=p->eyes[i].fov;
                const double span=std::tan(f.angleRight)-std::tan(f.angleLeft);
                const double ppd=span>0?rect[i].extent.width*(3.141592653589793/180.)/span:0;
                std::printf("OPTICS eye=%c crop=%dx%d projection_ppd_x=%.2f\n",
                    i?'R':'L',rect[i].extent.width,rect[i].extent.height,ppd);
                if(family){
                    const auto& lens=history.entries[code].eyes[i].fov;
                    std::printf("OPTICS eye=%c rendered_up=%.2f down=%.2f hmd_up=%.2f down=%.2f bottom_unused_px=%d\n",
                        i?'R':'L',detail::degrees(f.angleUp),-detail::degrees(f.angleDown),
                        detail::degrees(lens.angleUp),-detail::degrees(lens.angleDown),
                        int(desc.Height)-rect[i].offset.y-rect[i].extent.height);
                }
            }
            std::fflush(stdout);
        }
        bool restart=!paired||hidden||!lastDelivery||time<=lastDelivery||time-lastDelivery>55000000||
            p->predicted<=history.submitted||p->predicted-history.submitted>55000000;
        for(int i=0;!restart&&i<2;++i){
            const auto& a=views[i].pose;
            const auto& b=p->eyes[i].pose;
            const float dx=a.position.x-b.position.x,dy=a.position.y-b.position.y,dz=a.position.z-b.position.z;
            const auto& l=a.orientation;
            const auto& r=b.orientation;
            const float cosHalf=std::abs(l.x*r.x+l.y*r.y+l.z*r.z+l.w*r.w);
            restart=dx*dx+dy*dy+dz*dz>.04f*.04f||cosHalf<.9994f;
        }
        if(restart)screen.blit.resetHistory();
        Aperture frame{};
        const bool aperture=apertureOrigin.resolve(history,*p,age,rect,frame);
#ifdef RCVR_VENDOR_FG
        if(!aperture)pollSelected(time);
#endif
        if(!screen.copy(x,timer,image,&desc,&vp,aperture?&frame:nullptr))return false;
#ifdef RCVR_VENDOR_FG
        // A second non-blocking poll lets a coverage probe that completed
        // during the real image blit enter this tick. Never defer the blit.
        if(!aperture)pollSelected(time);
#endif
        // Only committed real samples advance the prediction clock. The
        // previous views still refer to the older colour history here.
        interval=restart?0:p->predicted-history.submitted;
        auto& motion=screen.blit.motion;
        const bool gameplay=(raw||family)&&!familyMenu&&!familyDirector&&!familyAction&&!filmRequested&&!aperture;
        if(motion.enabled&&!gameplay)motion.pause();
        motionGain=gameplay&&!restart&&motion.ready?motion.align(views,p->eyes,rect):0.f;
        if(family){
            ++familyPairs;familyLast=p->seq;
#ifdef RCVR_TEST_SPECTATOR
            measuredPoseTime=p->predicted;
#endif
        }
        if(raw){
            if(!rawPairs)report("UE EYES");
            ++rawPairs;
        }else ++otherPairs;
        desktopRequest(raw&&mirrorEnabled&&!filmRequested);
        const bool desktop=raw&&(gpu.lastEyeState&direct::spectatorReady);
        if(desktop){
            if(!desktopReported){mirror.hide();report("MIRROR right in-game");}
        }else if(mirrorEnabled&&(!family||!familyMenu||familyDirector))
            mirror.show(x,screen.game,image,rect[1],p->eyes[1].fov,0.f,family&&!familyMenu);
        desktopReported=desktop;
        if(!printedViewport&&desc.Format==DXGI_FORMAT_R10G10B10A2_UNORM){
            printedViewport=true;
            std::printf("RGB10 viewport %.0fx%.0f source %ux%u\n",vp.Width,vp.Height,desc.Width,desc.Height);
        }
        for(int i=0;i<2;++i){
            views[i].pose=p->eyes[i].pose;
            views[i].fov=p->eyes[i].fov;
            views[i].subImage={screen.screen.chain,rect[i],0};
        }
        projection.space=x.local;projection.views=views;projection.viewCount=2;
        if(paired&&!hidden&&lastDelivery&&x.focused&&!resizeInProgress)
            pacing.push(time-lastDelivery,displayPeriod);
        history.submitted=p->predicted;lastDelivery=time;
        if(holdEnabled&&family&&gameplay)
            displayHold.arm(gpu.generation,x.local,screen.screen.chain,p->seq,p->predicted,time);
        pairAge.push(double(time-p->predicted)*1e-6);
        if(!paired)report("STEREO");
        panel.flat(false,time);
        hidden=false;paired=true;
        return true;
    }
    void leaveDirect(Theater& screen){
        if(!gpu.showing)return;
        mirror.hide();
        screen.blit.dropSources();
        images.reset();
        gpu.showing=false;
        report("WINDOW");
    }
    bool transfer(XR& x,Theater& screen,GpuTimer& timer,XrTime time){
        if(!gpu.disabled&&screen.locate()){
            int code=marker::missing;
            ID3D11Texture2D* img=nullptr;
            try{
                if(!gpu.link)gpu.start(screen.game.pid,screen.game.hwnd);
                const auto before=gpu.generation;
                int adjacent=-1,afterGap=-1;
                if(family&&gpu.tags&&recent(time,41000000)&&familyLast){
                    const int next=int((familyLast+1)&255u);
                    const auto& item=history.entries[next];
                    if(item.seq==familyLast+1&&item.predicted>history.submitted&&time>=item.predicted&&
                       time-item.predicted<=84000000){
                        if(recent(time,22000000))adjacent=next;
                        else if(direct_detail::briefGap(displayPeriod,time-lastDelivery,time-item.predicted))afterGap=next;
                    }
                }
                direct_detail::SelectionWindow selection;
                if(gpu.fillGaps&&family&&gpu.tags&&recent(time,41000000)&&familyLast&&
                   !familyMenu&&!familyDirector&&!familyAction&&!filmRequested&&!resizeInProgress)
                    selection={&history,before,time,lastDelivery,displayPeriod,familyLast};
                img=gpu.receive(x.gfx,code,adjacent,afterGap,selection);
                if(before&&before!=gpu.generation){
                    // Stay in stereo layout but never reuse the previous
                    // surface for input, a prediction or a projection.
                    // Keep the accepted pose timestamp as the lower bound.
                    lastDelivery=0;familyLast=0;interval=0;motionGain=0;
                    screen.blit.resetHistory();
                    displayHold.clear();
                    mirror.hide();
                    screen.blit.dropSources();
                }
            }catch(const std::exception& e){
                std::printf("GPU fallback %s\n",e.what());
                gpu.close();gpu.disabled=true;
            }
            if(img){
                bool result=consume(x,screen,timer,time,img,code);
                try{gpu.release();}
                catch(const std::exception& e){
                    std::printf("GPU fallback %s\n",e.what());
                    gpu.close();gpu.disabled=true;
                }
                if(!gpu.raw()&&!family&&streamExpired(time,result)){
                    report("GPU fallback stale markers");gpu.close();gpu.disabled=true;
                }
                if(!gpu.disabled&&result&&!gpu.showing){
                    gpu.showing=true;images.reset();
                    if(screen.windowCapture){screen.source.stop();screen.windowCapture=false;}
                    report("DIRECT");
                }
                if(!gpu.disabled)return result;
                leaveDirect(screen);
                if(result)return true;
            }
            if(gpu.raw()||family){
                if(gpu.disabled)fail("UE stereo link lost");
                if(gpu.startupExpired(Clock::now()))fail("UE stereo module offline");
                return false;
            }
            if(gpu.preferred())return false;
            if(gpu.showing){gpu.showing=false;firstRejected=0;report("WINDOW");}
        }
        if(gpu.raw()||family){
            if(gpu.disabled)fail("UE stereo link unavailable");
            return false;
        }
        ++windowPolls;
        auto* src=screen.poll(x);
        screen.source.cursor(!paired);
        // Submit the staging copy before sampling the queue. With a quiet
        // D3D11 context the driver's deferred batch can otherwise spend an
        // additional display interval waiting for a later nonblocking Map.
        if(src){
            images.push(x.gfx,src,screen.game.hwnd);
            x.gfx.context->Flush();
        }
        int code=marker::missing;
        auto* latest=images.newest(x.gfx,code);
        return consume(x,screen,timer,time,latest,code);
    }
    bool update(XR& x,Theater& screen,GpuTimer& timer,XrTime time){
        bool updated=transfer(x,screen,timer,time);
        if(needsRestart(time,updated||!x.focused||resizeInProgress)){
            // Keep the XR session, link heartbeat and fences alive. Publish an
            // idle pose for the rig, then rebuild it from current tracking.
            suspend();
            retryAt=time+450000000LL;
            screen.blit.dropSources();
            screen.blit.resetHistory();
            report("RECOVERY restarting cameras");
        }
        if(Clock::now()-warning>=std::chrono::seconds(3)){
            if(family){
                std::printf("FAMILY input missing=%u bad=%u repeated=%u stale=%u last_stale_ms=%.2f\n",
                    missingMarkers,badMarkers,repeatedMarkers,staleMarkers,staleAgeMs);
                missingMarkers=badMarkers=repeatedMarkers=staleMarkers=0;
                staleAgeMs=0.;
            }
            if(paired){
                if(pairAge.count)std::printf("AGE95 %.3f\n",pairAge.p95());
                if(pacing.gaps.count)std::printf("CADENCE period_ms=%.3f real_gaps=%d long=%u p95=%.2f max=%.2f\n",
                    double(displayPeriod)*1e-6,pacing.gaps.count,pacing.longGaps,pacing.gaps.p95(),pacing.worst);
                if(gpu.showing)std::printf("GPU shared frames=%u skipped=%u rows=%u\n",gpu.received,gpu.skips,gpu.fast);
                std::printf("PAIR age_us=%lld skips=%u queue=%d\n",
                    (long long)((time-history.submitted)/1000),dropped,images.skipped);
                std::fflush(stdout);
            }
            if(!paired&&images.width)std::printf("WINDOW %ux%u header=%08x marker=%d rejected=%u\n",
                images.width,images.height,images.lastHeader,lastCode,dropped);
            if(samples)std::printf("INPUT samples=%u axes_off=%u arms_off=%u right_only=%u late=%u\n",
                samples,noAxes,noRight,leftOnlyLost,staleVideo);
            samples=noAxes=noRight=leftOnlyLost=staleVideo=0;
            warning=Clock::now();dropped=0;images.skipped=0;pairAge.count=0;pacing.clear();
        }
        return updated;
    }
    // Called after the normal layer and motion decisions. A hold is only
    // an xrEndFrame substitute. All other consumers keep the missing layer.
    const XrCompositionLayerBaseHeader* holdLayer(const XR& x,const Theater& screen,XrTime time,
        const XrCompositionLayerBaseHeader* normal,bool gameplay){
        const auto* old=reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
        const bool valid=gameplay&&holdEnabled&&family&&paired&&!hidden&&output.active&&
            x.focused&&!x.closing&&!screen.ended&&screen.captured&&!resizeInProgress&&
            !familyMenu&&!familyDirector&&!familyAction&&!filmRequested&&
            (!normal||normal==old)&&projection.space==x.local&&projection.views==views&&
            projection.viewCount==2&&views[0].subImage.swapchain==screen.screen.chain&&
            views[1].subImage.swapchain==screen.screen.chain&&displayHold.delivered==lastDelivery&&
            gpu.showing&&!gpu.disabled&&gpu.link;
        if(!displayHold.check(time,gpu.generation,x.local,screen.screen.chain,valid,screen.blit.motion.projected)||normal)return nullptr;
        if(!screen.game.live()||IsIconic(screen.game.hwnd)||
           direct::load(gpu.link->token)!=gpu.token||
           direct::load(gpu.link->generation)!=displayHold.generation){
            displayHold.clear();return nullptr;
        }
        return old;
    }
    const XrCompositionLayerBaseHeader* layer(XR& x,Theater& screen,const Anchor& anchor,XrTime time){
        if(hidden||screen.ended||(screen.game.hwnd&&IsIconic(screen.game.hwnd)))return nullptr;
        if(!paired)return family&&!panel.live(time)?nullptr:screen.layer(x,anchor);
        // Keep a valid projection through short gaps. xrEndFrame receives
        // the same submitted OpenXR views and the runtime reprojects them.
        if(!recent(time,filmRequested?420000000:resizeInProgress?320000000:175000000))return nullptr;
        return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
    }
};
}
