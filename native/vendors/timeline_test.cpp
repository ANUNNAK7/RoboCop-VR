#include "timeline.hpp"
#include <cstdio>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
using namespace rcvr::fg;
using K=Selection::Kind;
constexpr XrDuration t=13888889;
TimedViews view(unsigned id,XrTime tick){
    TimedViews v{1,id,tick};
    for(int i=0;i<2;++i){
        auto& e=v.eye[i];e.type=XR_TYPE_VIEW;e.pose.orientation.w=id%2?1.f:-1.f;
        e.pose.position={i?.032f:-.032f,0,id*.001f};
        e.fov={-.85f,.85f,.8f,-.8f};
    }
    return v;
}

// UB Murphy. The measured pose IDs were 120,121,123 for consecutive
// renders 7,8,9 (ub_tracepack.txt and ubrawpack-ReShade.log). Pose 124
// supplies a hypothetical next render. GPU completion and XR ticks are
// simulated, so this is a policy test, not a measured frame-rate result.
static void murphyGap(){
    auto capture=[](uint64_t source,XrTime sample,float left,float right,float y,float z,float qy,float qw){
        TimedViews v{1,source,sample};
        for(unsigned i=0;i<2;++i){
            auto& e=v.eye[i];
            e.type=XR_TYPE_VIEW;e.pose.orientation={0,qy,0,qw};
            e.pose.position={i?right:left,y,i?-z:z};
            e.fov={i?-.81f:-.72f,i?.72f:.81f,.71f,-.78f};
        }
        return v;
    };
    const auto warm=capture(7,126988465843700,.00978891738f,.0697391778f,-.0149208577f,.0112023083f,.177872494f,.984053552f);
    const auto a=capture(8,126988479836200,.00935339183f,.0692724138f,-.0151775582f,.011244013f,.178557202f,.983929515f);
    const auto b=capture(9,126988507382000,.00842864998f,.0682889745f,-.0156600121f,.0113219032f,.179836690f,.983696461f);
    const auto c=capture(10,126988521470900,.00793983601f,.0677727386f,-.0158854406f,.0113580786f,.180431291f,.983587563f);
    assert(b.sample-a.sample==27545800&&t==13888889);
    const XrTime first=a.sample+2*t,due=first+2*t;
    auto real=[](const Selection& s,const TimedViews& expected){
        assert(s.kind==K::real&&s.views.generation==expected.generation&&
               s.views.source==expected.source&&s.views.sample==expected.sample);
        for(unsigned i=0;i<2;++i)
            assert(s.views.eye[i].pose.position.x==expected.eye[i].pose.position.x);
    };
    Timeline start;
    real(start.choose(first-t,t,&warm,1,7),warm);
    real(start.choose(first,t,&a,1,8),a);
    assert(start.choose(first+t,t,nullptr,0,0).kind==K::noChange);

    auto onTime=start;
    auto mid=onTime.choose(due,t,&b,1,9);
    assert(mid.kind==K::intermediate&&mid.views.generation==1&&mid.views.source==9);
    // The true midpoint differs from the unrendered pose 122 at 126988493851900.
    assert(mid.views.sample==126988493609100);
    for(unsigned i=0;i<2;++i){
        const auto& eye=mid.views.eye[i];
        assert(std::abs(eye.pose.position.x-(i?.06878069415f:.008891020905f))<1.e-7f);
        assert(std::abs(eye.pose.position.y+.01541878515f)<1.e-7f);
        assert(std::abs(eye.pose.position.z-(i?-.0112829581f:.0112829581f))<1.e-7f);
        assert(std::abs(eye.pose.orientation.y-.179196987f)<1.e-6f);
        assert(std::abs(eye.pose.orientation.w-.983813214f)<1.e-6f);
        assert(eye.fov.angleLeft==b.eye[i].fov.angleLeft&&eye.fov.angleRight==b.eye[i].fov.angleRight);
    }
    auto noNewer=onTime;
    real(noNewer.choose(due+t,t,nullptr,1,9),b);
    assert(noNewer.choose(due+2*t,t,nullptr,1,9).kind==K::noChange);
    auto newer=onTime;
    real(newer.choose(due+t,t,&c,1,9),c);
    assert(newer.choose(due+2*t,t,&b,1,9).kind==K::noChange);

    // The vendor missed its deadline. Source 9 is already shown as real,
    // so the late midpoint cannot displace source 10 or fill an idle tick.
    auto late=start;
    real(late.choose(due,t,&b,0,0),b);
    auto idle=late;
    assert(idle.choose(due+t,t,nullptr,1,9).kind==K::noChange);
    real(late.choose(due+t,t,&c,1,9),c);
    assert(late.choose(due+2*t,t,&b,1,9).kind==K::noChange);
    auto missedTick=start;
    assert(missedTick.choose(due,t,nullptr,0,0).kind==K::noChange);
    real(missedTick.choose(due+t,t,&b,1,9),b);

    // Neither a matching ordinal from another generation nor the held
    // endpoint of the old chain can satisfy the new chain.
    auto staleReady=start;
    real(staleReady.choose(due,t,&b,2,9),b);
    auto resized=onTime;
    auto fresh=c;fresh.generation=2;fresh.source=1;
    real(resized.choose(due+t,t,&fresh,1,9),fresh);
    assert(resized.choose(due+2*t,t,nullptr,1,9).kind==K::noChange);
    std::puts("Murphy CPU: sources 8->9, poses 121->123, 27545800 ns at 72 Hz, midpoint, late result, newer real, resize OK");
}
int main(){
    murphyGap();
    Timeline path;
    unsigned real=0,generated=0;
    for(unsigned i=1;i<=360;++i){
        auto v=view(i,(2*i)*t);
        auto s=path.choose((2*i+2)*t,t,&v,1,i);
        if(i==1){assert(s.kind==K::real);++real;continue;}
        assert(s.kind==K::intermediate&&s.views.sample==(2*i-1)*t);
        assert(std::abs(s.views.eye[1].pose.position.z-(i-.5f)*.001f)<.0001f);
        assert(std::abs(s.views.eye[0].pose.orientation.w)==1.f);
        ++generated;
        auto r=path.choose((2*i+3)*t,t,nullptr,1,i);
        assert(r.kind==K::real&&r.views.sample==v.sample);++real;
    }
    for(unsigned test=0;test<11;++test){
        path.reset();
        auto a=view(1,2*t),b=view(2,4*t);
        assert(path.choose(4*t,t,&a,0,0).kind==K::real);
        switch(test){
            case 0:b.eye[1].pose.position.z+=.1f;break;
            case 1:b.eye[0].pose.orientation.x=.2f;break;
            case 2:b.eye[0].fov.angleUp=.25f;break;
            case 3:b.generation=3;break;
            case 4:b.source=4;break;
            case 5:b.sample=3*t;break;
            default:break;
        }
        auto s=path.choose(6*t,t,&b,1,test==6?1:2,test!=7,test==8);
        if(test<9){assert(s.kind==(test==7?K::noChange:K::real));continue;}
        assert(s.kind==K::intermediate);
        auto c=view(3,6*t);
        if(test==9)assert(path.choose(7*t,t,&c,1,3).views.source==3);
        else assert(path.choose(7*t,t,nullptr,1,2,false).kind==K::noChange);
    }
    path.reset();
    for(unsigned i=1;i<=720;++i){
        auto v=view(i,i*t);assert(path.choose((i+2)*t,t,&v,1,i).kind==K::real);
    }
    std::printf("XR timeline CPU: real=%u intermediate=%u, 11 discontinuity cases, native 72 Hz unchanged\n",real,generated);
}
