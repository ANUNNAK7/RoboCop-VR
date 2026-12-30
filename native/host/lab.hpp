#pragma once
#include "render.hpp"
#include "../core/arms.hpp"
namespace host {
constexpr Vec3 X{1,0,0},Y{0,1,0},Z{0,0,1};
constexpr Vec3 mint{.033,.94,.52},ice{.16,.65,.92},steel{.28,.39,.45},dark{.018,.034,.052};
struct Vertex {float x,y,z,r,g,b;};
struct Mesh {
    std::vector<Vertex> v;
    void point(Vec3 a,Vec3 c){
        v.push_back({float(a.x),float(a.y),float(a.z),float(c.x),float(c.y),float(c.z)});
    }
    void face(Vec3 a,Vec3 b,Vec3 c,Vec3 d,Vec3 col){
        point(a,col);point(b,col);point(c,col);point(c,col);point(d,col);point(a,col);
    }
    void box(Vec3 p,Vec3 x,Vec3 y,Vec3 z,Vec3 c){
        auto sides=[&](Vec3 a,Vec3 b,Vec3 n,double k){
            for(double s:{-1.,1.}){
                const Vec3 o=p+n*s;
                face(o-a-b,o+a-b,o+a+b,o-a+b,c*(k*(1+.09*s)));
            }
        };
        sides(x,y,z,1);sides(y,z,x,.68);sides(z,x,y,.43);
    }
    void rod(Vec3 a,Vec3 b,double radius,Vec3 c,Vec3 normal=Z){
        Vec3 d,u;
        if(!detail::unit(b-a,d))return;
        if(!detail::unit(cross(normal,d),u)&&!detail::unit(cross(Y,d),u))return;
        box((a+b)*.5,(b-a)*.5,u*radius,cross(d,u)*radius,c);
    }
    // Chamfered metal sleeve with separate section widths at both joints.
    void sleeve(Vec3 a,Vec3 b,double ra,double rb,Vec3 c,Vec3 normal=Z,double aspect=1){
        Vec3 d,u;
        if(!detail::unit(b-a,d))return;
        if(!detail::unit(cross(normal,d),u)&&!detail::unit(cross(Y,d),u))return;
        const auto v=cross(d,u);
        const Vec3 ring[]={u+v*.54,u*.54+v,u*(-.54)+v,v*.54-u,u*(-1)-v*.54,
                           u*(-.54)-v,u*.54-v,u-v*.54};
        auto scale=[&](Vec3 n){return n+v*((aspect-1)*dot(n,v));};
        for(int i=0;i<8;++i){
            auto t=scale(ring[i]),n=scale(ring[(i+1)%8]);
            double l=std::clamp(dot(t+n,{-.28,-.05,.39})+.51,.21,1.28);
            face(a+t*ra,b+t*rb,b+n*rb,a+n*ra,c*l);
            point(a,c*.55);point(a+t*ra,c*.55);point(a+n*ra,c*.55);
            point(b,c*.81);point(b+t*rb,c*.81);point(b+n*rb,c*.81);
        }
    }
    void arc(Vec3 p,Vec3 a,Vec3 b,double radius,double width,Vec3 col,
             int segments=64,double start=0,double span=detail::pi*2){
        auto axis=[&](double angle){return a*std::cos(angle)+b*std::sin(angle);};
        Vec3 last=axis(start);
        for(int i=1;i<=segments;++i){
            const auto v=axis(start+span*i/segments);
            face(p+last*radius,p+last*(radius-width),p+v*(radius-width),p+v*radius,col);
            last=v;
        }
    }
};
struct Lab {
    Mesh scene,body;
    ArmPose last[2]{};
    double pulse[3]{};
    bool down[2]{true,true};
    int hits=0;
    static Vec3 target(int i){return {330,(i-1)*126.,i==1?4.:-21.};}

