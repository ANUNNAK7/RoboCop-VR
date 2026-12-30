#pragma once
// Included after Shader and Surface in render.hpp, inside namespace host.
// A missing-pair predictor. Real OpenXR poses and engine timestamps are
// authoritative. Predicted colours are never written back to the real history.
struct StereoMotion {
    struct Plane {
        Com<ID3D11ShaderResourceView> read;
        Com<ID3D11RenderTargetView> write;
        void init(Graphics& g,UINT w,UINT h,DXGI_FORMAT format){
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=format;d.Usage=D3D11_USAGE_DEFAULT;
            d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            Com<ID3D11Texture2D> t;
            hr(g.device->CreateTexture2D(&d,nullptr,t.put()),"motion surface");
            hr(g.device->CreateRenderTargetView(t.p,nullptr,write.put()),"motion target");
            hr(g.device->CreateShaderResourceView(t.p,nullptr,read.put()),"motion view");
        }
    };
    bool enabled=false,failed=false,ready=false,spatialOnly=false;
    void surfaceHistory(bool usable){
        if(!enabled||failed||spatialOnly==!usable)return;
        spatialOnly=!usable;
        // A large surface can exceed the history budget. Preserve the
        // actual output dimensions and permit recovery after a resize.
        if(spatialOnly) release();
        report(spatialOnly?"MOTION unavailable history":"MOTION resumed");
    }
    UINT width=0,height=0,index=0,frames=0;
    Plane colors[2],vectors;
    Shader estimate,project;
    Com<ID3D11Buffer> params;
    Com<ID3D11SamplerState> linear;
    struct Camera {
        float rows[3][4]{{1,0,0,0},{0,1,0,0},{0,0,1,0}};
        // Map a current pixel centre to the same ray in the preceding
        // real eye image. This is solely a search origin, never an XR pose.
        bool setup(const XrCompositionLayerProjectionView& prev,const XrView& cur,const XrRect2Di& rect){
            const auto& old=prev.subImage.imageRect;
            if(old.extent.width<16||old.extent.height<16||rect.extent.width<16||rect.extent.height<16)return false;
            auto q=[](XrQuaternionf a){return Quat{a.x,a.y,a.z,a.w};};
            const auto rot=conjugate(q(prev.pose.orientation))*q(cur.pose.orientation);
            if(!finite(rot)||std::abs(dot(rot,rot)-1)>.001)return false;
            const double l=std::tan(cur.fov.angleLeft),u=std::tan(cur.fov.angleUp);
            const double xStep=(std::tan(cur.fov.angleRight)-l)/rect.extent.width;
            const double yStep=(u-std::tan(cur.fov.angleDown))/rect.extent.height;
            const double pl=std::tan(prev.fov.angleLeft),pu=std::tan(prev.fov.angleUp);
            const double pw=std::tan(prev.fov.angleRight)-pl,ph=pu-std::tan(prev.fov.angleDown);
            if(!(pw>0&&ph>0&&xStep>0&&yStep>0))return false;
            auto project=[&](double x,double y){
                auto p=rotate(rot,{l+(x+.5-rect.offset.x)*xStep,u-(y+.5-rect.offset.y)*yStep,-1});
                return Vec3{(p.x+pl*p.z)*old.extent.width/pw-(old.offset.x-.5)*p.z,
                            (-p.y-pu*p.z)*old.extent.height/ph-(old.offset.y-.5)*p.z,-p.z};
            };
            const auto origin=project(0,0),x=project(1,0)-origin,y=project(0,1)-origin;
            if(!finite(origin)||!finite(x)||!finite(y))return false;
            *this={{{float(x.x),float(y.x),float(origin.x),0},
                    {float(x.y),float(y.y),float(origin.y),0},
                    {float(x.z),float(y.z),float(origin.z),0}}};
            return true;
        }
    } cameras[2];
    struct Params {
        int x,y,right,down,split,cols;float amount;int bottom;
        float scale[4];
        Camera camera[2];
    };
    static_assert(sizeof(Params)==9*16);
    D3D11_VIEWPORT crop{};
    bool projected=false;
    unsigned steps=0;
    float previousAlpha=0;
    // Second sample reuses the same flow field. Neither sample is a history input.
    float forecast(float gain,float ageInPairs)const{
        if(frames!=2||steps>=2||!(gain>0&&ageInPairs>0))return 0;
        const float amount=gain*std::min(steps?.90f:.75f,ageInPairs);
        return amount>previousAlpha+(steps?.065f:0.f)?amount:0.f;
    }
    float align(const XrCompositionLayerProjectionView (&prev)[2],const XrView (&cur)[2],const XrRect2Di (&rect)[2]){
        // Full residual matching through 1.5 degrees/pair, fade out at 2.8.
        // No depth is available for large translations or disocclusions.
        float gain=1;
        Camera maps[2];
        for(int i=0;i<2;++i){
            const auto& a=prev[i].pose;
            const auto& b=cur[i].pose;
            const auto& l=a.orientation;
            const auto& r=b.orientation;
            const float cosHalf=std::abs(l.x*r.x+l.y*r.y+l.z*r.z+l.w*r.w);
            const float dx=a.position.x-b.position.x,dy=a.position.y-b.position.y,dz=a.position.z-b.position.z;
            const float dist2=dx*dx+dy*dy+dz*dz;
            if(!(cosHalf>.9997f&&dist2<.035f*.035f)||!maps[i].setup(prev[i],cur[i],rect[i]))return 0;
            gain=std::min(gain,(cosHalf-.9997f)/.000214f);
            gain=std::min(gain,(.035f*.035f-dist2)/.001f);
        }
        cameras[0]=maps[0];cameras[1]=maps[1];
        return gain;
    }
    // On focus loss keep only the ability to restore the most recent
    // real image. A fresh pair of real samples is required on resume.
    void pause(){frames=0;ready=false;}
    void reset(){frames=steps=0;previousAlpha=0;ready=projected=false;cameras[0]={};cameras[1]={};}
    void release(){
        reset();colors[0]={};colors[1]={};vectors={};width=height=0;
    }
    void shaders(Graphics& g){
        // Use disjoint tiles for L/R, clamp every source tap to its own
        // rendered viewport. Confidence compares the best local displacement
        // with leaving the pixel alone. Reject flashes, blank and HUD tiles.
        constexpr auto code=R"flow(
            Texture2D<float4> now:register(t0);
            Texture2D<float4> other:register(t1);
            SamplerState bilinear:register(s0);
            cbuffer Limits:register(b0){
                int4 area;int split;int tiles;float fraction;int bottom;
                float4 scale;float4 camera[6];
            };
            float4 vs(uint id:SV_VertexID):SV_Position{
                return float4(id==1?3:-1,id==2?3:-1,0,1);
            }
            float luma(float3 c){return dot(c,float3(.2126,.7152,.0722));}
            bool green(float3 c){return c.g>max(c.b,c.r)+.055;}
            #ifdef MATCH
            float4 sample4(Texture2D<float4> source,float2 c){
                float2 uv=(c+.5)*scale.xy;
                return float4(luma(source.SampleLevel(bilinear,uv,0,int2(-4,-3)).rgb),
                              luma(source.SampleLevel(bilinear,uv,0,int2(3,-4)).rgb),
                              luma(source.SampleLevel(bilinear,uv,0,int2(-2,4)).rgb),
                              luma(source.SampleLevel(bilinear,uv,0,int2(5,2)).rgb));
            }
            float4 ps(float4 p:SV_Position):SV_Target{
                int2 tile=int2(p.xy);
                int eye=tile.x>=tiles?1:0;
                int2 c=int2((tile.x-eye*tiles)*16+eye*split,tile.y*16)+8;
                int2 lo=int2(max(eye*split,area.x),area.y)+16;
                int2 hi=int2(min((eye+1)*split,area.z),area.w)-17;
                if(any(c<lo)||any(c>hi))return 0;
                float3 ray=float3(c,1);
                int r=eye*3;
                float z=dot(ray,camera[r+2].xyz);
                if(z<.5)return 0;
                float2 prior=float2(dot(ray,camera[r].xyz),dot(ray,camera[r+1].xyz))/z;
                if(any(prior<lo)||any(prior>hi))return 0;
                float4 ref=sample4(now,c);
                // Skip screen-fixed UI and static regions. The XR runtime
                // already rotates the real view, so seek only residual flow.
                if(dot(abs(ref-sample4(other,c)),.25)<.014)return 0;
                float4 deltaY=ref-sample4(other,prior);
                float change=dot(abs(deltaY),.25);
                if(change<.014 || change>.42)return 0;
                // A coherent brightness pulse (e.g. muzzle flash) is not
                // displacement. Do not chase neighbouring darker blocks.
                float mean=dot(deltaY,.25);
                if(abs(mean)>.05&&all(abs(deltaY-mean)<.04))return 0;
                float best=change;int2 offset=0;
                // Include small displacements even if a distant patch also
                // matches. Only refine the coarse winner when it beats these.
                [unroll]for(int k=0;k<3;k++){
                    if(k==2&&all(abs(offset)<=2))continue;
                    int stepSize=k==1?6:2;
                    int2 center=k==2?offset:0;
                    [unroll]for(int j=-1;j<=1;j++) [unroll]for(int i=-1;i<=1;i++){
                        if(!i&&!j)continue;
                        int2 delta=center+int2(i,j)*stepSize;
                        float err=dot(abs(ref-sample4(other,prior-delta)),.25);
                        err+=.00045*dot(float2(delta),float2(delta));
                        if(err<best){best=err;offset=delta;}
                    }
                }
                float confidence=saturate((.75*change-best)*24)*saturate((.095-best)*16);
                // Validate on independent taps. Repeated edges and fine
                // texture otherwise produce jumping vectors during a pan.
                if(confidence<=0)return 0;
                float2 check=float2(1,-2);
                float4 test=sample4(now,c+check);
                float zero=dot(abs(test-sample4(other,prior+check)),.25);
                float match=dot(abs(test-sample4(other,prior+check-offset)),.25);
                confidence*=saturate((zero-match+.01)*18)*saturate((.13-match)*15);
                return float4(float2(offset)*confidence,0,1);
            }
            #else
            float4 ps(float4 p:SV_Position):SV_Target{
                int2 at=int2(p.xy);
                int eye=at.x>=split?1:0;
                float3 base=now.Load(int3(at,0)).rgb;
                float3 c=base;
                [branch]if(fraction>0&&!green(base)){
                    float2 tile=(p.xy-float2(eye*split,0))/16.;
                    tile=clamp(tile,.5,float2(tiles-.5,bottom+.5))+float2(eye*tiles,0);
                    float2 d=other.SampleLevel(bilinear,tile*scale.zw,0).rg*fraction;
                    [branch]if(any(abs(d)>.0625)){
                        float2 lo=float2(max(area.x,eye*split),area.y)+.5;
                        float2 hi=float2(min(area.z,(eye+1)*split),area.w)-.5;
                        float2 loc=clamp(p.xy-clamp(d,-4.,4.),lo,hi);
                        float3 shift=now.SampleLevel(bilinear,loc*scale.xy,0).rgb;
                        if(!green(shift))c=shift;
                    }
                }
                return float4(c<.04045?c/12.92:pow((c+.055)/1.055,2.4),1);
            }
            #endif
        )flow";
        estimate.init(g,(std::string("#define MATCH 1\n")+code).c_str());
        project.init(g,code);
        D3D11_SAMPLER_DESC s{};s.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        s.ComparisonFunc=D3D11_COMPARISON_NEVER;s.MaxAnisotropy=1;
        hr(g.device->CreateSamplerState(&s,linear.put()),"motion sampler");
        D3D11_BUFFER_DESC b{};b.ByteWidth=sizeof(Params);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        hr(g.device->CreateBuffer(&b,nullptr,params.put()),"motion limits");
    }
    UINT tiles()const{return (width/2+15)/16;}
    UINT rows()const{return (height+15)/16;}
    ID3D11RenderTargetView* target(Graphics& g,UINT w,UINT h,const D3D11_VIEWPORT& r){
        if(!enabled||failed||!w||w%2||!h||uint64_t(w)*h>LumaHistory::maxPixels){reset();return nullptr;}
        if(width!=w||height!=h){
            release();width=w;height=h;
            try{
                if(!params)shaders(g);
                for(auto& slot:colors)slot.init(g,w,h,DXGI_FORMAT_R8G8B8A8_UNORM);
                vectors.init(g,tiles()*2,rows(),DXGI_FORMAT_R16G16_FLOAT);
            }catch(const std::exception& e){
                std::printf("MOTION disabled %s\n",e.what());failed=true;release();return nullptr;
            }
        }
        if(crop.Width!=r.Width||crop.Height!=r.Height||crop.TopLeftX!=r.TopLeftX||crop.TopLeftY!=r.TopLeftY)reset();
        crop=r;
        return colors[1-index].write.p;
    }
    void commit(){steps=0;previousAlpha=0;projected=false;index=1-index;frames=std::min(2u,frames+1);ready=frames==2;}
    void draw(Graphics& g,const Surface& dst,float alpha){
        Params c{int(crop.TopLeftX),int(crop.TopLeftY),int(crop.TopLeftX+crop.Width),
            int(crop.TopLeftY+crop.Height),int(width/2),int(tiles()),alpha,int(rows()-1),
            {1.f/width,1.f/height,.5f/tiles(),1.f/rows()},{cameras[0],cameras[1]}};
        g.context->UpdateSubresource(params.p,0,nullptr,&c,0,0);
        g.context->PSSetConstantBuffers(0,1,&params.p);
        g.context->PSSetSamplers(0,1,&linear.p);
        ID3D11ShaderResourceView* srv[]={colors[index].read.p,colors[1-index].read.p};
        const D3D11_VIEWPORT small{0,0,float(2*tiles()),float(rows()),0,1};
        g.context->RSSetViewports(1,&small);
        g.context->OMSetRenderTargets(1,&vectors.write.p,nullptr);
        g.context->IASetInputLayout(nullptr);
        if(alpha>0&&!projected){estimate.bind(g);g.context->PSSetShaderResources(0,2,srv);g.context->Draw(3,0);}
        dst.bind(g,&crop);project.bind(g);
        srv[1]=vectors.read.p;
        g.context->PSSetShaderResources(0,2,srv);g.context->Draw(3,0);
        srv[0]=srv[1]=nullptr;g.context->PSSetShaderResources(0,2,srv);
        ID3D11Buffer* none=nullptr;g.context->PSSetConstantBuffers(0,1,&none);
        ID3D11SamplerState* empty=nullptr;g.context->PSSetSamplers(0,1,&empty);
        ready=false;projected=alpha>0;previousAlpha=alpha;if(projected)++steps;
    }
};
