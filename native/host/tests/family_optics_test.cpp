// Standalone CPU geometry checks. No XR runtime or graphics device.
#include "../family_optics.hpp"
#include <cstdlib>

namespace {
using namespace host;
using Model=FamilyOptics::Model;
void require(bool ok,int line){
    if(!ok){std::fprintf(stderr,"FAIL family optics at %d\n",line);std::exit(1);}
}
#define CHECK(expr) require((expr),__LINE__)
bool close(double a,double b){return std::abs(a-b)<2e-6;}

void geometry(double pitch,double yaw,double roll){
    RigInput raw;
    raw.predictedNs=raw.controllerNs=250000;
    const Pose original={{32.,-11.,147.},detail::spin({0,0,1},yaw)*detail::spin({0,1,0},-pitch)*
                                         detail::spin({1,0,0},-roll)};
    raw.head={toXR(original),true};
    RigOrigin origin{yawAnchor({6.,-9.,135.},32.),true};
    XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
    for(int i=0;i<2;++i){
        // Simulate a runtime whose physical IPD, cant and FOV differ from UE.
        const Pose eye=compose(raw.head.pose,{{i?.037:-.037,.003,0.},detail::spin({0,1,0},i?.07:-.07)});
        raw.eyes[i]={{eye,true},{-.87,.68,.72,-.83},raw.predictedNs};
        views[i].pose=xrPose(eye);
    }
    auto rig=buildRig(raw,origin,2112,2304);
    CHECK(rig.valid);
    const auto relativeHead=relative(origin.center,original);
    CHECK(FamilyOptics::prepare(Model::rogueCity,raw,rig,views));
    CHECK(rig.fovDeg==100);
    for(int i=0;i<2;++i){
        const auto local=relative(raw.head.pose,sample(views[i].pose).pose);
        CHECK(close(local.p.x,i?.032:-.032)&&close(local.p.y,0)&&close(local.p.z,0));
        CHECK(close(local.q.w,1)&&close(local.q.x,0)&&close(local.q.y,0)&&close(local.q.z,0));
        const auto& c=rig.eyes[i];
        const Vec3 delta={c.x-rig.head.x,c.y-rig.head.y,c.z-rig.head.z};
        CHECK(length(delta-rotate(relativeHead.q,{0,i?3.2:-3.2,0}))<1e-6);
        CHECK(c.pitch==rig.head.pitch&&c.yaw==rig.head.yaw&&c.roll==rig.head.roll);
        CHECK(views[i].type==XR_TYPE_VIEW&&rig.uv[i].u0==0&&rig.uv[i].v0==.026&&
              rig.uv[i].u1==1&&rig.uv[i].v1==1);
    }
    raw.head.valid=false;
    CHECK(!FamilyOptics::prepare(Model::unfinishedBusiness,raw,rig,views)&&rig.fovDeg==100);
    raw.head.valid=true;
    CHECK(FamilyOptics::prepare(Model::unfinishedBusiness,raw,rig,views)&&rig.fovDeg==90);
    raw.predictedNs++;
    CHECK(!FamilyOptics::prepare(Model::rogueCity,raw,rig,views)&&rig.fovDeg==90);
}
void scriptedAction(){
    FamilyActionPose action;
    const Pose origin={{.17,1.52,-.72},detail::spin({0,1,0},detail::radians(173.))};
    auto turn=[&](double angle,bool negate=false){
        const Pose head=compose(origin,{{.08*angle/45.,0,0},detail::spin({0,1,0},detail::radians(angle))});
        PairInfo p;
        p.seq=37;p.predicted=1289;
        for(int i=0;i<2;++i){
            auto eye=compose(head,{{i?.032:-.032,0,0},{}});
            if(negate)eye.q={-eye.q.x,-eye.q.y,-eye.q.z,-eye.q.w};
            p.eyes[i].pose=xrPose(eye);
            p.eyes[i].fov={-.78f,.78f,.80f,-.89f};
        }
        bool entering=!action.active;
        action.apply(p);
        CHECK(p.seq==37&&p.predicted==1289&&action.active);
        const auto l=sample(p.eyes[0].pose).pose,r=sample(p.eyes[1].pose).pose;
        CHECK(close(length(l.p-r.p),.064)&&close(dot(l.q,r.q),1.));
        CHECK(length((l.p+r.p)*.5-(entering?head:origin).p)<2e-6);
        CHECK(length(r.p-l.p-rotate(l.q,{.064,0,0}))<2e-6);
        for(const auto& eye:p.eyes)
            CHECK(eye.fov.angleLeft==-.78f&&eye.fov.angleRight==.78f&&
                  eye.fov.angleUp==.80f&&eye.fov.angleDown==-.89f);
        const auto q=conjugate(origin.q)*l.q;
        return detail::wrap(detail::degrees(2*std::atan2(q.y,q.w)));
    };
    CHECK(std::abs(turn(0))<.001);
    CHECK(std::abs(turn(3))<.001&&std::abs(turn(-3,true))<.001);
    CHECK(turn(40)>32&&turn(40,true)<36);
    CHECK(turn(-40)<-32&&turn(-40,true)>-36);
    CHECK(turn(179.99)>179.98&&turn(-179.99)<-179.98);
    CHECK(std::abs(turn(0))<.001);
    action={};
    CHECK(std::abs(turn(41)-41.)<.001);
    std::puts("PASS Family first-person action: fixed origin, bounded turns, IPD, quaternion seam, reset");
}
void projection(Model model,unsigned width,unsigned height){
    XrRect2Di rect[2];
    for(int i=0;i<2;++i)rect[i]=cropEye(i,2*width,height,{0,.026,1,1});
    PairInfo p{};
    p.eyes[0].pose=identity();
    p.eyes[0].pose.position.x=-.032f;
    p.seq=37;p.predicted=1289;
    const double tx=model==Model::rogueCity?1.19175359259421:1.;
    const double ty=model==Model::rogueCity?tx*.75:model==Model::unfinishedFixedY?1.125:double(height)/width;
    CHECK(FamilyOptics::crop(model,p,2*width,height,rect));
    for(const auto& e:p.eyes){
        CHECK(close(std::tan(e.fov.angleLeft),-tx)&&close(std::tan(e.fov.angleRight),tx));
        CHECK(close(std::tan(e.fov.angleDown),-ty));
        CHECK(close(std::tan(e.fov.angleUp),ty*(1-2*std::round(height*.026)/height)));
        CHECK(e.fov.angleUp< -e.fov.angleDown);
    }
    CHECK(p.seq==37&&p.predicted==1289&&p.eyes[0].pose.position.x==-.032f);
    // Independent asymmetric edge crops preserve a ray's original UV.
    rect[0].offset.x+=15;rect[0].extent.width-=34;
    rect[1].offset.y+=7;rect[1].extent.height-=43;
    CHECK(FamilyOptics::crop(model,p,2*width,height,rect));
    for(int i=0;i<2;++i){
        const auto& r=rect[i];
        const auto& f=p.eyes[i].fov;
        const double l=std::tan(f.angleLeft),u=std::tan(f.angleUp);
        const double x=r.offset.x+r.extent.width*(.29-l)/(std::tan(f.angleRight)-l);
        const double y=r.offset.y+r.extent.height*(u-.31)/(u-std::tan(f.angleDown));
        CHECK(std::abs(x-width*(i+.5+.145/tx))<.001);
        CHECK(std::abs(y-height*(.5-.155/ty))<.001);
    }
    // Reject malformed texture, metadata or eye boundaries atomically.
    CHECK(!FamilyOptics::crop(model,p,2*width+1,height,rect));
    const float prior=p.eyes[0].fov.angleRight;
    rect[0].extent.width--;
    rect[1].offset.x--;
    CHECK(!FamilyOptics::crop(model,p,2*width,height,rect));
    CHECK(prior==p.eyes[0].fov.angleRight);
    rect[1].offset.x++;rect[1].offset.y=1;
    CHECK(!FamilyOptics::crop(model,p,2*width,height,rect));
}
}

