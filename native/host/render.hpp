#pragma once
#include "openxr.hpp"
#include "temporal.hpp"
#include "aperture.hpp"
#include "../direct/protocol.hpp"
namespace host {

struct Surface {
    Com<ID3D11RenderTargetView> color;
    Com<ID3D11Texture2D> depth;
    Com<ID3D11DepthStencilView> z;
    UINT width=0,height=0;

    void init(Graphics& g, ID3D11Texture2D* tex, DXGI_FORMAT fmt, bool stereoDepth){
        D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
        width=d.Width;height=d.Height;
        D3D11_RENDER_TARGET_VIEW_DESC v{};
        v.Format=fmt;
        v.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
        hr(g.device->CreateRenderTargetView(tex,&v,color.put()),"color view");
        if(stereoDepth){
            d.MipLevels=1;d.Format=DXGI_FORMAT_D32_FLOAT;d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
            d.MiscFlags=0;d.CPUAccessFlags=0;d.Usage=D3D11_USAGE_DEFAULT;
            hr(g.device->CreateTexture2D(&d,nullptr,depth.put()),"depth texture");
            hr(g.device->CreateDepthStencilView(depth.p,nullptr,z.put()),"depth view");
        }
    }
    void bind(Graphics& g,const D3D11_VIEWPORT* region=nullptr,ID3D11RenderTargetView* auxiliary=nullptr,ID3D11RenderTargetView* motion=nullptr)const{
        D3D11_VIEWPORT vp=region?*region:D3D11_VIEWPORT{0,0,float(width),float(height),0,1};
        g.context->RSSetViewports(1,&vp);
        ID3D11RenderTargetView* targets[]={color.p,auxiliary,motion};
        g.context->OMSetRenderTargets(motion?3:auxiliary?2:1,targets,z.p);
        if(z)g.context->ClearDepthStencilView(z.p,D3D11_CLEAR_DEPTH,1,0);
    }
};
struct Swap {
    XR* x=nullptr;
    XrSwapchain chain{};
    uint32_t w=0,h=0;
    std::vector<XrSwapchainImageD3D11KHR> images;
    std::vector<Surface> targets;
    Swap()=default;
    Swap(const Swap&)=delete;
    ~Swap(){clear();}
    void clear(){
        targets.clear();images.clear();
        if(chain)x->xrDestroySwapchain(chain);
        chain=XR_NULL_HANDLE;
    }
    void make(XR& xr,uint32_t width,uint32_t height,bool eye){
        clear();x=&xr;w=width;h=height;
        XrSwapchainCreateInfo c{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        c.usageFlags=XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        if(!eye)c.usageFlags|=XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        c.format=x->format;c.sampleCount=c.arraySize=c.faceCount=c.mipCount=1;
        c.width=w;c.height=h;
        check(x->xrCreateSwapchain(x->session,&c,&chain),"create swapchain");
        uint32_t count=0;
        check(x->xrEnumerateSwapchainImages(chain,0,&count,nullptr),"swapchain size");
        images.resize(count,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        check(x->xrEnumerateSwapchainImages(chain,count,&count,
                reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data())),"swapchain textures");
        targets.resize(count);
        for(uint32_t i=0;i<count;++i)targets[i].init(x->gfx,images[i].texture,x->format,eye&&i==0);
        // All eyes/images are drawn serially on one immediate context.
        // Reuse a single depth texture per eye, not one per buffered frame.
        if(eye && count){
            for(uint32_t i=1;i<count;++i){
                targets[i].z.p=targets[0].z.p;targets[i].z->AddRef();
            }
        }
    }
    XrSwapchainSubImage layer()const{
        return {chain,{{0,0},{int32_t(w),int32_t(h)}},0};
    }
    template<class Draw> void draw(Draw fn){
        XrSwapchainImageAcquireInfo a{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        XrSwapchainImageReleaseInfo r{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        uint32_t i=0;
        check(x->xrAcquireSwapchainImage(chain,&a,&i),"acquire");
        wait.timeout=XR_INFINITE_DURATION;
        check(x->xrWaitSwapchainImage(chain,&wait),"wait");
        try{
            fn(targets.at(i),images.at(i).texture);
            x->gfx.context->OMSetRenderTargets(0,nullptr,nullptr);
        }catch(...){
            x->gfx.context->OMSetRenderTargets(0,nullptr,nullptr);
            x->xrReleaseSwapchainImage(chain,&r);
            throw;
        }
        check(x->xrReleaseSwapchainImage(chain,&r),"release");
    }
};

struct Shader {
    Com<ID3D11VertexShader> vs;
    Com<ID3D11PixelShader> ps;
    Com<ID3D11RasterizerState> state;
    Com<ID3DBlob> compile(const char* src,const char* entry,const char* stage){
        Com<ID3DBlob> code,msg;
        const auto status=D3DCompile(src,std::strlen(src),nullptr,nullptr,nullptr,entry,stage,
            D3DCOMPILE_OPTIMIZATION_LEVEL3,0,code.put(),msg.put());
        if(FAILED(status)&&msg)fail(static_cast<const char*>(msg->GetBufferPointer()));
        hr(status,"shader");
        return code;
    }
    Com<ID3DBlob> init(Graphics& g,const char* src){
        auto v=compile(src,"vs","vs_5_0"),p=compile(src,"ps","ps_5_0");
        hr(g.device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,vs.put()),"VS");
        hr(g.device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,ps.put()),"PS");
        D3D11_RASTERIZER_DESC d{};
        d.FillMode=D3D11_FILL_SOLID;d.CullMode=D3D11_CULL_NONE;d.DepthClipEnable=TRUE;
        hr(g.device->CreateRasterizerState(&d,state.put()),"rasterizer");
        return v;
    }
    void bind(Graphics& g){
        g.context->RSSetState(state.p);
        g.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        g.context->VSSetShader(vs.p,nullptr,0);
        g.context->PSSetShader(ps.p,nullptr,0);
    }
};

// WGC surfaces contain sRGB encoded bytes. Prefer an unmodified GPU copy
// into an sRGB BGRA swapchain. Other formats require one GPU conversion.
#include "stereo_motion.hpp"
#include "detail_network.hpp"
struct Blit {
    // Frozen at startup. All levels share the same eye crops, AA and
    // luminance history. No extra sample or dispatch for the stronger mode.
    static int preference() noexcept {
        wchar_t value[2]{};
        return GetEnvironmentVariableW(L"RCVR_DETAIL_LEVEL",value,2)==1&&
            value[0]>=L'0'&&value[0]<=L'2'?int(value[0]-L'0'):1;
    }
    int detailLevel=preference();
    StereoMotion motion;
    Com<ID3D11Buffer> aperture;
    Shader ten,detailPass,temporalPass,familyPass;
    Com<ID3D11Buffer> familyBounds;
    UINT boundsWidth=0,boundsHeight=0;
    bool temporalEnabled=true,neural=false,familyDetail=false;
    LumaHistory history;
    void resetHistory(){history.valid=false;motion.reset();}
    struct DirectView {
        Com<ID3D11ShaderResourceView> view;
        ID3D11Texture2D* source=nullptr;
    };
    // Keep an SRV for every fenced slot. A smaller rotating cache evicts
    // slot zero before the next lap and creates a new view on every frame.
    static constexpr unsigned cacheSlots=rcvr::direct::ringSize;
    DirectView direct[cacheSlots];
    unsigned next=0;
    void dropSources(){
        motion.release();history.release();
        for(auto& d:direct){d.view.reset();d.source=nullptr;}
        next=0;
    }
    DXGI_FORMAT cachedFormat=DXGI_FORMAT_UNKNOWN;
    Shader shader;
    Com<ID3D11Texture2D> temp;
    Com<ID3D11ShaderResourceView> view;
    UINT w=0,h=0;
    // The full stereo surface can differ from both the XR recommendation
    // and the viewport crop. Cache exact, inclusive texel bounds for this
    // actual input only. Allocation failure keeps the general shader.
    bool prepareBounds(Graphics& g,UINT width,UINT height){
        if(boundsWidth!=width||boundsHeight!=height){
            boundsWidth=width;boundsHeight=height;
            familyBounds.reset();
            if(width<2||!height)return false;
            const UINT bounds[4]={width/2,width/2-1,width-1,height-1};
            D3D11_BUFFER_DESC cb{};
            cb.ByteWidth=sizeof(bounds);cb.Usage=D3D11_USAGE_IMMUTABLE;
            cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            D3D11_SUBRESOURCE_DATA init{bounds};
            if(FAILED(g.device->CreateBuffer(&cb,&init,familyBounds.put())))return false;
        }
        return familyBounds.p!=nullptr;
    }
    void prepareDetail(Graphics& g,bool temporal,bool fixedBounds=false){
        auto& detail=fixedBounds?familyPass:temporal?temporalPass:detailPass;
        if(detail.vs)return;
        std::string source=temporal?"#define RCVR_TEMPORAL 1\n":"";
        if(temporal&&motion.enabled)source+="#define RCVR_MOTION 1\n";
        if(neural){source+="#define RCVR_NETWORK 1\n";source+=detailNetwork;}
        if(familyDetail)source+="#define RCVR_FAMILY_DETAIL 1\n";
        source+="#define RCVR_DETAIL_LEVEL "+std::to_string(detailLevel)+"\n";
        if(fixedBounds)source+="#define RCVR_FAMILY_BOUNDS 1\n";
        source+=R"(
                Texture2D<float4> img : register(t0);
                #ifdef RCVR_FAMILY_BOUNDS
                cbuffer Frame : register(b0) { int4 bounds; };
                #else
                cbuffer Frame : register(b0) { float4 ray[8]; };
                #endif
                #ifdef RCVR_TEMPORAL
                Texture2D<float> previous : register(t1);
                #endif
                float4 vs(uint id:SV_VertexID):SV_Position {
                    return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
                }
                float luma(float3 c){
                    return dot(c,float3(.2126,.7152,.0722));
                }
                // Constant end points fold into one saturating multiply-add.
                float ramp(float from,float to,float x){
                    float scale=1./(to-from);
                    return saturate(x*scale-from*scale);
                }
                float4 ps(float4 p:SV_Position
                #ifdef RCVR_TEMPORAL
                    ,out float nextY:SV_Target1
                    #ifdef RCVR_MOTION
                    ,out float4 saved:SV_Target2
                    #endif
                #endif
                ):SV_Target0 {
                    #ifdef RCVR_MOTION
                    saved=float4(0,0,0,1);
                    #endif
                    int2 q=int2(p.xy);
                    #ifdef RCVR_FAMILY_BOUNDS
                    int left=q.x<bounds.x?0:bounds.x;
                    int right=q.x<bounds.x?bounds.y:bounds.z;
                    int bottom=bounds.w;
                    #else
                    uint w,h;img.GetDimensions(w,h);
                    int left=q.x<int(w/2)?0:int(w/2);
                    int right=left==0?int(w/2)-1:int(w)-1;
                    int bottom=int(h)-1;
                    // The unbound constant buffer reads as zero outside a verified shot.
                    // Reject the black surround before any texture or history reads.
                    [branch] if(ray[3].w>0.){
                        int k=left==0?0:4;
                        float3 dir=ray[k].xyz+p.x*ray[k+1].xyz+p.y*ray[k+2].xyz;
                        float2 edge=abs(ray[k+3].yz*dir.x+dir.yz*ray[k+3].x);
                        if(dir.x<=0.||any(edge>float2(ray[k].w,ray[k+3].w)*dir.x)){
                            #ifdef RCVR_TEMPORAL
                            nextY=0.;
                            #endif
                            return float4(0,0,0,1);
                        }
                    }
                    #endif
                    float3 c=img.Load(int3(q,0)).rgb;
                    float3 l=img.Load(int3(max(q.x-1,left),q.y,0)).rgb;
                    float3 r=img.Load(int3(min(q.x+1,right),q.y,0)).rgb;
                    float3 t=img.Load(int3(q.x,max(q.y-1,0),0)).rgb;
                    float3 b=img.Load(int3(q.x,min(q.y+1,bottom),0)).rgb;
                    float4 Y=float4(luma(l),luma(r),luma(t),luma(b));
                    float y=luma(c);
                    float hi=max(max(Y.x,Y.y),max(Y.z,Y.w));
                    float lo=min(min(Y.x,Y.y),min(Y.z,Y.w));
                    float span=max(y,hi)-min(y,lo);
                    float3 mean=.25*(l+r+t+b);
                    // Opposed samples also drive the tangent and ridge tests.
                    float2 sums=Y.xz+Y.yw;
                    float meanY=.25*(sums.x+sums.y);
                    // Resolve noisy low-contrast surfaces with a 3x3 kernel
                    // in the existing pass. Clamp the diagonal taps to this
                    // eye and reject both colour edges and narrow HUD lines.
                    int lx=max(q.x-1,left),rx=min(q.x+1,right);
                    int ty=max(q.y-1,0),by=min(q.y+1,bottom);
                    float3 a=img.Load(int3(lx,ty,0)).rgb;
                    float3 d=img.Load(int3(rx,ty,0)).rgb;
                    float3 e=img.Load(int3(lx,by,0)).rgb;
                    float3 f=img.Load(int3(rx,by,0)).rgb;
                    float4 D=float4(luma(a),luma(d),luma(e),luma(f));
                    float2 corners=max(abs(D.xy-y),abs(D.wz-y));
                    float diagonal=max(corners.x,corners.y);
                    float3 delta=.5*mean+((a+d+e+f)*.0625-.75*c);
                    float chroma=max(abs(delta.x-delta.y),abs(delta.y-delta.z));
                    float2 gradient=Y.xz-Y.yw;
                    float contrast=max(abs(gradient.x),abs(gradient.y));
                    float turn=min(abs(gradient.x),abs(gradient.y));
                    // Reuse the corner gradients for both detail and AA.
                    // A soft edge continues with the same polarity above
                    // and below. Grain and ringing often reverse direction.
                    float agreement=dot(gradient,float2(D.x+D.z-D.y-D.w,D.x+D.y-D.z-D.w));
                    #ifdef RCVR_FAMILY_DETAIL
                    // UE has already temporally filtered this view. A faint
                    // edge spanning three rows should survive the second
                    // pass. An isolated speck has no gradient agreement.
                    float textureEdge=ramp(.00088,.00235,agreement-.33*contrast*contrast);
                    #else
                    float textureEdge=ramp(.0014,.0034,agreement-.33*contrast*contrast);
                    #endif
                    float neutral=c.g-max(c.r,c.b)>.085?0.:ramp(.053,.014,chroma);
                    float flat=ramp(.16,.056,max(span,diagonal))*(1.-textureEdge);
                    #if defined(RCVR_FAMILY_DETAIL) && RCVR_DETAIL_LEVEL == 2
                    // Weak contours repeated in the adjacent rows should
                    // not be filtered as flat noise. Preserve the existing
                    // response on luminous objects and near-white lights.
                    float alignment=agreement-.33*contrast*contrast;
                    float faint=ramp(.00012,.00080,alignment)*ramp(.016,.022,contrast)*
                                ramp(.17,.11,max(span,diagonal))*ramp(.927,.84,max(hi,y));
                    flat*=1.-faint;
                    textureEdge=max(textureEdge,faint);
                    #endif
                    // Average along a soft contour rather than across it.
                    // Keep the correction small on sloped edges and tips.
                    float soft=textureEdge*neutral*ramp(.25,.125,span);
                    float tangent=abs(gradient.x)>abs(gradient.y)?sums.y:sums.x;
                    float axisTrust=ramp(.025,.070,contrast-turn);
                    float shift=clamp(.5*tangent-y,-.012,.012)*(.66*soft*axisTrust);
                    #ifdef RCVR_TEMPORAL
                    // Opposed samples distinguish a thin rail, sight or
                    // wire from a flat area with checkerboard noise.
                    float axis=.5*abs(sums.x-sums.y);
                    float diag=.5*abs(D.x+D.w-D.y-D.z);
                    // Repeating ridges along a line (distant type, cords, grilles)
                    // survive a steadier background without boosting single points.
                    float ridge=ramp(.021,.065,max(axis,diag));
                    float2 distances=max(abs(Y.xz-y),abs(Y.yw-y));
                    float along=min(distances.x,distances.y);
                    float fineLine=ramp(.024,.068,axis)*ramp(.030,.007,along);
                    // A diagonal wire (or the wall immediately beside it)
                    // has two opposing corners which continue the centre.
                    // Suppress smoothing there without boosting the ridge:
                    // both would turn the wire into a wider shimmering line.
                    // Permit two code values of variation down the line.
                    // Require a ridge at the centre, or two comparably
                    // strong gradients on the wall beside it, to reject noise.
                    float cable=min(diag,abs(y-meanY));
                    float wire=ramp(.027,.033,max(cable,2.*turn-contrast))*ramp(.013,.009,min(corners.x,corners.y));
                    float calm=flat*neutral*(1.-wire);
                    c+=delta*(.92*calm*(1.-max(.86*ridge,fineLine)));

                    // These captures have no motion vectors. Reject both
                    // sides of moving contours and never reuse old chroma.
                    // Zero luma marks invalid history, including on cuts.
                    float current=luma(c)+shift;
                    float old=previous.Load(int3(q,0));
                    float confidence=max(soft,calm*(1.-ridge)*ramp(.086,.040,contrast));
                    float weight=.745*confidence*ramp(.042,.012,(1.+2.*soft)*abs(old-current));
                    // The preceding frame cannot add a highlight to a
                    // newly uncovered uniform wall. Bound the correction
                    // to the current neighbourhood and a few code values.
                    float limited=clamp(old,min(lo,current),max(hi,current));
                    // History is R8_UNORM. Zero is its only invalid code.
                    float correction=old>0.?clamp(limited-current,-.008,.008)*weight:0.;
                    shift+=correction;
                    nextY=confidence>.55?current+correction:0.;
                    #else
                    c+=delta*(.92*flat*neutral);
                    #endif
                    c+=shift;
                    // A staircase changes on *both* axes. The corner taps
                    // must continue these gradients across the pixel. A
                    // single-pixel wire fails that test, a square corner
                    // has three opposing diagonals. Both stay sharp.
                    float aa=0.;
                    [branch] if(turn>.16){
                        float support=saturate(6.*(turn-max(.16,.55*span)))*
                            saturate(6.*(agreement-span*span));
                        float opposed=abs(dot(D,float4(1,1,1,1))-4.*y);
                        support*=saturate(6.*(2.5*span-opposed))*neutral;
                        // At 45 degrees the average differs by half the
                        // edge contrast. Restore 1/8 coverage on each side.
                        // A 1:2 stair has two opposite corner taps and
                        // needs 1/4 coverage. Its mean is half a step away.
                        float mix=.25+.25*saturate(2.*(opposed-span));
                        aa=mix*support;
                        c=lerp(c,mean,aa);
                    }
                    // Restore soft edges after AA; keep sharpening out of
                    // luma history. Limit against the original neighbour
                    // range so a step cannot produce a bright/dark rim.
                    float gain=textureEdge*ramp(.68,.35,span);
                    float pad=0.;
                    #ifdef RCVR_TEMPORAL
                    gain=max(gain,fineLine*.67*ramp(.29,.11,span));
                    pad=.006*fineLine*(1.-textureEdge);
                    #endif
                    gain*=neutral*saturate(1.-4.*aa);
                    float center=y+shift;
                    float detail=clamp((center-meanY)*1.24,-.05,.05);
                    #ifdef RCVR_NETWORK
                    // Same 3x3 neighbourhood, same bounds and HUD rejection.
                    // Freeze the model for the session, keep it out of history.
                    // No inference on flat surfaces, HUD pixels or hard
                    // silhouettes. The old blend was exactly zero there.
                    [branch] if(gain>0. && span>.025 && span<.47){
                        float4 features=float4(y-meanY,y-.25*dot(D,float4(1,1,1,1)),contrast,turn);
                        float predicted=clamp(inferDetail(10.*features)*.1,-.05,.05);
                        float agree=predicted*detail>0.?1.:0.;
                        detail=lerp(detail,predicted,agree*ramp(.025,.065,span)*ramp(.47,.35,span));
                    }
                    #endif
                    #ifdef RCVR_FAMILY_DETAIL
                    // Recover a little more of the original contour, but
                    // never extend the range, sharpen a HUD edge, or feed
                    // the correction back into history.
                    float boost=textureEdge*ramp(.28,.11,span);
                    // A tiny change in one noisy neighbour must not switch
                    // the high-gain contour on and off. Use the same
                    // along-edge estimate that stabilized the centre.
                    // Give faint aligned detail one code of headroom while
                    // reducing the response to noise on steeper gradients.
                    float alignedLimit=min(.05,.004+.13*contrast);
                    float alignedDetail=clamp((center-meanY)*2.1,-alignedLimit,alignedLimit);
                    detail=lerp(detail*(1.+.14*boost),alignedDetail,soft*axisTrust);
                    float limit=.72+.09*boost;
                    #else
                    float limit=.72;
                    #endif
                    #if RCVR_DETAIL_LEVEL == 0
                    detail*=.55;
                    #elif RCVR_DETAIL_LEVEL == 2
                    // Coherent gradients only. Reject steep silhouettes,
                    // fine isolated points, bright HUD and noisy flats.
                    // Keep the new contrast strictly inside the same
                    // neighbourhood range as the base filter.
                    float coherent=soft*ramp(.021,.055,contrast)*ramp(.098,.064,contrast);
                    // Opposite columns, averaged along the edge, suppress
                    // tangent noise. Use the existing taps and clamp.
                    float across=abs(gradient.x)>abs(gradient.y)?sums.x:sums.y;
                    float smoothAcross=.25*across+.125*dot(D,float4(1,1,1,1));
                    float relief=clamp((center-smoothAcross)*1.22,-.046,.046);
                    detail=lerp(detail,relief,coherent*axisTrust);
                    #ifdef RCVR_FAMILY_DETAIL
                    detail*=1.+.65*faint*ramp(.082,.045,contrast)*ramp(.071,.032,max(span,diagonal));
                    #endif
                    #endif
                    c=saturate(c+gain*clamp(detail,limit*min(lo-center,0.)-pad,limit*max(hi-center,0.)+pad));
                    #ifdef RCVR_MOTION
                    saved=float4(c,1);
                    #endif
                    return float4(c<.04045 ? c/12.92 : pow(c*(1./1.055)+(.055/1.055),2.4),1);
                }
                )";
        detail.init(g,source.c_str());
    }
    // No target textures, presentation or pose packets during compilation.
    // The menu and the CPU fallback keep their lazy allocation paths.
    void prepareStereo(Graphics& g,UINT width,UINT height){
        const bool temporal=temporalEnabled&&uint64_t(width)*height<=LumaHistory::maxPixels;
        if(temporal&&motion.enabled&&!motion.failed&&!motion.params){
            try{motion.shaders(g);}
            catch(const std::exception& e){
                std::printf("MOTION disabled %s\n",e.what());
                motion.failed=true;motion.enabled=false;motion.release();
            }
        }
        prepareDetail(g,temporal);
        if(temporal&&familyDetail&&!motion.enabled)prepareDetail(g,true,true);
    }
    void copy(Graphics& g,ID3D11Texture2D* src,ID3D11Texture2D* dst,const Surface& target,DXGI_FORMAT fmt,
              const D3D11_TEXTURE2D_DESC* known=nullptr,const D3D11_VIEWPORT* region=nullptr,
              const Aperture* mask=nullptr){
        D3D11_TEXTURE2D_DESC d{};
        if(known)d=*known;else src->GetDesc(&d);
        if(!region||!temporalEnabled){history.release();motion.release();}
        const bool windowView=region&&(d.Format==DXGI_FORMAT_B8G8R8A8_UNORM||
            d.Format==DXGI_FORMAT_R8G8B8A8_UNORM)&&
            (d.BindFlags&D3D11_BIND_SHADER_RESOURCE)!=0;
        if((windowView||d.Format==DXGI_FORMAT_R10G10B10A2_UNORM)&&d.Width==target.width&&d.Height==target.height){
            // SDR game buffer. Decode once as the compositor target is sRGB.
            // The desktop menu is copied without filtering.
            // WGC and Direct use the same pass. Preserve the old shader
            // if history is switched off or the two R8 images cannot fit.
            const bool temporal=region&&temporalEnabled&&history.prepare(g,d,*region);
            const bool fixedBounds=temporal&&familyDetail&&!motion.enabled&&!mask&&prepareBounds(g,d.Width,d.Height);
            auto& detail=fixedBounds?familyPass:temporal?temporalPass:detailPass;
            if(region&&!detail.vs)prepareDetail(g,temporal,fixedBounds);
            if(!region&&!ten.vs)ten.init(g,R"(
                Texture2D<float4> img : register(t0);
                float4 vs(uint id:SV_VertexID):SV_Position {
                    return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
                }
                float4 ps(float4 p:SV_Position):SV_Target {
                    float3 c=img.Load(int3(p.xy,0)).rgb;
                    return float4(lerp(c/12.92,pow((c+0.055)/1.055,2.4),step(0.04045,c)),1);
                }
            )");
            ID3D11ShaderResourceView* input=nullptr;
            for(auto& v:direct)if(v.source==src){input=v.view.p;break;}
            if(!input){
                auto& slot=direct[next++%cacheSlots];
                hr(g.device->CreateShaderResourceView(src,nullptr,slot.view.put()),"RGB10 view");
                slot.source=src;input=slot.view.p;
            }
            auto* saved=temporal&&motion.enabled&&!mask?motion.target(g,d.Width,d.Height,*region):nullptr;
            if(region&&!mask&&motion.enabled)motion.surfaceHistory(saved!=nullptr);
            if(!saved)motion.reset();
            target.bind(g,region,temporal?history.next():nullptr,saved);
            (region?detail:ten).bind(g);g.context->IASetInputLayout(nullptr);
            if(mask&&!aperture){
                D3D11_BUFFER_DESC cb{};cb.ByteWidth=sizeof(Aperture);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
                g.device->CreateBuffer(&cb,nullptr,aperture.put());
            }
            ID3D11Buffer* frame=fixedBounds?familyBounds.p:mask?aperture.p:nullptr;
            if(mask&&frame)g.context->UpdateSubresource(frame,0,nullptr,mask,0,0);
            g.context->PSSetConstantBuffers(0,1,&frame);
            // A null SRV returns zero on the first frame and on reset.
            ID3D11ShaderResourceView* images[]={input,temporal?history.previous():nullptr};
            g.context->PSSetShaderResources(0,temporal?2:1,images);
            g.context->Draw(3,0);
            images[0]=images[1]=nullptr;
            g.context->PSSetShaderResources(0,temporal?2:1,images);
            if(temporal)history.commit();
            if(saved)motion.commit();
            return;
        }
        resetHistory();
        const bool bg=d.Format==DXGI_FORMAT_B8G8R8A8_UNORM;
        if(d.Width!=target.width||d.Height!=target.height||(!bg&&d.Format!=DXGI_FORMAT_R8G8B8A8_UNORM)||
           d.MipLevels!=1||d.ArraySize!=1||d.SampleDesc.Count!=1)fail("Unexpected capture format");
        if(fmt==(bg?DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)){
            g.context->CopyResource(dst,src);return;
        }
        if(!shader.vs)shader.init(g,R"(
            Texture2D<float4> img : register(t0);
            float4 vs(uint id:SV_VertexID):SV_Position {
                return float4(id==1 ? 3 : -1,id==2 ? 3 : -1,0,1);
            }
            float4 ps(float4 p:SV_Position):SV_Target {return float4(img.Load(int3(p.xy,0)).rgb,1);}
        )");
        if(w!=d.Width||h!=d.Height||cachedFormat!=d.Format){
            cachedFormat=d.Format;
            view.reset();
            d.Format=bg?DXGI_FORMAT_B8G8R8A8_TYPELESS:DXGI_FORMAT_R8G8B8A8_TYPELESS;
            d.MiscFlags=d.CPUAccessFlags=0;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            hr(g.device->CreateTexture2D(&d,nullptr,temp.put()),"conversion texture");
            D3D11_SHADER_RESOURCE_VIEW_DESC s{};
            s.Format=bg?DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
            s.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;s.Texture2D.MipLevels=1;
            hr(g.device->CreateShaderResourceView(temp.p,&s,view.put()),"conversion view");
            w=d.Width;h=d.Height;
        }
        g.context->CopyResource(temp.p,src);
        target.bind(g);shader.bind(g);
        g.context->IASetInputLayout(nullptr);
        g.context->PSSetShaderResources(0,1,&view.p);
        g.context->Draw(3,0);
        ID3D11ShaderResourceView* empty=nullptr;
        g.context->PSSetShaderResources(0,1,&empty);
    }
};
}
