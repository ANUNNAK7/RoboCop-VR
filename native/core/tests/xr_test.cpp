// Offline Windows host contract test. No loader, device, game or session.
// Exercise the real session/input methods and CPU-only lab geometry.
#include "../../host/openxr.hpp"
#include "../../host/lab.hpp"
#include <cstdlib>

namespace {
[[noreturn]] void stop(const char* expression,int line) {
    std::fprintf(stderr,"FAIL XR at line %d: %s\n",line,expression);
    std::exit(1);
}
#define REQUIRE(e) do {if (!(e)) stop(#e,__LINE__);} while(false)
constexpr XrSpaceLocationFlags validPose=XR_SPACE_LOCATION_POSITION_VALID_BIT |
                                            XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;

struct Runtime {
    static inline Runtime* active=nullptr;
    host::XR xr;
    std::array<int,14> tokens{}; // opaque handles, never dereferenced
    std::vector<XrEventDataBuffer> events;
    int begins=0,ends=0,syncs=0,reads=0,queries=0;
    int locates[5]{};
    XrTime predicted=0;
    XrResult syncResult=XR_SUCCESS,locateResult=XR_SUCCESS;
    XrSpaceLocationFlags flags[5]{validPose,validPose,validPose,validPose,validPose};
    XrSpace inactive{};
    XrAction disabled{};
    XrSession other{};

