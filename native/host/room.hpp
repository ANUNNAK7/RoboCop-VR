#pragma once
#include "lab.hpp"
#include "../core/stereo.hpp"
#include "timing.hpp"
namespace host {
struct Room {
    Lab lab;
    Shader shader;
    Com<ID3D11InputLayout> layout;
    Com<ID3D11Buffer> fixed,dynamic,camera;
    Swap swap[2];
    XrCompositionLayerProjectionView proj[2]{{XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW},
                                              {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW}};
    XrCompositionLayerProjection layer{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    static constexpr UINT capacity=16384;
    void init(Graphics& g){
        auto code=shader.init(g,R"(
            cbuffer Eye : register(b0) {float4 eye, f, r, u, frustum;}
            struct V {float4 pos:SV_Position;float3 color:COLOR;float3 world:TEXCOORD0;};
            V vs(float3 p:POSITION,float3 c:COLOR) {
                V o;float3 delta=p-eye.xyz;
                float z=dot(delta,f.xyz);
                float x=dot(delta,r.xyz), y=dot(delta,u.xyz);
                o.pos=float4(x*frustum.x-z*frustum.y,y*frustum.z-z*frustum.w,
                             (z-3.0)*1800.0/1797.0,z);
                o.color=c;o.world=p;
                return o;
            }
            float4 ps(V v):SV_Target {
                float3 c=v.color;
                float distanceToEye=length(v.world-eye.xyz);
                if(c.r<0){
                    float2 xy=v.world.xy/50.0;
                    float2 pixel=max(fwidth(xy),0.0001);
                    float2 d=abs(frac(xy+0.5)-0.5)/pixel;
                    float grid=saturate(1.15-min(d.x,d.y));
                    float strip=1-smoothstep(0.35,1.35,abs(abs(v.world.y)-88.0));
                    c=float3(.009,.021,.032)+float3(.024,.068,.077)*grid+float3(.011,.5,.36)*strip;
                }
                float fog=saturate((distanceToEye-100)/950);
                return float4(lerp(c,float3(.006,.016,.025),fog*fog),1);
            }
        )");
        const D3D11_INPUT_ELEMENT_DESC attributes[]={
            {"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
            {"COLOR",0,DXGI_FORMAT_R32G32B32_FLOAT,0,12,D3D11_INPUT_PER_VERTEX_DATA,0}};
        hr(g.device->CreateInputLayout(attributes,2,code->GetBufferPointer(),code->GetBufferSize(),layout.put()),"layout");
        lab.make();
        D3D11_BUFFER_DESC b{};b.Usage=D3D11_USAGE_IMMUTABLE;b.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        b.ByteWidth=UINT(sizeof(Vertex)*lab.scene.v.size());
        D3D11_SUBRESOURCE_DATA data{lab.scene.v.data()};
        hr(g.device->CreateBuffer(&b,&data,fixed.put()),"fixed geometry");
        b.ByteWidth=capacity*sizeof(Vertex);b.Usage=D3D11_USAGE_DYNAMIC;b.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        hr(g.device->CreateBuffer(&b,nullptr,dynamic.put()),"dynamic geometry");
        b.ByteWidth=20*sizeof(float);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        hr(g.device->CreateBuffer(&b,nullptr,camera.put()),"camera");
    }
    void start(XR& x){
        init(x.gfx);
        for(int i=0;i<2;++i)
            swap[i].make(x,x.eyes[i].recommendedImageRectWidth,x.eyes[i].recommendedImageRectHeight,true);
        layer.space=x.local;layer.views=proj;layer.viewCount=2;
    }
    void upload(Graphics& g,ID3D11Buffer* b,const void* from,size_t bytes){
        D3D11_MAPPED_SUBRESOURCE dest;
        hr(g.context->Map(b,0,D3D11_MAP_WRITE_DISCARD,0,&dest),"dynamic map");
        std::memcpy(dest.pData,from,bytes);
        g.context->Unmap(b,0);
    }
    void update(Graphics& g,const XR::Input& in,Pose origin,double dt){
        lab.draw(in,origin,dt);
        if(lab.body.v.size()>capacity)fail("Geometry capacity");
        upload(g,dynamic.p,lab.body.v.data(),lab.body.v.size()*sizeof(Vertex));
    }
    void eye(Graphics& g,const Surface& s,Pose view,const Projection& p){
        const auto q=view.q;
        float cb[20]={};
        auto set=[&](int i,Vec3 v){cb[i]=float(v.x);cb[i+1]=float(v.y);cb[i+2]=float(v.z);};
        set(0,view.p);
        set(4,rotate(q,X));set(8,rotate(q,Y));set(12,rotate(q,Z));
        cb[16]=float(p.sx);cb[17]=float(p.cx);cb[18]=float(p.sy);cb[19]=float(p.cy);
        upload(g,camera.p,cb,sizeof(cb));
        s.bind(g);shader.bind(g);
        const float bg[]={.006f,.016f,.025f,1};
        g.context->ClearRenderTargetView(s.color.p,bg);
        g.context->IASetInputLayout(layout.p);
        g.context->VSSetConstantBuffers(0,1,&camera.p);
        g.context->PSSetConstantBuffers(0,1,&camera.p);
        UINT stride=sizeof(Vertex),zero=0;
        g.context->IASetVertexBuffers(0,1,&fixed.p,&stride,&zero);
        g.context->Draw(UINT(lab.scene.v.size()),0);
        g.context->IASetVertexBuffers(0,1,&dynamic.p,&stride,&zero);
        g.context->Draw(UINT(lab.body.v.size()),0);
    }
    const XrCompositionLayerBaseHeader* render(XR& x,XrTime time,const XR::Input& input,Pose origin,double dt,GpuTimer& timer){
        XrViewLocateInfo info{XR_TYPE_VIEW_LOCATE_INFO};
        info.space=x.local;info.displayTime=time;info.viewConfigurationType=stereo;
        XrViewState state{XR_TYPE_VIEW_STATE};
        XrView views[2]{{XR_TYPE_VIEW},{XR_TYPE_VIEW}};
        uint32_t count=0;
        check(x.xrLocateViews(x.session,&info,&state,2,&count,views),"eyes");
        const auto ok=XR_VIEW_STATE_ORIENTATION_VALID_BIT|XR_VIEW_STATE_POSITION_VALID_BIT;
        if(count!=2||(state.viewStateFlags&ok)!=ok)return nullptr;
        EyeSample src[2]{};
        for(int i=0;i<2;++i){
            auto a=views[i].fov;
            src[i]={sample(views[i].pose),{a.angleLeft,a.angleRight,a.angleUp,a.angleDown},time};
        }
        auto pair=projectPair(time,input.frame.head.pose,src,origin,{});
        if(!pair.valid)return nullptr;
        update(x.gfx,input,origin,dt);
        for(int i=0;i<2;++i){
            auto& v=views[i];
            swap[i].draw([&](Surface& s,ID3D11Texture2D*){
                if(i==0)timer.start(x.gfx);
                eye(x.gfx,s,pair.eyes[i],pair.optics[i]);
                if(i==1)timer.stop(x.gfx);
            });
            proj[i].pose=v.pose;proj[i].fov=v.fov;proj[i].subImage=swap[i].layer();
        }
        return reinterpret_cast<const XrCompositionLayerBaseHeader*>(&layer);
    }
};
}
