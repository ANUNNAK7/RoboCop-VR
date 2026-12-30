#include "../stereo.hpp"
#include <cstdio>
#include <cstdlib>

using namespace rcvr;
#define REQUIRE(c) do{if(!(c)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c);std::exit(1);}}while(false)
constexpr Vec3 up{0,0,1},right{0,1,0};
bool nearEq(double a,double b){return std::abs(a-b)<1.e-7;}
bool same(Vec3 a,Vec3 b){return length(a-b)<1.e-7;}
void checkProjection(Projection p,Fov f){
    double m[4][4];
    REQUIRE(p.matrix(4,m));
    REQUIRE(!p.matrix(0,m));
    for(auto z:{4.,50.,50000.}){
        for(int i=0;i<4;++i){
            const auto x=std::tan(i&1?f.right:f.left)*z,y=std::tan(i&2?f.up:f.down)*z;
            const auto w=z*m[2][3];
            REQUIRE(nearEq((x*m[0][0]+z*m[2][0])/w,i&1?1.:-1.));
            REQUIRE(nearEq((y*m[1][1]+z*m[2][1])/w,i&2?1.:-1.));
            REQUIRE(nearEq((z*m[2][2]+m[3][2])/w,4/z));
        }
    }
}
int main(){
    const auto t=std::int64_t(867530922495555);
    EyeSample input[2];
    const Pose origin=yawAnchor({11,-7,164},40);
    // Two distant world anchors. Large World Coordinates stay double until
    // conversion into the local render space.
    for(const Pose game:{yawAnchor({14427,-9019,250},95),yawAnchor({8903714,3702104,641},-84)}){
        for(double ipd:{5.4,6.35,7.1})for(double angle:{-170.,-41.,0.,92.,179.}){
            const Pose move{{14,-3,8},detail::spin(up,detail::radians(angle))*detail::spin(right,.23)};
            auto head=compose(origin,move);
            for(int i=0;i<2;++i){
                double k=i?1:-1;
                auto eye=compose(head,{right*(ipd*.5*k),detail::spin(up,.065*k)});
                input[i]={{toXR(eye),true},{-.85+k*.07,.85+k*.07,.78,-.89},t};
            }
            auto pair=projectPair(t,head,input,origin,game);
            REQUIRE(pair.valid&&pair.predictedNs==t);
            REQUIRE(same(pair.head.p,compose(game,move).p));
            auto delta=pair.eyes[1].p-pair.eyes[0].p;
            REQUIRE(nearEq(length(delta),ipd)&&same(delta,rotate(pair.head.q,right)*ipd));
            for(int i=0;i<2;++i){
                checkProjection(pair.optics[i],input[i].fov);
                REQUIRE(nearEq(relative(pair.head,pair.eyes[i]).q.z,std::sin(i?.0325:-.0325)));
            }
            REQUIRE(!projectPair(t-1,head,input,origin,game).valid);
            input[1].predictedNs++;
            REQUIRE(!projectPair(t,head,input,origin,game).valid);
            input[1].predictedNs=t;
            auto tmp=input[0];input[0]=input[1];input[1]=tmp;
            REQUIRE(!projectPair(t,head,input,origin,game).valid);
            input[1]=input[0];
            REQUIRE(!projectPair(t,head,input,origin,game).valid);
            input[0]=tmp;
            input[1].local.valid=false;
            REQUIRE(!projectPair(t,head,input,origin,game).valid);
            input[1].local.valid=true;input[0].fov.up=-.89;
            REQUIRE(!projectPair(t,head,input,origin,game).valid);
        }
    }
    std::puts("PASS stereo: 30 pairs, independent HMD frusta, inclinations, world offsets, reverse Z, stale or invalid views");
}