    template<class T> T token(int i) {return reinterpret_cast<T>(&tokens[i]);}
    Runtime() {
        REQUIRE(!active);
        active=this;
        xr.instance=token<XrInstance>(0);
        xr.session=token<XrSession>(1);
        xr.set=token<XrActionSet>(2);
        xr.local=token<XrSpace>(3);
        xr.view=token<XrSpace>(4);
        xr.controllers[0]=token<XrSpace>(5);
        xr.controllers[1]=token<XrSpace>(6);
        xr.pointers[0]=token<XrSpace>(7);
        xr.pointers[1]=token<XrSpace>(8);
        xr.grip=token<XrAction>(9);
        xr.aim=token<XrAction>(10);
        xr.squeeze=token<XrAction>(11);
        xr.trigger=token<XrAction>(12);
        other=token<XrSession>(13);
        xr.hands[0]=7;
        xr.hands[1]=9;
        xr.xrPollEvent=poll;
        xr.xrBeginSession=begin;
        xr.xrEndSession=end;
        xr.xrSyncActions=sync;
        xr.xrLocateSpace=locate;
        xr.xrGetActionStatePose=pose;
        xr.xrGetActionStateFloat=button;
    }
    ~Runtime() {
        // The production destructor must never release our in-memory handles.
        xr.controllers[0]=xr.controllers[1]=xr.pointers[0]=xr.pointers[1]={};
        xr.local=xr.view={};
        xr.grip=xr.aim=xr.trigger=xr.squeeze={};
        xr.hands[0]=xr.hands[1]=XR_NULL_PATH;
        xr.set={};
        xr.session={};
        xr.instance={};
        other={};
        active=nullptr;
    }
    void state(XrSessionState state,bool foreign=false) {
        XrEventDataSessionStateChanged event{};
        event.type=XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED;
        event.session=foreign?other:xr.session;
        event.state=state;
        events.emplace_back();
        std::memcpy(&events.back(),&event,sizeof(event));
    }
    void event(XrStructureType type) {
        events.emplace_back();
        events.back().type=type;
    }
    void next() {
        // Non-round, nanosecond-scale value detects truncating to 32 bits.
        predicted+=123456789123LL;
        syncs=reads=queries=0;
        for (auto& n:locates) n=0;
    }
    static XrResult XRAPI_CALL poll(XrInstance instance,XrEventDataBuffer* buffer) {
        auto& self=*active;
        REQUIRE(instance==self.xr.instance && buffer->type==XR_TYPE_EVENT_DATA_BUFFER);
        if (self.events.empty()) return XR_EVENT_UNAVAILABLE;
        *buffer=self.events.front();
        self.events.erase(self.events.begin());
        return XR_SUCCESS;
    }
    static XrResult XRAPI_CALL begin(XrSession session,const XrSessionBeginInfo* info) {
        REQUIRE(session==active->xr.session && info->type==XR_TYPE_SESSION_BEGIN_INFO);
        REQUIRE(info->primaryViewConfigurationType==XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO);
        ++active->begins;
        return XR_SUCCESS;
    }
    static XrResult XRAPI_CALL end(XrSession session) {
        REQUIRE(session==active->xr.session);
        ++active->ends;
        return XR_SUCCESS;
    }
    static XrResult XRAPI_CALL sync(XrSession session,const XrActionsSyncInfo* info) {
        REQUIRE(session==active->xr.session && info->type==XR_TYPE_ACTIONS_SYNC_INFO);
        REQUIRE(info->countActiveActionSets==1 && info->activeActionSets);
        REQUIRE(info->activeActionSets[0].actionSet==active->xr.set);
        REQUIRE(info->activeActionSets[0].subactionPath==XR_NULL_PATH);
        ++active->syncs;
        return active->syncResult;
    }
    static int hand(XrSession session,const XrActionStateGetInfo* info) {
        REQUIRE(active->syncs==1 && active->syncResult==XR_SUCCESS);
        REQUIRE(session==active->xr.session && info->type==XR_TYPE_ACTION_STATE_GET_INFO);
        for (int i=0;i<2;++i) if (info->subactionPath==active->xr.hands[i]) return i;
        stop("unknown subaction",__LINE__);
    }
    static XrResult XRAPI_CALL pose(XrSession session,const XrActionStateGetInfo* info,
                                   XrActionStatePose* state) {
        const auto& xr=active->xr;
        const int i=hand(session,info);
        REQUIRE(state->type==XR_TYPE_ACTION_STATE_POSE);
        REQUIRE(info->action==xr.grip || info->action==xr.aim);
        const auto space=info->action==xr.grip?xr.controllers[i]:xr.pointers[i];
        state->isActive=space==active->inactive?XR_FALSE:XR_TRUE;
        ++active->queries;
        return XR_SUCCESS;
    }
    static XrResult XRAPI_CALL button(XrSession session,const XrActionStateGetInfo* info,
                                     XrActionStateFloat* state) {
        const auto& xr=active->xr;
        const int i=hand(session,info);
        REQUIRE(state->type==XR_TYPE_ACTION_STATE_FLOAT);
        REQUIRE(info->action==xr.trigger || info->action==xr.squeeze);
        state->isActive=info->action==active->disabled?XR_FALSE:XR_TRUE;
        state->currentState=info->action==xr.trigger?(i?.875f:.125f):(i?1.05f:-.01f);
        ++active->reads;
        return XR_SUCCESS;
    }
    static XrResult XRAPI_CALL locate(XrSpace space,XrSpace base,XrTime time,XrSpaceLocation* loc) {
        auto& self=*active;
        REQUIRE(loc->type==XR_TYPE_SPACE_LOCATION && base==self.xr.local && time==self.predicted);
        for (int i=0;i<5;++i) if (space==self.token<XrSpace>(4+i)) {
            ++self.locates[i];
            loc->locationFlags=self.flags[i];
            loc->pose=host::identity();
            if (!i) loc->pose.position={0,1.625f,0};
            else if (i<=2) loc->pose.position={i%2?-.25f:.25f,1.375f,-.5f};
            else loc->pose.position={0,1.665f,-.75f}; // right ray at centre target
            return self.locateResult;
        }
        stop("unknown space",__LINE__);
    }
};

void checkHeadOnly(const Runtime& r,const host::XR::Input& input) {
    REQUIRE(input.frame.head.valid && !input.frame.left.valid && !input.frame.right.valid);
    REQUIRE(!r.queries && r.locates[0]==1);
    for (int i=1;i<5;++i) REQUIRE(!r.locates[i]);
    for (int i=0;i<2;++i) REQUIRE(!input.raw[i].valid && !input.aim[i].valid && input.trigger[i]==0);
}

void checkSession() {
    Runtime r;
    auto& xr=r.xr;
    xr.events();
    REQUIRE(!xr.running && !xr.focused && !xr.quit);
    r.state(XR_SESSION_STATE_READY,true);
    r.state(XR_SESSION_STATE_READY);
    r.state(XR_SESSION_STATE_SYNCHRONIZED);
    r.state(XR_SESSION_STATE_VISIBLE);
    xr.events();
    REQUIRE(r.begins==1 && xr.running && !xr.focused && !xr.quit);
    r.next();
    auto input=xr.input(r.predicted,false,{});
    checkHeadOnly(r,input);
    REQUIRE(!r.syncs && !r.reads);

    r.state(XR_SESSION_STATE_FOCUSED);
    r.state(XR_SESSION_STATE_STOPPING,true);
    xr.events();
    REQUIRE(xr.running && xr.focused && !xr.quit && !r.ends);
    r.next();
    input=xr.input(r.predicted,false,{0,0});
    REQUIRE(r.syncs==1 && r.reads==4 && r.queries==4);
    for (int n:r.locates) REQUIRE(n==1);
    REQUIRE(input.trigger[0]==.125f && input.trigger[1]==.875f);
    REQUIRE(input.squeeze[0]==0 && input.squeeze[1]==1);
    REQUIRE(input.raw[0].valid && input.raw[1].valid && input.aim[0].valid && input.aim[1].valid);
    REQUIRE(input.aim[0].pose.p.z==-.75 && input.raw[1].pose.p.z==-.5);
    REQUIRE(input.frame.head.valid && input.frame.left.valid && input.frame.right.valid);
    REQUIRE(input.frame.head.pose.p.z==162.5 && input.frame.right.pose.p.x==50);
    REQUIRE(input.frame.left.pose.p.y==-25 && input.frame.right.pose.p.y==25);
    REQUIRE(input.frame.left.pose.q.w==1);

    r.next();
    input=xr.input(r.predicted,true,{});
    checkHeadOnly(r,input);
    REQUIRE(r.syncs==1 && r.reads==2 && input.squeeze[1]==1);
    r.next();
    r.syncResult=XR_SESSION_NOT_FOCUSED;
    input=xr.input(r.predicted,false,{});
    checkHeadOnly(r,input);
    REQUIRE(r.syncs==1 && !r.reads && input.squeeze[1]==0);
    r.syncResult=XR_SUCCESS;

    r.next();
    r.inactive=xr.controllers[0];
    r.disabled=xr.trigger;
    r.flags[4]=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    input=xr.input(r.predicted,false,{});
    REQUIRE(!r.locates[1] && !input.frame.left.valid && input.frame.right.valid);
    REQUIRE(input.aim[0].valid && !input.aim[1].valid);
    REQUIRE(input.trigger[0]==0 && input.trigger[1]==0);
    REQUIRE(input.frame.right.pose.q.y>.34 && input.frame.right.pose.q.y<.35);

    r.next();
    r.inactive={};
    r.flags[0]=XR_SPACE_LOCATION_POSITION_VALID_BIT;
    input=xr.input(r.predicted,false,{});
    REQUIRE(!input.frame.head.valid && !input.frame.left.valid && !input.frame.right.valid);
    r.flags[0]=validPose;
    r.next();
    r.locateResult=XR_ERROR_TIME_INVALID;
    bool caught=false;
    try {xr.locate(xr.view,r.predicted);}
    catch (const std::runtime_error&) {caught=true;}
    REQUIRE(caught);
    r.locateResult=XR_SUCCESS;

    r.event(XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING);
    xr.events();
    REQUIRE(!xr.resetOrigin); // other session
    r.event(XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING);
    auto& change=*reinterpret_cast<XrEventDataReferenceSpaceChangePending*>(&r.events.back());
    change.session=xr.session;change.referenceSpaceType=XR_REFERENCE_SPACE_TYPE_LOCAL;
    change.changeTime=r.predicted+200;
    r.state(XR_SESSION_STATE_VISIBLE);
    xr.events();
    REQUIRE(xr.resetOrigin && !xr.focused && xr.running);
    REQUIRE(!xr.resetDue(r.predicted+199));
    REQUIRE(xr.resetDue(r.predicted+200));
    REQUIRE(!xr.resetDue(r.predicted+201));
    r.next();
    input=xr.input(r.predicted,false,{});
    checkHeadOnly(r,input);
    REQUIRE(!r.syncs && !r.reads && input.squeeze[1]==0);
    r.state(XR_SESSION_STATE_STOPPING);
    xr.events();
    REQUIRE(!xr.running && !xr.quit && !xr.focused && r.ends==1);
    REQUIRE(xr.parkOnce() && !xr.parkOnce());
    r.state(XR_SESSION_STATE_IDLE);
    r.state(XR_SESSION_STATE_READY);
    r.state(XR_SESSION_STATE_FOCUSED);
    xr.events();
    REQUIRE(xr.running && !xr.quit && xr.focused && r.begins==2);
    xr.closing=true;
    r.state(XR_SESSION_STATE_STOPPING);
    xr.events();
    REQUIRE(!xr.running && xr.quit && !xr.focused && r.ends==2 && !xr.parkOnce());
}

void checkExits() {
    for (auto state:{XR_SESSION_STATE_EXITING,XR_SESSION_STATE_LOSS_PENDING}) {
        Runtime r;
        r.state(state);
        r.xr.events();
        REQUIRE(r.xr.quit && !r.ends);
    }
    Runtime r;
    r.event(XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING);
    r.xr.events();
    REQUIRE(r.xr.quit && !r.ends);
}

void checkLab() {
    Runtime r;
    r.state(XR_SESSION_STATE_READY);
    r.state(XR_SESSION_STATE_FOCUSED);
    r.xr.events();
    host::Lab lab;
    lab.make();
    REQUIRE(!lab.scene.v.empty() && lab.hits==0);
    const rcvr::Pose base{{0,0,162.5},{}};
    const auto frame=[&]() {
        r.next();
        auto input=r.xr.input(r.predicted,false,{0,0});
        lab.draw(input,base,1./90);
        for (const auto& v:lab.body.v) {
            REQUIRE(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z));
        }
    };
    frame();
    REQUIRE(lab.last[0].valid && lab.last[1].valid);
    REQUIRE(rcvr::length(lab.last[1].hand.p-rcvr::Vec3{46,25,-25})<.001);
    REQUIRE(lab.hits==0); // Held before input was active.
    r.disabled=r.xr.trigger;
    frame();
    r.disabled={};
    frame();
    REQUIRE(lab.hits==1 && lab.pulse[1]>0);
    const auto twoHands=lab.body.v.size();
    frame();
    REQUIRE(lab.hits==1); // a held trigger must not repeat
    r.disabled=r.xr.trigger;
    r.inactive=r.xr.controllers[0];
    frame();
    REQUIRE(!lab.last[0].valid && lab.last[1].valid && lab.body.v.size()<twoHands);
    r.disabled={};
    r.inactive={};
    frame();
    REQUIRE(lab.hits==2 && lab.last[0].valid);
    r.state(XR_SESSION_STATE_VISIBLE);
    r.xr.events();
    frame();
    REQUIRE(!lab.last[0].valid && !lab.last[1].valid && lab.hits==2);
    r.state(XR_SESSION_STATE_FOCUSED);
    r.xr.events();
    frame();
    REQUIRE(lab.hits==2);
}
} // namespace

int main() {
    checkSession();
    checkExits();
    checkLab();
    std::puts("PASS XR mock: events, focus, grip/aim, action sync, shared time, invalid poses, recenter, shutdown, lab arms and hits");
}
