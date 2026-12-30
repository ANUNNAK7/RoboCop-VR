#pragma once
#include "room.hpp"
#include "stereo_feed.hpp"
#include "menu.hpp"
#include "wrist_panel.hpp"
#include "haptics.hpp"
#include "vr_window.hpp"
#ifdef RCVR_VENDOR_FG
#include "vendor_planes.hpp"
#ifdef RCVR_LIVE_FG_HOST
#include "vendor_live.hpp"
#endif
#endif

namespace host {
#ifdef RCVR_TEST_SPECTATOR
// A/B probe for the host's D3D11 device only. Leave custom priorities
// alone and release our change on every way out of the family session.
struct QaXrPriority {
    Com<IDXGIDevice> device;
    int original=0;
    bool set(const char* action,int target) noexcept {
        const HRESULT hr=device->SetGPUThreadPriority(target);
        int actual=0;
        const HRESULT check=device->GetGPUThreadPriority(&actual);
        std::printf("QA XR_PRIORITY %s target=%d hr=0x%08lx actual=%d read_hr=0x%08lx\n",
            action,target,(unsigned long)hr,actual,(unsigned long)check);
        std::fflush(stdout);
        return SUCCEEDED(hr);
    }
    void start(IUnknown* graphics) noexcept {
        wchar_t value[2]{};
        if(device||GetEnvironmentVariableW(L"RCVR_QA_XR_PRIORITY",value,2)!=1||value[0]!=L'1')return;
        HRESULT hr=graphics?graphics->QueryInterface(IID_PPV_ARGS(device.put())):E_POINTER;
        if(SUCCEEDED(hr))hr=device->GetGPUThreadPriority(&original);
        if(FAILED(hr)||original!=0){
            std::printf("QA XR_PRIORITY skipped original=%d hr=0x%08lx\n",original,(unsigned long)hr);
            std::fflush(stdout);
            device.reset();
            return;
        }
        if(!set("set",1))device.reset();
    }
    ~QaXrPriority(){if(device)set("restore",original);}
};
#endif

// Query the adapter that OpenXR actually selected. Do not assume that
// the first adapter in DXGI is driving the headset on hybrid systems.
inline std::uint32_t familyLatencyPolicy(ID3D11Device* device) noexcept {
    wchar_t preference[16]{};
    auto n=GetEnvironmentVariableW(L"RCVR_FAMILY_LATENCY",preference,16);
    if(n>=16)return 0;
    if(n&&wcscmp(preference,L"short")==0)return wire::familyShortQueue;
    const bool hybrid=n&&wcscmp(preference,L"hybrid")==0;
    if(n&&!hybrid&&wcscmp(preference,L"auto")!=0)return 0;
    Com<IDXGIDevice> dxgi;Com<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    if(device&&SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(dxgi.put())))&&
       SUCCEEDED(dxgi->GetAdapter(adapter.put()))&&SUCCEEDED(adapter->GetDesc(&desc))&&
       desc.VendorId==0x10de)return wire::familyReflex|(hybrid?wire::familyShortQueue:0u);
    return hybrid?wire::familyShortQueue:0;
}
// Dedicated memory is a capacity guard only. DXGI's per-process Budget
// for this host is not a measurement of free memory in the game process.
inline constexpr std::uint32_t familyGraphicsMask(bool taa,bool reducedScale,
                                                   bool textures,std::uint64_t dedicated) noexcept {
    return (taa&&!reducedScale?wire::familyTaa:0u)|
           (textures&&dedicated>=15872ull*1024*1024?wire::familyTextures:0u);
}
inline std::uint32_t familyGraphicsPolicy(ID3D11Device* device,bool reducedScale) noexcept {
    auto enabled=[](const wchar_t* key){
        wchar_t value[2]{};
        return GetEnvironmentVariableW(key,value,2)==1&&value[0]==L'1';
    };
    const bool textures=enabled(L"RCVR_FAMILY_TEXTURES");
    DXGI_ADAPTER_DESC desc{};
    if(textures){
        Com<IDXGIDevice> dxgi;Com<IDXGIAdapter> adapter;
        if(!device||FAILED(device->QueryInterface(IID_PPV_ARGS(dxgi.put())))||
           FAILED(dxgi->GetAdapter(adapter.put()))||FAILED(adapter->GetDesc(&desc)))desc={};
    }
    const auto bits=familyGraphicsMask(enabled(L"RCVR_FAMILY_TAA"),reducedScale,textures,desc.DedicatedVideoMemory);
    if(textures){
        std::printf("FAMILY texture capacity_mib=%llu request=%u\n",
            (unsigned long long)(desc.DedicatedVideoMemory>>20),unsigned((bits&wire::familyTextures)!=0));
    }
    return bits;
}
// Keep the existing high-resolution viewport across brief cameras, HUD
// rebuilds and game-to-movie edits. Debounce only the Win32 resize. This
// must not extend the pose, image, mirror or input lifetime. The previous
// 420 ms grace let a brief cut feed the window's 2 s resize backoff guard.
inline bool keepFamilySurface(bool owned,bool family,bool active,bool gameplay,
                              FamilyOptics::Model,Clock::time_point last,Clock::time_point now) noexcept {
    if(!owned||!family||!active||last==Clock::time_point{}||now<last)return false;
    const auto grace=gameplay?2600:2100;
    return now-last<std::chrono::milliseconds(grace);
}
struct Stop {
    HANDLE handle=nullptr;
    explicit Stop(const std::wstring& name){
        if(name.rfind(L"Local\\RCVR-",0)!=0)fail("Launch from RCVR.exe");
        handle=OpenEventW(SYNCHRONIZE,FALSE,name.c_str());
        if(!handle)fail("Launcher closed");
    }
    bool requested()const{return WaitForSingleObject(handle,0)!=WAIT_TIMEOUT;}
    ~Stop(){if(handle)CloseHandle(handle);}
};