    void resetTracking(){
        last[0]=last[1]={};
        down[0]=down[1]=true;
    }
    void make(){
        scene.v.reserve(23000);body.v.reserve(10000);
        // Negative red is reserved for the anti-aliased floor grid.
        scene.face({-1200,-1200,-152},{1200,-1200,-152},{1200,1200,-152},{-1200,1200,-152},{-1,0,0});
        scene.arc({0,0,-151.7},X,Y,68,1.3,mint*.72,96);
        scene.arc({0,0,-151.7},X,Y,72,.5,mint*.38,96);
        for(int k=0;k<8;++k){
            const Quat q=detail::spin(Z,k*detail::pi*.25);
            const Vec3 f=rotate(q,X),s=rotate(q,Y),p=f*560;
            scene.box(p,f*8,s*235,Z*265,{.024,.044,.061});
            for(int j=-3;j<=3;++j){
                const auto t=p+s*(j*64.);
                scene.box(t-f*12,f*4,s*31.4,Z*152,{.045,.078,.099});
                scene.box(t-f*17+Z*119,f*1,s*24,Z*1.1,ice*.49);
                scene.box(t-f*17-Z*138,f*1,s*20,Z*.8,mint*.62);
                for(int l=0;l<3;++l)
                    scene.box(t-f*17+Z*(88-l*5),f*.7,s*12,Z*.8,dark*.37);
            }
            const auto beam=p-f*26+s*220.;
            scene.box(beam,f*16,s*11,Z*220,steel*.17);
            scene.box(beam-f*17+Z*18,f*.8,s*1.4,Z*81,ice*.59);
            scene.box(p-f*6+Z*180,f*26,s*235,Z*8,steel*.28);
        }
        for(int i=0;i<3;++i){
            auto p=target(i);
            scene.box(p+X*15-Z*44,X*8,Y*8,Z*96,dark*.7);
            scene.box(p+X*4,X*3,Y*49,Z*55,{.047,.098,.125});
            scene.box(p+X*3,X*2.7,Y*47,Z*53,dark);
            scene.arc(p,Y,Z,43,41.9,dark*.32);
            for(double r:{14.,28.,40.})scene.arc(p-X*.2,Y,Z,r,.54,ice*.37);
            for(int j=0;j<4;++j)scene.arc(p-X*.5,Y,Z,44,1.4,ice,16,j*detail::pi/2+.18,1.21);
            for(int j=0;j<=i;++j)scene.box(p+Z*49+Y*(j*6.-i*3.),X*.5,Y*1.7,Z*.9,mint);
        }
        for(int i=0;i<3;++i)scene.arc(Z*190,X,Y,125.+i*90,2,ice*.8,96);
    }
    void hand(const XR::Input& in,int i,Pose base,double dt){
        const auto& h=i?in.frame.right:in.frame.left;
        if(!h.valid){last[i]={};return;}
        const double side=i?1:-1;
        const auto yaw=detail::spin(Z,detail::radians(in.frame.yawDeg));
        const auto inv=conjugate(base.q);
        auto local=[&](Vec3 p){return rotate(inv,p-base.p);};
        ArmRig rig{};
        rig.right=rotate(inv*yaw,Y);
        rig.upper.p=local(in.frame.head.pose.p+rotate(yaw,{-9,side*20,-22}));
        rig.lower.p=rig.upper.p+X*32;rig.hand.p=rig.lower.p+X*29;
        rig.finger=rig.hand.p+X*9;rig.edge=Z;rig.hasFinger=true;
        const auto goal=armTarget(h.pose,base,!i,dt);
        auto a=solveArm(rig,goal,&last[i]);last[i]=a;
        const Vec3 accent=i?mint:ice;
        if(a.valid){
            auto elbow=a.lower.p,span=a.hand.p-elbow;
            const Vec3 up=rotate(a.lower.q,Z);
            auto shell=[&](double f1,double f2,double r1,double r2,Vec3 color){
                body.sleeve(elbow+span*f1,elbow+span*f2,r1,r2,color,up,1.08);
            };
            body.sleeve(a.upper.p,elbow,5.3,4.4,dark);
            shell(-.09,.92,4.5,3.05,dark);
            shell(.07,.12,4.55,5.12,steel);
            shell(.12,.59,5.12,4.35,steel*.82);
            shell(.60,.66,4.2,4.12,steel*.51);
            shell(.68,.76,4.18,4,steel);
            shell(.77,.80,3.78,3.7,accent*1.65);
            shell(.81,.88,3.88,3.44,steel*.97);
            shell(.88,.97,3.03,2.52,dark*1.6);
            for(double t:{.90,.94})shell(t,t+.012,3.05,3,steel*.65);
            body.sleeve(elbow+span*.94,goal.wrist,2.4,2.1,dark,up);
        }
        const Vec3 f=goal.forward,u=goal.up,r=cross(u,f)*side,p=goal.wrist+f*4;
        body.sleeve(p-f*5,p+f*4.66,1.94,2.23,dark*2,u,2.04);
        body.sleeve(p+r*1.45-f*4.5,p+r*1.56+f*4.33,1.03,1.16,steel,u,3.47);
        body.box(p+r*2.61,f*2.2,r*.18,u*.58,accent*(.25+.75*in.squeeze[i]));
        for(int j=0;j<4;++j){
            const double curl=j==0?in.trigger[i]:in.squeeze[i];
            const double size=(j==3?.76:j==1?1.04:.94);
            Vec3 b=p+u*(3.08-j*2.04)+f*4;
            double bend=0;
            for(int k=0;k<3;++k){
                bend+=.077+j*.025+curl*(k==0?1.06:k==1?1.45:.83);
                const Vec3 axis=f*std::cos(bend)-r*std::sin(bend);
                Vec3 end=b+axis*((k==0?3.9:k==1?2.45:2.1)*size);
                body.sleeve(b-axis*.21,end+axis*.09,.86,.81,dark*1.55,u);
                body.sleeve(b+axis*.29,end-axis*.17,1.01,k==2?.8:.96,k==2?steel*.72:steel,u);
                b=end;
            }
        }
        const auto thumb=p+u*3.45-r*2.1;
        const auto joint=thumb+f*1.1+u*(2.5-in.squeeze[i]*2)-r*2.45;
        body.sleeve(thumb,joint,1.6,1.18,steel);
        body.sleeve(joint,joint+f*3.8-u*(.4+3.1*in.squeeze[i]),1.15,.88,steel);
    }
    void draw(const XR::Input& in,Pose base,double dt){
        body.v.clear();
        for(int i=0;i<2;++i){
            hand(in,i,base,dt);
            // After loss of focus or tracking, require a release to re-arm.
            if(!in.aim[i].valid||!(i?in.frame.right:in.frame.left).valid){down[i]=true;continue;}
            bool pressed=in.trigger[i]>.7f;
            const bool click=pressed&&!down[i];
            if(pressed||in.trigger[i]<.35f)down[i]=pressed;
            Pose ray=toUE(in.aim[i].pose);
            const auto inv=conjugate(base.q);
            Vec3 d=rotate(inv*ray.q,X),origin=rotate(inv,ray.p-base.p);
            if(d.x<.25||origin.x>=327)continue;
            Vec3 aim=origin+d*((328-origin.x)/d.x);
            if(std::abs(aim.y)>248||std::abs(aim.z)>142)continue;
            body.arc(aim,Y,Z,2.4,.74,i?mint:ice,20);
            body.box(aim,X*.2,Y*.47,Z*.47,{1,1,1});
            if(click)for(int j=0;j<3;++j){
                if(length(aim-target(j))<40){pulse[j]=.42;++hits;}
            }
        }
        for(int j=0;j<3;++j){
            pulse[j]=std::max(0.,pulse[j]-dt);
            auto p=target(j)-X*.7;
            body.arc(p,Y,Z,7,6.99,pulse[j]>0?Vec3{1,.64,.05}:mint,32);
            if(pulse[j]>0)body.arc(p-X*.24,Y,Z,42-74*pulse[j],2.2,mint*(pulse[j]/.42),48);
        }
    }
};
}
