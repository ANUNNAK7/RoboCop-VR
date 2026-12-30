#pragma once
#include "common.hpp"
namespace host {
constexpr auto stereo=XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
constexpr auto opaque=XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
#define RCVR_XR_FUNCS(X) \
    X(DestroyInstance) X(GetInstanceProperties) X(GetSystem) X(GetSystemProperties) X(EnumerateEnvironmentBlendModes) \
    X(GetD3D11GraphicsRequirementsKHR) X(CreateSession) X(DestroySession) X(BeginSession) X(EndSession) \
    X(RequestExitSession) X(PollEvent) X(CreateReferenceSpace) X(DestroySpace) X(LocateSpace) \
    X(EnumerateViewConfigurationViews) X(EnumerateSwapchainFormats) X(CreateSwapchain) \
    X(DestroySwapchain) X(EnumerateSwapchainImages) X(AcquireSwapchainImage) X(WaitSwapchainImage) \
    X(ReleaseSwapchainImage) X(WaitFrame) X(BeginFrame) X(EndFrame) X(LocateViews) \
    X(StringToPath) X(CreateActionSet) X(DestroyActionSet) X(CreateAction) X(SuggestInteractionProfileBindings) \
    X(AttachSessionActionSets) X(CreateActionSpace) X(SyncActions) X(GetActionStatePose) X(GetActionStateFloat) \
    X(GetActionStateVector2f) X(GetActionStateBoolean) X(ApplyHapticFeedback) X(StopHapticFeedback)

struct XR {
    Graphics gfx;
    HMODULE loader{};
    PFN_xrGetInstanceProcAddr get{};
#define DECLARE(n) PFN_xr##n xr##n{};
    RCVR_XR_FUNCS(DECLARE)
#undef DECLARE
    XrInstance instance{};
    XrSystemId system{};
    uint32_t surfaceLimitW=8192,surfaceLimitH=8192;
    XrSession session{};
    XrSpace local{}, view{};
    XrActionSet set{};
    XrPath hands[2]{};
    XrAction grip{},aim{},squeeze{},trigger{},thumbstick{},primary{},secondary{},stickClick{},menuClick{},vibration{};
    XrSpace controllers[2]{}, pointers[2]{};
    XrViewConfigurationView eyes[2]{{XR_TYPE_VIEW_CONFIGURATION_VIEW},{XR_TYPE_VIEW_CONFIGURATION_VIEW}};
    DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
    bool running=false, focused=false, closing=false, quit=false, resetOrigin=false;
    // STOPPING need not mean EXITING. Run the host-side cleanup once,
    // before consuming any queued READY for this same OpenXR session.
    enum class PauseStage { none,pending,parked };
    PauseStage pause=PauseStage::none;
    bool parkOnce(){
        if(pause!=PauseStage::pending)return false;
        pause=PauseStage::parked;
        return true;
    }
    bool previewHands=false; // enabled only by the standalone simulated XR receiver
    bool menuControls=false; // only the real action set or an explicit menu fixture enables this
    XrTime resetAt=0;
    bool resetDue(XrTime when){
        if(!resetOrigin||when<resetAt)return false;
        resetOrigin=false;
        return true;
    }
    XR()=default;
    XR(const XR&)=delete;
    ~XR(){
        if(xrDestroySpace){
            for(auto space:{view,local,controllers[0],controllers[1],pointers[0],pointers[1]})
                if(space)xrDestroySpace(space);
        }
        if(session)xrDestroySession(session);
        if(set)xrDestroyActionSet(set);
        if(instance&&xrDestroyInstance)xrDestroyInstance(instance);
        if(loader)FreeLibrary(loader);
    }
    template<class P> void resolve(const char* name,P& p){
        PFN_xrVoidFunction proc{};
        check(get(instance,name,&proc),name);
        if(!proc)fail(name);
        p=reinterpret_cast<P>(proc);
    }
    bool open(const std::wstring& file){
        if(file.size()<4||file[1]!=L':'||file[2]!=L'\\'||
           _wcsicmp(file.substr(file.find_last_of(L'\\')+1).c_str(),L"openxr_loader.dll"))
            fail("Expected an absolute local path to openxr_loader.dll");
        loader=LoadLibraryExW(file.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if(!loader)fail("Cannot load OpenXR loader");
        get=reinterpret_cast<PFN_xrGetInstanceProcAddr>(GetProcAddress(loader,"xrGetInstanceProcAddr"));
        if(!get)fail("Missing xrGetInstanceProcAddr");
        PFN_xrEnumerateInstanceExtensionProperties list;
        PFN_xrCreateInstance create;
        resolve("xrEnumerateInstanceExtensionProperties",list);
        resolve("xrCreateInstance",create);
        uint32_t count=0;
        check(list(nullptr,0,&count,nullptr),"OpenXR runtime unavailable");
        std::vector<XrExtensionProperties> exts(count,{XR_TYPE_EXTENSION_PROPERTIES});
        check(list(nullptr,count,&count,exts.data()),"list extensions");
        const char* d3d=XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
        if(!std::any_of(exts.begin(),exts.end(),[&](const auto& e){return !std::strcmp(e.extensionName,d3d);}))
            fail("OpenXR runtime lacks D3D11 support");
        XrInstanceCreateInfo ci{XR_TYPE_INSTANCE_CREATE_INFO};
        std::strcpy(ci.applicationInfo.applicationName,"RCVR Native");
        std::strcpy(ci.applicationInfo.engineName,"RCVR");
        ci.applicationInfo.apiVersion=XR_MAKE_VERSION(1,0,0);
        ci.applicationInfo.applicationVersion=100;
        ci.enabledExtensionCount=1;
        ci.enabledExtensionNames=&d3d;
        check(create(&ci,&instance),"OpenXR initialization");
#define RESOLVE(n) resolve("xr" #n,xr##n);
        RCVR_XR_FUNCS(RESOLVE)
#undef RESOLVE
        XrInstanceProperties p{XR_TYPE_INSTANCE_PROPERTIES};
        check(xrGetInstanceProperties(instance,&p),"runtime");
        report((std::string("RUNTIME ")+p.runtimeName).c_str());
        return findHeadset();
    }
    bool findHeadset(){
        XrSystemGetInfo info{XR_TYPE_SYSTEM_GET_INFO};
        info.formFactor=XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
        const auto r=xrGetSystem(instance,&info,&system);
        if(r==XR_ERROR_FORM_FACTOR_UNAVAILABLE)return false;
        check(r,"HMD");
        XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES};
        check(xrGetSystemProperties(instance,system,&props),"OpenXR limits");
        surfaceLimitW=props.graphicsProperties.maxSwapchainImageWidth;
        surfaceLimitH=props.graphicsProperties.maxSwapchainImageHeight;
        return true;
    }
    XrPath path(const std::string& name){
        XrPath result{};
        check(xrStringToPath(instance,name.c_str(),&result),"xrStringToPath");
        return result;
    }
    XrAction action(const char* name,XrActionType type,uint32_t handCount=2){
        XrActionCreateInfo a{XR_TYPE_ACTION_CREATE_INFO};
        std::strcpy(a.actionName,name);
        std::strcpy(a.localizedActionName,name);
        a.actionType=type;
        a.countSubactionPaths=handCount;
        a.subactionPaths=hands;
        XrAction result{};
        check(xrCreateAction(set,&a,&result),name);
        return result;
    }
    void suggest(const char* profile,bool touch){
        std::vector<XrActionSuggestedBinding> bindings;
        for(std::string side:{"left","right"}){
            auto base="/user/hand/"+side+"/input/";
            bindings.push_back({grip,path(base+"grip/pose")});
            bindings.push_back({aim,path(base+"aim/pose")});
            if(touch){
                bindings.push_back({squeeze,path(base+"squeeze/value")});
                bindings.push_back({trigger,path(base+"trigger/value")});
                bindings.push_back({thumbstick,path(base+"thumbstick")});
                bindings.push_back({primary,path(base+(side=="left"?"x/click":"a/click"))});
                bindings.push_back({secondary,path(base+(side=="left"?"y/click":"b/click"))});
                bindings.push_back({stickClick,path(base+"thumbstick/click")});
            }
        }
        // Some runtimes reject a whole profile for one unsupported path.
        // Retry each optional group independently so input still works.
        const auto required=uint32_t(bindings.size());
        if(touch)bindings.push_back({menuClick,path("/user/hand/left/input/menu/click")});
        for(std::string side:{"left","right"})
            bindings.push_back({vibration,path("/user/hand/"+side+"/output/haptic")});
        XrInteractionProfileSuggestedBinding info{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        info.interactionProfile=path(profile);
        info.countSuggestedBindings=uint32_t(bindings.size());
        info.suggestedBindings=bindings.data();
        auto r=xrSuggestInteractionProfileBindings(instance,&info);
        if(r==XR_ERROR_PATH_UNSUPPORTED){
            info.countSuggestedBindings=required+unsigned(touch);
            r=xrSuggestInteractionProfileBindings(instance,&info);
            if(touch&&r==XR_ERROR_PATH_UNSUPPORTED){
                // Drop only the menu binding and retry both hands.
                bindings[required]=bindings[required+1];
                bindings[required+1]=bindings[required+2];
                info.countSuggestedBindings=required+2;
                r=xrSuggestInteractionProfileBindings(instance,&info);
                if(r==XR_ERROR_PATH_UNSUPPORTED){
                    info.countSuggestedBindings=required;
                    r=xrSuggestInteractionProfileBindings(instance,&info);
                }
                if(r==XR_SUCCESS)report("Touch menu binding unavailable");
            }
            if(r==XR_SUCCESS&&info.countSuggestedBindings<required+2)report("HAPTICS profile unavailable");
        }
        if(r!=XR_ERROR_PATH_UNSUPPORTED)check(r,"controller bindings");
    }
    void bind(){
        hands[0]=path("/user/hand/left");hands[1]=path("/user/hand/right");
        XrActionSetCreateInfo a{XR_TYPE_ACTION_SET_CREATE_INFO};
        std::strcpy(a.actionSetName,"rcvr");
        std::strcpy(a.localizedActionSetName,"RCVR");
        check(xrCreateActionSet(instance,&a,&set),"actions");
        grip=action("grip",XR_ACTION_TYPE_POSE_INPUT);
        aim=action("aim",XR_ACTION_TYPE_POSE_INPUT);
        squeeze=action("squeeze",XR_ACTION_TYPE_FLOAT_INPUT);
        trigger=action("trigger",XR_ACTION_TYPE_FLOAT_INPUT);
        thumbstick=action("thumbstick",XR_ACTION_TYPE_VECTOR2F_INPUT);
        primary=action("primary",XR_ACTION_TYPE_BOOLEAN_INPUT);
        secondary=action("secondary",XR_ACTION_TYPE_BOOLEAN_INPUT);
        stickClick=action("stick_click",XR_ACTION_TYPE_BOOLEAN_INPUT);
        menuClick=action("pause",XR_ACTION_TYPE_BOOLEAN_INPUT,1);
        vibration=action("vibration",XR_ACTION_TYPE_VIBRATION_OUTPUT);
        suggest("/interaction_profiles/oculus/touch_controller",true);
        suggest("/interaction_profiles/khr/simple_controller",false);
        for(int i=0;i<2;++i){
            XrActionSpaceCreateInfo s{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            s.action=grip;s.subactionPath=hands[i];s.poseInActionSpace=identity();
            check(xrCreateActionSpace(session,&s,&controllers[i]),"grip space");
            s.action=aim;
            check(xrCreateActionSpace(session,&s,&pointers[i]),"aim space");
        }
        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attach.countActionSets=1;
        attach.actionSets=&set;
        check(xrAttachSessionActionSets(session,&attach),"attach actions");
        menuControls=true;
    }
    void start(){
        uint32_t n=0;
        check(xrEnumerateEnvironmentBlendModes(instance,system,stereo,0,&n,nullptr),"stereo HMD");
        std::vector<XrEnvironmentBlendMode> modes(n);
        check(xrEnumerateEnvironmentBlendModes(instance,system,stereo,n,&n,modes.data()),"blend modes");
        if(std::find(modes.begin(),modes.end(),opaque)==modes.end())fail("Opaque VR required");
        check(xrEnumerateViewConfigurationViews(instance,system,stereo,2,&n,eyes),"stereo sizes");
        if(n!=2)fail("Two eyes required");
        XrGraphicsRequirementsD3D11KHR req{XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR};
        check(xrGetD3D11GraphicsRequirementsKHR(instance,system,&req),"OpenXR GPU");
        gfx.create(&req);
        XrGraphicsBindingD3D11KHR b{XR_TYPE_GRAPHICS_BINDING_D3D11_KHR};b.device=gfx.device.p;
        XrSessionCreateInfo ci{XR_TYPE_SESSION_CREATE_INFO,&b};ci.systemId=system;
        check(xrCreateSession(instance,&ci,&session),"OpenXR session");
        XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
        space.poseInReferenceSpace=identity();space.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;
        check(xrCreateReferenceSpace(session,&space,&local),"local");
        space.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_VIEW;
        check(xrCreateReferenceSpace(session,&space,&view),"head");
        check(xrEnumerateSwapchainFormats(session,0,&n,nullptr),"XR formats");
        std::vector<int64_t> formats(n);
        check(xrEnumerateSwapchainFormats(session,n,&n,formats.data()),"XR formats");
        for(auto f:{DXGI_FORMAT_B8G8R8A8_UNORM_SRGB,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                    DXGI_FORMAT_B8G8R8A8_UNORM,DXGI_FORMAT_R8G8B8A8_UNORM}){
            if(std::find(formats.begin(),formats.end(),int64_t(f))!=formats.end()){format=f;break;}
        }
        if(format==DXGI_FORMAT_UNKNOWN)fail("No 8-bit XR swapchain");
        bind();
    }
    void events(){
        for(;;){
            XrEventDataBuffer data{XR_TYPE_EVENT_DATA_BUFFER};
            auto r=xrPollEvent(instance,&data);
            if(r==XR_EVENT_UNAVAILABLE)break;
            check(r,"events");
            if(data.type==XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING){quit=true;return;}
            if(data.type==XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING){
                auto& change=*reinterpret_cast<XrEventDataReferenceSpaceChangePending*>(&data);
                if(change.session==session&&change.referenceSpaceType==XR_REFERENCE_SPACE_TYPE_LOCAL){
                    resetOrigin=true;
                    resetAt=change.changeTime;
                }
            }
            if(data.type!=XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)continue;
            auto& e=*reinterpret_cast<XrEventDataSessionStateChanged*>(&data);
            if(e.session!=session)continue;
            focused=e.state==XR_SESSION_STATE_FOCUSED;
            switch(e.state){
                case XR_SESSION_STATE_READY:{
                    if(running||closing)break;
                    XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                    begin.primaryViewConfigurationType=stereo;
                    const auto status=xrBeginSession(session,&begin);
                    check(status,"begin session");
                    if(status==XR_SESSION_LOSS_PENDING){quit=true;return;}
                    pause=PauseStage::none;
                    running=true;
                    break;
                }
                case XR_SESSION_STATE_STOPPING:{
                    if(!running){if(closing)quit=true;return;}
                    const auto status=xrEndSession(session);
                    check(status,"end session");
                    running=false;
                    if(closing||status==XR_SESSION_LOSS_PENDING)quit=true;
                    else pause=PauseStage::pending;
                    return;
                }
                case XR_SESSION_STATE_EXITING:
                case XR_SESSION_STATE_LOSS_PENDING: quit=true;return;
                default:break;
            }
        }
    }
    Sample locate(XrSpace space,XrTime time,bool* tracked=nullptr)const{
        XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
        check(xrLocateSpace(space,local,time,&loc),"locate");
        const auto valid=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
        const auto live=valid|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
        if(tracked)*tracked=(loc.locationFlags&live)==live;
        if((loc.locationFlags&valid)!=valid)return {};
        return sample(loc.pose);
    }
    bool click(XrAction action,int i,bool* live=nullptr)const{
        if(!action){if(live)*live=false;return false;}
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action=action;info.subactionPath=hands[i];
        XrActionStateBoolean value{XR_TYPE_ACTION_STATE_BOOLEAN};
        auto result=xrGetActionStateBoolean(session,&info,&value);
        check(result,"face button");
        if(live)*live=result==XR_SUCCESS&&value.isActive;
        return result==XR_SUCCESS&&value.isActive&&value.currentState;
    }
    float button(XrAction action,int i,bool* active=nullptr)const{
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action=action;info.subactionPath=hands[i];
        XrActionStateFloat value{XR_TYPE_ACTION_STATE_FLOAT};
        auto result=xrGetActionStateFloat(session,&info,&value);
        check(result,"button");
        if(active)*active=result==XR_SUCCESS&&value.isActive&&std::isfinite(value.currentState);
        return value.isActive?std::clamp(value.currentState,0.f,1.f):0.f;
    }
    Sample pose(XrAction action,XrSpace space,int i,XrTime time,bool* tracked=nullptr)const{
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action=action;info.subactionPath=hands[i];
        XrActionStatePose state{XR_TYPE_ACTION_STATE_POSE};
        check(xrGetActionStatePose(session,&info,&state),"pose");
        if(!state.isActive){if(tracked)*tracked=false;return {};}
        return locate(space,time,tracked);
    }
    bool stick(int i,XrVector2f& out)const{
        XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
        info.action=thumbstick;info.subactionPath=hands[i];
        XrActionStateVector2f value{XR_TYPE_ACTION_STATE_VECTOR2F};
        const auto result=xrGetActionStateVector2f(session,&info,&value);
        check(result,"thumbstick");
        if(result!=XR_SUCCESS||!value.isActive||!std::isfinite(value.currentState.x)||
           !std::isfinite(value.currentState.y))return false;
        out=value.currentState;
        return true;
    }
    struct Input {
        Frame frame;
        Sample raw[2]{},aim[2]{};
        float squeeze[2]{},trigger[2]{};
        XrVector2f sticks[2]{};
        bool sticksActive=false,game=false,armsActive=false,rightOnly=false,recenter=false;
        unsigned face=0;
        bool stickClick[2]{},stickLive[2]{};
        bool menu=false,menuActive=false,menuInput=false;
        unsigned uiFace=0,uiActive=0;
        // Host-local, only filled after the game confirms its Intranet.
        bool tabs=false;
        int tabDirection=0;
        uint32_t tabSeq=0;
    };
    Input input(XrTime time,bool theater,Calibration cal,bool gameControls=false)const{
        Input out;
        out.game=gameControls;
        bool headTracked=false,handTracked[2]{},gripLive[2]{},triggerLive[2]{},synced=false;
        if(focused){
            XrActiveActionSet active{set,XR_NULL_PATH};
            XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};sync.countActiveActionSets=1;sync.activeActionSets=&active;
            auto r=xrSyncActions(session,&sync);
            check(r,"sync");
            synced=r==XR_SUCCESS;
            if(synced)for(int i=0;i<2;++i){
                out.squeeze[i]=button(squeeze,i,&gripLive[i]);
                if(theater)continue;
                out.trigger[i]=button(trigger,i,&triggerLive[i]);
                out.raw[i]=pose(grip,controllers[i],i,time,&handTracked[i]);
                out.aim[i]=pose(aim,pointers[i],i,time);
            }
        }
        auto h=locate(view,time,&headTracked);
        // Aim needs a tracked hand. Locomotion uses head tracking and
        // synchronized axes only. Never convert a cached VALID controller
        // pose to a live hand when its TRACKED bits have gone away.
        out.menuInput=gameControls&&!theater&&headTracked&&synced;
        if(out.menuInput){
            for(int i=0;i<2;++i){
                out.stickLive[i]=stick(i,out.sticks[i]);
                out.stickClick[i]=click(stickClick,i);
                bool a=false,b=false;
                const int shift=i?0:2;
                if(click(primary,i,&a))out.uiFace|=1u<<shift;
                if(click(secondary,i,&b))out.uiFace|=2u<<shift;
                if(a)out.uiActive|=1u<<shift;
                if(b)out.uiActive|=2u<<shift;
            }
            out.menu=click(menuClick,0,&out.menuActive);
        }
        out.sticksActive=out.menuInput&&(out.stickLive[0]||out.stickLive[1]);
        out.rightOnly=out.menuInput&&handTracked[1]&&!handTracked[0]&&gripLive[1]&&triggerLive[1];
        out.armsActive=gameControls&&headTracked&&handTracked[0]&&handTracked[1]
            &&gripLive[0]&&gripLive[1]&&triggerLive[0]&&triggerLive[1];
        if(out.armsActive||out.rightOnly){
            out.face=out.uiFace&(out.rightOnly?3u:15u);
            out.recenter=out.stickClick[0]&&out.stickClick[1];
        }
        if(gameControls&&!previewHands)for(int i=0;i<2;++i){
            if(!headTracked||!handTracked[i]){
                out.raw[i]=out.aim[i]={};
                out.squeeze[i]=out.trigger[i]=0;
            }
        }
        out.frame=track(h,out.raw[0],out.raw[1],toUE(h.pose).p,0,cal.pitchDeg,cal.rollDeg);
        return out;
    }
};
#undef RCVR_XR_FUNCS
}