struct Stats {
    Clock::time_point start=Clock::now();
    int submitted=0,frames=0,forecast=0;
    GpuTimer gpu;
    Samples preparation;
    void sample(bool layer,bool updated,double prepMs,bool predicted=false,bool motion=false){
        if(layer)++submitted;
        if(layer&&predicted)++forecast;
        if(layer)preparation.push(prepMs);
        if(layer&&updated&&!predicted)++frames;
        auto now=Clock::now();
        double dt=std::chrono::duration<double>(now-start).count();
        if(dt>=1.5){
            std::printf("STATS %d %d\n",int(submitted/dt+.5),int(frames/dt+.5));
            if(motion)std::printf("MOTION rate=%.1f\n",forecast/dt);
            if(preparation.count>=10){
                const double gpuMs=gpu.ms.count>=5?gpu.ms.p95():-1;
                std::printf("P95 %.3f %.3f\n",preparation.p95(),gpuMs);
            }
            std::fflush(stdout);
            start=now;forecast=submitted=frames=preparation.count=gpu.ms.count=0;
        }
    }
};

// One wait/begin/end pair per display period, including invisible frames.
struct Period {
    XR& x;
    XrFrameState state{XR_TYPE_FRAME_STATE};
    bool sent=false;
    explicit Period(XR& xr):x(xr){
        XrFrameWaitInfo wait{XR_TYPE_FRAME_WAIT_INFO};
        check(x.xrWaitFrame(x.session,&wait,&state),"frame wait");
        XrFrameBeginInfo begin{XR_TYPE_FRAME_BEGIN_INFO};
        check(x.xrBeginFrame(x.session,&begin),"frame begin");
    }
    XrResult end(const XrCompositionLayerBaseHeader* layer,const XrCompositionLayerBaseHeader* extra=nullptr)noexcept{
        XrFrameEndInfo info{XR_TYPE_FRAME_END_INFO};
        info.displayTime=state.predictedDisplayTime;
        info.environmentBlendMode=opaque;
        const XrCompositionLayerBaseHeader* layers[]={layer,extra};
        if(layer){info.layerCount=extra?2u:1u;info.layers=layers;}
        sent=true;
        return x.xrEndFrame(x.session,&info);
    }
    ~Period(){if(!sent)end(nullptr);}
};
inline void session(XR& x,Stop& stop,const std::wstring& file,bool gameStereo=false,
                    bool directGpu=true,bool omitMain=true,unsigned resolution=1536,unsigned policy=1,
                    bool temporal=true,bool probeEyes=false,bool rawEyes=false,Calibration calibration={},bool persistent=false,bool* submittedForecast=nullptr
#ifdef RCVR_VENDOR_FG
                    ,VendorInput* vendor=nullptr
#endif
                    ){
#ifdef RCVR_VENDOR_FG
    std::unique_ptr<VendorOutput> interpolated;
#ifdef RCVR_LIVE_FG_HOST
    LiveVendor liveVendor;
#endif
    XrTime lastVendorReal{};
#endif
    bool theater=!file.empty(),ready=false;
    Room room;
    Theater screen;
    std::unique_ptr<StereoFeed> feed;
    VrWindow::Plan plan;
#ifdef RCVR_TEST_SPECTATOR
    QaXrPriority priority;
#endif
    if(gameStereo){
        feed=std::make_unique<StereoFeed>();
        // Skip the direct handshake entirely for an adapter without our add-on.
        const auto addon=file.substr(0,file.find_last_of(L'\\'))+L"\\RCVR.addon64";
        feed->gpu.disabled=!directGpu||GetFileAttributesW(addon.c_str())==INVALID_FILE_ATTRIBUTES;
        feed->mirrorEnabled=true;
        feed->policy=policy;
        feed->omitMain=omitMain;
        wchar_t familyOpt[2]{};
        bool familyRequested=GetEnvironmentVariableW(L"RCVR_UE_FAMILY",familyOpt,2)==1&&familyOpt[0]==L'1';
#ifdef RCVR_TEST_SPECTATOR
        familyRequested=familyRequested||_wgetenv(L"RCVR_QA_FAMILY");
#endif
        if(familyRequested){
            if(feed->gpu.disabled||policy!=1||resolution!=100)fail("Family requires Direct XR 100");
            feed->family=feed->gpu.family=true;
            wchar_t hold[2]{};
            feed->holdEnabled=GetEnvironmentVariableW(L"RCVR_FAMILY_HOLD",hold,2)!=1||hold[0]!=L'0';
            feed->familyModel=gameFile(L"ub",file)?FamilyOptics::Model::unfinishedBusiness:
                FamilyOptics::Model::rogueCity;
            feed->omitMain=false;
            feed->mirrorEnabled=mirror_detail::familyEnabled();
            feed->familyLatency=familyLatencyPolicy(x.gfx.device.p);
            wchar_t requestPace[2]{};
            feed->rateGate.requested=feed->familyModel==FamilyOptics::Model::rogueCity&&
                GetEnvironmentVariableW(L"RCVR_FAMILY_PACE",requestPace,2)==1&&requestPace[0]==L'1';
            if(feed->rateGate.requested)report("FAMILY pace=72 requested");
            feed->familyGraphics=familyGraphicsPolicy(x.gfx.device.p,feed->familyScale80);
#ifdef RCVR_TEST_SPECTATOR
            priority.start(x.gfx.device.p);
#endif
            report(feed->familyLatency==(wire::familyReflex|wire::familyShortQueue)?"FAMILY latency=hybrid":
                feed->familyLatency==wire::familyReflex?"FAMILY latency=reflex":
                feed->familyLatency==wire::familyShortQueue?"FAMILY latency=short":"FAMILY latency=game");
            probeEyes=false;rawEyes=false;
        }
        const bool detail=resolution==125&&rawEyes&&!feed->gpu.disabled&&policy;
        const unsigned maxAxis=detail?3072:2560;
        if(resolution==125&&!detail)report("DETAIL Direct unavailable, XR 100%");
        const bool enhanced=resolution==110&&rawEyes&&!feed->gpu.disabled&&policy;
        plan=VrWindow::choose((resolution==125&&!detail)||(resolution==110&&!enhanced)?100:resolution,x);
        rawEyes=rawEyes&&!feed->gpu.disabled&&policy&&plan.w>=1152&&plan.w<=maxAxis&&plan.h<=maxAxis;
        if(rawEyes){
            // Distinct odd render-target widths avoid the aligned UE pool.
            // Reserve the calibration columns under each mode's axis cap.
            plan.w=std::min(plan.w,maxAxis-4);plan.h=std::min(plan.h,maxAxis-2);
            // Reserve room for the odd-sized UE targets without exceeding
            // the runtime's swapchain limit on a tight manual preset.
            if(x.surfaceLimitW&&2*(plan.w+1)>x.surfaceLimitW)
                plan.w=x.surfaceLimitW>=2306?((x.surfaceLimitW/2-1)&~1u):0;
            if(x.surfaceLimitH&&plan.h+1>x.surfaceLimitH)
                plan.h=x.surfaceLimitH>=961?((x.surfaceLimitH-1)&~1u):0;
            if(plan.w<1152||plan.h<960)fail("UE stereo size unsupported");
            probeEyes=true;
        }
        if(probeEyes&&!feed->gpu.disabled&&policy&&plan.w>=1152&&plan.w<=maxAxis-4&&plan.h<maxAxis){
            // Deliberately off the pooled texture alignment. Keep the desktop
            // surface fixed: resizing destroys the observed swapchain.
            ++plan.w;++plan.h;
            plan.window={};
        }else probeEyes=false;
        if(feed->family){
            plan.w=x.eyes[0].recommendedImageRectWidth;
            plan.h=x.eyes[0].recommendedImageRectHeight;
            if(plan.w<1152||plan.h<960||plan.w>2560||plan.h>2560||
               x.eyes[1].recommendedImageRectWidth!=plan.w||x.eyes[1].recommendedImageRectHeight!=plan.h||
               x.surfaceLimitW<plan.w*2||x.surfaceLimitH<plan.h)fail("Family resolution unsupported");
            // These games center a 16:9 canvas inside a wider viewport.
            // Round up *both* axes, preserving the XR recommendation after
            // removing the strip. A clipped header is not a valid eye pair.
            plan.window=VrWindow::familyTarget(plan.w,plan.h,feed->familyModel==FamilyOptics::Model::rogueCity);
            if(unsigned(plan.window.cx)>x.surfaceLimitW||unsigned(plan.window.cy)>x.surfaceLimitH)
                fail("Family 16:9 surface exceeds the XR swapchain limit");
            report("FAMILY UE viewport, no SceneCapture, WGC disabled");
        }
        feed->size=plan.w;feed->height=plan.h;
        screen.blit.temporalEnabled=temporal;
        wchar_t detailFlag[2]{};
        screen.blit.neural=rawEyes&&(enhanced||(resolution==100&&policy&&!feed->gpu.disabled)||(
            GetEnvironmentVariableW(L"RCVR_NEURAL",detailFlag,2)==1&&detailFlag[0]==L'1'));
        if(feed->family)screen.blit.neural=screen.blit.familyDetail=true;
        std::printf("DETAIL level=%d\n",screen.blit.detailLevel);
        if(feed->mirrorEnabled)std::printf("MIRROR_HZ %u\n",feed->mirror.refreshLimit());
        if(screen.blit.neural)report("DETAIL neural residual 4x8x1");
        wchar_t flow[2]{};
        screen.blit.motion.enabled=temporal&&directGpu&&(rawEyes||feed->family)&&
            GetEnvironmentVariableW(L"RCVR_STEREO_MOTION",flow,2)==1&&flow[0]==L'1';
        if(rawEyes||feed->family){
            // Compile before opening the pose channel. A first-use compile
            // inside copy() can outlast the game's tracking-loss timeout.
            const auto compileStart=Clock::now();
            screen.blit.prepareStereo(x.gfx,2*plan.w,plan.h);
#ifdef RCVR_VENDOR_FG
#ifdef RCVR_LIVE_FG_HOST
            if(!vendor&&feed->family&&directGpu)vendor=liveVendor.start(x,*feed,plan.window);
#endif
            if(vendor&&feed->family&&directGpu){
                screen.blit.motion.enabled=false;
                interpolated=std::make_unique<VendorOutput>();
                interpolated->prepare(x,screen,plan.window.cx,plan.window.cy);
            }
#endif
            if(feed->family&&feed->mirrorEnabled)feed->mirror.prepareFamily(x.gfx);
            std::printf("STEREO_PREP shaders_ms=%.2f\n",
                std::chrono::duration<double,std::milli>(Clock::now()-compileStart).count());
        }
        if(screen.blit.motion.enabled)report("MOTION experimental stereo extrapolation");
        if(!feed->gpu.disabled&&probeEyes&&policy&&plan.w>=1152)
            feed->gpu.eyeRequest=LONG64(plan.w)|(LONG64(plan.h)<<16)|(rawEyes?direct::requestEyes:0);
        wchar_t inspectBuffers[2]{};
        if(rawEyes&&feed->gpu.eyeRequest&&GetEnvironmentVariableW(L"RCVR_QA_BUFFERS",inspectBuffers,2)==1&&inspectBuffers[0]==L'1')
            feed->gpu.eyeRequest|=direct::inspectTargets;
        if(rawEyes)report("UE DIRECT requested, WGC disabled");
        std::printf("HISTORY %u PROBE %u\n",unsigned(temporal),unsigned(feed->gpu.eyeRequest!=0));
        std::printf("CONFIG target=%u limit=%ux%u packed=%ldx%ld\n",resolution,x.surfaceLimitW,x.surfaceLimitH,plan.window.cx,plan.window.cy);
        std::printf("XR_SIZE %u %u %u %u\nCAMERA %u %u\n",
            x.eyes[0].recommendedImageRectWidth,x.eyes[0].recommendedImageRectHeight,
            x.eyes[1].recommendedImageRectWidth,x.eyes[1].recommendedImageRectHeight,plan.w,plan.h);
        feed->output.open(file);
        feed->avatar.path=modDirectory(file)+L"\\QA\\bind.rcvr";
    }
    Anchor anchor;
    if(theater)screen.game.file=file;
    else room.start(x);
    MenuRouter menu;
    PopupPanel popup;
    CinemaPanel cinema;
    WristMenu settings;
    WristPanel panel;
    if(feed&&persistent){settings.prefs.local();settings.load(calibration);}
    
    Haptics haptics;
    VrWindow window;
    auto lastFamilyImage=Clock::time_point{};
    bool lastFamilyGameplay=false;
    if(feed)menu.open(file,feed->output.token);
    if(feed&&x.vibration&&x.xrApplyHapticFeedback&&x.xrStopHapticFeedback&&!x.previewHands)
        haptics.open(feed->output.token);
    unsigned predictedSubmissions=0;
    Stats stats;
    stats.gpu.init(x.gfx);
    auto since=Clock::now(),closing=since;
    while(!x.quit){
        x.events();
        if(x.quit)break;
        // xrWaitFrame can keep cycling with shouldRender=false after
        // Steam closes the game. Capture polling no longer runs then.
        if(theater&&screen.game.hwnd&&!screen.game.live())screen.ended=true;
        if(!x.closing&&(stop.requested()||screen.ended)){
            if(!x.running)break;
            x.closing=true;closing=Clock::now();
            check(x.xrRequestExitSession(x.session),"stop");
        }
        // First stop direct submissions, then let Lua tear down its eye
        // actors. Never wait here during ordinary rendering or tracking loss.
        if(x.closing&&feed)feed->gpu.quiesce();
        if(x.closing&&Clock::now()-closing>std::chrono::seconds(3))break;
        if(!ready&&Clock::now()-since>std::chrono::seconds(60))fail("Headset not ready");
        if(!x.running){
            if(x.parkOnce()){
                menu.reset();menu.signal={};menu.refresh=0;menu.capturedInput=false;
                menu.pageCarry={true,true}; // Require a tracked release before trigger/grip reuse.
                settings.leave();anchor={};cinema={};popup={};
                if(!theater)room.lab.resetTracking();
                if(feed){
                    // Clear the wire even if STOPPING skipped unfocused frames.
                    // Keep the Direct link and fence cursors for the next READY.
                    feed->output.clear();
                    feed->reset(); // Hides the mirror and invalidates pose/input history.
                    feed->familyLast=0;feed->retryAt=0;
                    feed->hidden=feed->hidden||screen.captured;
                    haptics.tick(x,feed->history,0,0);
                }else if(screen.captured)screen.screen.clear();
                screen.captured=false;
                screen.blit.dropSources(); // Includes motion and luminance histories.
                lastFamilyImage={};window.restore();window.tried=false;window.since={};
            }
            if(x.pause==XR::PauseStage::parked){
                // Time spent out of VR is not a failed initial connection.
                since=screen.started=screen.changed=Clock::now();
                if(feed&&feed->gpu.link&&!feed->gpu.connectedOnce)feed->gpu.started=since;
            }
            Sleep(12);continue;
        }
        Period frame(x);
        const auto started=Clock::now();
        const auto time=frame.state.predictedDisplayTime;
        const XrCompositionLayerBaseHeader* layer=nullptr;
        const XrCompositionLayerBaseHeader* held=nullptr;
        bool updated=false,predicted=false;
#ifdef RCVR_VENDOR_FG
        bool allowVendor=false;
#endif
        unsigned activeHands=0;
        if(frame.state.shouldRender&&!x.closing){
            auto input=x.input(time,theater&&!feed,calibration,feed!=nullptr);
            if(anchor.update(input,time,x.resetDue(time))){
                popup.placed=false;
                cinema={};
                if(feed){menu.reset();feed->reset();}
                if(!theater)room.lab.resetTracking();
            }
            if(anchor.valid&&input.frame.head.valid){
                if(theater){
                    if(!screen.screen.chain)screen.welcome(x);
                    if(feed&&ready){
                        menu.capturedInput=false;
                        if(!panel.disabled&&!feed->paired&&!feed->hidden&&screen.captured&&x.menuControls&&
                           input.menuInput&&x.focused&&!input.recenter&&MenuRouter::target(screen.game)){
                            menu.poll(time);
                            if(menu.signal.permitsSettings()){
                                POINT pt{};RECT bounds{};
                                const bool hover=(input.uiFace&1)&&MenuRouter::point(screen.game,pt,bounds)&&WristPanel::hit(pt,bounds,menu.signal);
                                menu.capturedInput=settings.step(input,time,hover,calibration,feed->policy,anchor);
                            }else if(settings.shown)settings.leave();
                        }else if(settings.shown)settings.leave();
                        feed->avatar.reach[0]=settings.fit.left;feed->avatar.reach[1]=settings.fit.right;
                        menu.route(x,screen,input,time,feed->paired,feed->hidden,feed->output.seq);
                        // Screen layout must still work without controller
                        // bindings (e.g. the headset-only spectator path).
                        if(x.focused)menu.poll(time);
                        const bool film=menu.signal.film()&&!settings.shown;
                        if(film&&!feed->filmRequested)feed->desktopRequest(false);
                        feed->filmRequested=film;
                        feed->familyMenu=menu.signal.mode==ui::Mode::menu||menu.signal.director();
                        feed->familyDirector=feed->family&&film&&menu.signal.director();
                        feed->panel.fullCanvas=feed->family&&menu.signal.fullCanvas();
                        feed->familyAction=feed->family&&menu.signal.firstPerson;
                        if(!feed->familyAction&&feed->actionPose.active)feed->actionPose={};
                        if(menu.nav.mode==ui::Mode::game&&menu.signal.mode==ui::Mode::game&&!input.recenter)
                            activeHands=input.armsActive?3u:(input.rightOnly?2u:0u);
                        // The add-on connects on Present. Arm resource tracking
                        // before creating either of the asymmetric targets.
                        const bool armed=time>=feed->retryAt&&(!probeEyes||feed->gpu.disabled||
                            (feed->gpu.link&&(feed->gpu.generation||Clock::now()-feed->gpu.started>=std::chrono::milliseconds(850))));
                        if(armed&&!feed->publish(x,time,input,anchor,frame.state.predictedDisplayPeriod,calibration,&settings))feed->suspend();
                        // Ignore compositor transition textures while the new
                        // game surface settles. They have no valid pose row.
                        feed->resizeInProgress=window.owner&&Clock::now()-window.changed<std::chrono::milliseconds(320);
#ifdef RCVR_VENDOR_FG
                        allowVendor=interpolated&&armed&&x.focused&&!input.recenter&&!input.menu&&
                            !settings.shown&&!menu.signal.popup&&menu.signal.mode==ui::Mode::game&&
                            !feed->resizeInProgress&&!feed->familyMenu&&!feed->familyDirector&&
                            !feed->familyAction&&!feed->filmRequested&&feed->output.active;
#ifdef RCVR_LIVE_FG_HOST
                        if(allowVendor)allowVendor=liveVendor.tick(*feed,time);
#endif
                        feed->observer=allowVendor?vendor:nullptr;
#endif
                        updated=feed->update(x,screen,stats.gpu,time);
#ifdef RCVR_VENDOR_FG
                        feed->observer=nullptr;
#endif
                        layer=feed->layer(x,screen,anchor,time);
                        if(screen.blit.motion.enabled){
                            auto& motion=screen.blit.motion;
                            const bool visible=layer&&layer->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION&&
                                feed->paired&&!feed->hidden&&x.focused;
                            const bool paused=!visible||menu.signal.mode==ui::Mode::dialogue||menu.signal.mode==ui::Mode::cinema||
                                menu.signal.mode==ui::Mode::menu;
                            if(paused)motion.pause();
                            // During menus only undo a preceding prediction.
                            if(visible&&!updated&&(!paused||motion.projected))
                                predicted=feed->predict(x,screen,stats.gpu,time);
                        }
                        if(feed->displayHold.generation){
                            const bool gameplay=menu.signal.mode==ui::Mode::game&&!settings.shown&&
                                !input.menu&&!input.recenter;
                            held=feed->holdLayer(x,screen,time,layer,gameplay);
                        }
                        if(layer&&layer->type==XR_TYPE_COMPOSITION_LAYER_QUAD&&!feed->paired&&screen.captured){
                            // A UI notification may precede the next GPU
                            // image. Keep the last screen's layout until a
                            // new image arrives, especially when returning
                            // from a packed cut to a marked projection.
                            const bool rightOnly=feed->family&&feed->panel.packed;
                            if(updated&&menu.signal.mode==ui::Mode::menu&&!film&&!rightOnly)cinema={};
                            if(film||cinema.placed||rightOnly){
                                // The UI can lead the GPU by several frames.
                                // Always use the layout of the committed image.
                                cinema.packed=rightOnly;
                                cinema.fit(screen.quad,input,feed->directorAspect(screen.screen.w,screen.screen.h));
                                popup.placed=false;
                            }else if(x.focused&&menu.signal.popup)popup.fit(screen.quad,input);
                            else popup.placed=false;
                        }else if(feed->paired){cinema={};popup.placed=false;}
                    }else{
                        if(ready)updated=screen.update(x,stats.gpu);
                        layer=screen.layer(x,anchor);
                    }
                }else{
                    const auto dt=std::clamp(frame.state.predictedDisplayPeriod*1e-9,.001,.04);
                    layer=room.render(x,time,input,anchor.center,dt,stats.gpu);
                }
            }else if(feed)feed->suspend();
        }else if(feed)feed->suspend();
        if(feed&&(!x.focused||x.closing||(!layer&&!feed->resizeInProgress)))menu.reset();
        if(feed&&((!feed->paired&&!feed->panel.packed)||
           (feed->family&&feed->familyMenu&&!feed->familyDirector&&!feed->panel.packed)||
           !x.focused||x.closing||(!layer&&!feed->resizeInProgress)))feed->mirror.hide();
        if(!layer){
            popup.placed=false;
            anchor.held=0;
            if(!theater)room.lab.resetTracking();
        }
        if(feed)haptics.tick(x,feed->history,time,
            layer&&feed->output.active&&feed->paired&&!feed->hidden&&feed->recent(time,100000000)?activeHands:0u);
        const XrCompositionLayerBaseHeader* extra=nullptr;
        if(settings.shown&&!menu.signal.embedded){
            if(feed&&layer&&!feed->paired&&x.focused&&!menu.signal.popup&&layer->type==XR_TYPE_COMPOSITION_LAYER_QUAD){
                extra=panel.layer(x,settings,calibration,feed->policy,screen);
                if(extra&&settings.open){layer=extra;extra=nullptr;}
            }else settings.leave();
        }
#ifdef RCVR_VENDOR_FG
        if(interpolated){
            if(allowVendor&&!held&&!extra&&feed->paired&&!feed->hidden&&feed->gpu.showing&&
               !feed->gpu.disabled&&feed->gpu.link&&feed->gpu.generation>0)
                predicted=interpolated->present(x,screen,stats.gpu,*vendor,*feed,time,
                    frame.state.predictedDisplayPeriod,updated,layer);
            else vendor->suspend();
#ifdef RCVR_LIVE_FG_HOST
            liveVendor.note(interpolated->generated);
#endif
            if(layer==reinterpret_cast<const XrCompositionLayerBaseHeader*>(&feed->projection)&&
               !held&&!predicted&&feed->history.submitted>lastVendorReal){
                // A retained real endpoint after a midpoint is new to the
                // display even when no new source arrived on this tick.
                lastVendorReal=feed->history.submitted;updated=true;
            }
        }
#endif
        const double prep=std::chrono::duration<double,std::milli>(Clock::now()-started).count();
        if(submittedForecast)*submittedForecast=predicted;
#ifdef RCVR_TEST_SPECTATOR
        StereoFeed::measuredHold=held!=nullptr;
#endif
        check(frame.end(held?held:layer,extra),"submit");
#ifdef RCVR_LIVE_FG_HOST
        if(allowVendor&&feed&&feed->paired&&!held&&!extra)liveVendor.prime(*feed,time);
#endif
        if(held)++feed->heldLayers;
        if(feed&&feed->family&&feed->mirrorEnabled)feed->mirror.present();
        if(predicted)++predictedSubmissions;
        // Stage the next marker only after submission. A second prefetch
        // before input queues a GPU Wait on the next (unfinished) eye pair
        // ahead of the current draw and causes alternating missed frames.
        if(feed&&(layer||feed->family)&&x.focused&&!x.closing)feed->gpu.prefetch();
        if(feed){
            // Both the projection and the flat screen use the full UE source.
            // Restoring the desktop size at each edit forced a swapchain rebuild
            // and left the next shot at the desktop's half width.
            const auto now=Clock::now();
            const bool director=feed->family&&cinema.placed&&cinema.packed;
            if(feed->family&&(feed->paired||director)&&x.focused&&!x.closing){
                lastFamilyImage=now;
                lastFamilyGameplay=feed->paired&&!director&&!feed->familyDirector&&!feed->familyAction;
            }
            // A cut may hand control back to the pawn for just one frame.
            // Do not resize twice during that hand-off. A persistent menu
            // still regains the desktop dimensions, as does shutdown.
            const bool between=keepFamilySurface(window.owner!=nullptr,feed->family,x.focused&&!x.closing,
                lastFamilyGameplay,feed->familyModel,lastFamilyImage,now);
            const SIZE source=director?SIZE{LONG(screen.screen.w),LONG(screen.screen.h)}:
                feed->family?SIZE{LONG(feed->activeWidth),LONG(feed->activeHeight)}:SIZE{};
            window.update(screen.game,(feed->paired||director||between)&&x.focused&&!x.closing,
                          plan.window,x,source);
        }
        if(!ready&&!x.closing&&!stop.requested()&&layer&&x.focused){
            screen.started=Clock::now();
            stats.start=screen.started;
            ready=true;
            report("READY");
        }
        const bool pairView=layer&&layer->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION;
        if(ready)stats.sample(layer!=nullptr,updated&&(!feed||pairView),prep,predicted,screen.blit.motion.enabled);
    }
    if(feed){
        feed->gpu.quiesce();
        feed->suspend();
        std::printf("CACHE activeViews=%u capacity=%u\n",screen.blit.next,Blit::cacheSlots);
#ifdef RCVR_VENDOR_FG
        if(interpolated)std::printf("VENDOR intermediate=%u real_committed=%u\n",interpolated->generated,feed->familyPairs);
#endif
        if(feed->family)std::printf("FAMILY committed=%u captures=0\n",feed->familyPairs);
        if(feed->family)std::printf("FAMILY hold enabled=%u held=%u\n",unsigned(feed->holdEnabled),feed->heldLayers);
        if(screen.blit.motion.enabled)std::printf("MOTION submissions=%u real=%u disabled=%u\n",
            predictedSubmissions,feed->family?feed->familyPairs:feed->rawPairs,unsigned(screen.blit.motion.failed||screen.blit.motion.spatialOnly));
        std::printf("TRANSPORT eyes=%u packed=%u windowPolls=%u shared=%u skipped=%u deferred=%lld\n",
            feed->rawPairs,feed->otherPairs,feed->windowPolls,feed->gpu.received,feed->gpu.skips,
            (long long)(feed->gpu.link?direct::load(feed->gpu.link->deferred):0));
        std::fflush(stdout);
    }
}
}