int main(){
    {
        std::array<uint32_t,5184> row{};
        const auto band=marker::strip(5184,1944);
        for(unsigned id=0;id<256;++id){
            const unsigned word=0xb20000u|(id<<8)|(255u-id);
            for(int i=0;i<24;++i){
                auto pos=864+marker::col(3456,i);
                CHECK(pos-1>=band.left&&pos+1<band.right);
                for(int d=-1;d<=1;++d)row[pos+d]=(word>>(23-i))&1u?0x00ffffff:0;
            }
            CHECK(marker::readFamily(row.data(),5184,1944)==int(id));
            CHECK(marker::readFamily(row.data(),5184,2916)<0);
            row[864+marker::col(3456,23)]^=0xffffff;
            row[865+marker::col(3456,23)]^=0xffffff;
            CHECK(marker::readFamily(row.data(),5184,1944)<0);
        }
    }
    scriptedAction();
    geometry(0,0,0);
    geometry(.42,-1.23,.54);
    geometry(-.78,2.4,-1.05);
    geometry(rcvr::detail::pi/2,.83,-.35);
    for(const auto model:{Model::rogueCity,Model::unfinishedBusiness,Model::unfinishedFixedY}){
        projection(model,2112,2304);
        projection(model,640,720);
        projection(model,1457,1083);
    }
    std::puts("PASS family stereo head poses, IPD, pixel-edge crop, FOV and rejection");
}
