// Simulated XR dispatch with real D3D11 swapchain textures. W is the per-eye width.
struct Images {
    host::Com<ID3D11Texture2D> buffers[2];
    unsigned phase{},acquired{},waited{},released{},index{};
    ID3D11Texture2D* last()const{return buffers[index].p;}
};
Images& images(XrSwapchain sw){return *reinterpret_cast<Images*>(sw);}

struct Display {
    host::XR x;
    XrSwapchain original{},middle{};
    unsigned phase{},created{},destroyed{},ends{},generated{},frame{};
    XrTime next{},previous{};
    bool expectMiddle{};
    const XrCompositionLayerProjectionView* reference{};
    static Display& get(XrSession session){return *reinterpret_cast<Display*>(session);}
    explicit Display(ID3D11Device* d){
        x.gfx.device.p=d;d->AddRef();
        d->GetImmediateContext(x.gfx.context.put());
        x.session=reinterpret_cast<XrSession>(this);
        x.local=reinterpret_cast<XrSpace>(&phase);
        x.format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        x.xrDestroySession=[](XrSession){return XR_SUCCESS;};
        x.xrCreateSwapchain=[](XrSession s,const XrSwapchainCreateInfo* c,XrSwapchain* out){
            auto& t=get(s);
            REQUIRE(!t.phase&&t.created<2&&c->type==XR_TYPE_SWAPCHAIN_CREATE_INFO);
            REQUIRE(c->sampleCount==1&&c->arraySize==1&&c->width==W*2&&c->height==H&&c->format==t.x.format);
            auto* p=new Images;
            for(auto& image:p->buffers)image=host::tests::texture(t.x.gfx,2*W,H,t.x.format);
            *out=reinterpret_cast<XrSwapchain>(p);
            if(t.created++)t.middle=*out;else t.original=*out;
            return XR_SUCCESS;
        };
        x.xrEnumerateSwapchainImages=[](XrSwapchain sw,uint32_t cap,uint32_t* n,XrSwapchainImageBaseHeader* dest){
            *n=2;
            if(cap){
                REQUIRE(cap==2&&dest);
                auto* out=reinterpret_cast<XrSwapchainImageD3D11KHR*>(dest);
                for(unsigned i=0;i<2;++i){
                    REQUIRE(out[i].type==XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR);
                    out[i].texture=images(sw).buffers[i].p;
                }
            }
            return XR_SUCCESS;
        };
        x.xrDestroySwapchain=[](XrSwapchain sw){
            auto& p=images(sw);
            REQUIRE(!p.phase&&p.acquired==p.waited&&p.waited==p.released);
            delete &p;
            return XR_SUCCESS;
        };
        x.xrAcquireSwapchainImage=[](XrSwapchain sw,const XrSwapchainImageAcquireInfo* a,uint32_t* i){
            auto& p=images(sw);
            REQUIRE(!p.phase&&a->type==XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO);
            p.phase=1;*i=p.index=p.acquired++%2;
            return XR_SUCCESS;
        };
        x.xrWaitSwapchainImage=[](XrSwapchain sw,const XrSwapchainImageWaitInfo* w){
            auto& p=images(sw);
            REQUIRE(p.phase==1&&w->type==XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO&&w->timeout>0);
            p.phase=2;++p.waited;return XR_SUCCESS;
        };
        x.xrReleaseSwapchainImage=[](XrSwapchain sw,const XrSwapchainImageReleaseInfo* r){
            auto& p=images(sw);
            REQUIRE(p.phase==2&&r->type==XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO);
            p.phase=0;++p.released;return XR_SUCCESS;
        };
        x.xrWaitFrame=[](XrSession s,const XrFrameWaitInfo* wait,XrFrameState* state){
            auto& t=get(s);
            REQUIRE(!t.phase&&wait->type==XR_TYPE_FRAME_WAIT_INFO&&state->type==XR_TYPE_FRAME_STATE);
            REQUIRE(!t.previous||t.next==t.previous+interval);
            state->predictedDisplayPeriod=interval;
            state->predictedDisplayTime=t.next;
            state->shouldRender=XR_TRUE;
            t.phase=1;return XR_SUCCESS;
        };
        x.xrBeginFrame=[](XrSession s,const XrFrameBeginInfo* begin){
            auto& t=get(s);
            REQUIRE(t.phase==1&&begin->type==XR_TYPE_FRAME_BEGIN_INFO);
            t.phase=2;return XR_SUCCESS;
        };
        x.xrEndFrame=[](XrSession s,const XrFrameEndInfo* e){
            auto& t=get(s);
            REQUIRE(t.phase==2&&e->type==XR_TYPE_FRAME_END_INFO&&e->displayTime==t.next);
            REQUIRE(e->layerCount==1&&e->environmentBlendMode==host::opaque&&e->layers&&e->layers[0]);
            auto* p=reinterpret_cast<const XrCompositionLayerProjection*>(e->layers[0]);
            REQUIRE(p->type==XR_TYPE_COMPOSITION_LAYER_PROJECTION&&p->space==t.x.local&&p->viewCount==2&&p->views);
            auto sw=t.expectMiddle?t.middle:t.original;
            REQUIRE(!images(sw).phase&&images(sw).released>0);
            const float sample=t.frame-(t.expectMiddle?.5f:0.f);
            for(unsigned eye=0;eye<2;++eye){
                const auto& v=p->views[eye];
                REQUIRE(v.type==XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW&&!v.next);
                REQUIRE(v.subImage.swapchain==sw&&!v.subImage.imageArrayIndex);
                auto& r=v.subImage.imageRect;
                if(t.reference){
                    const auto& wanted=t.reference[eye];
                    const auto& crop=wanted.subImage.imageRect;
                    REQUIRE(r.offset.x==crop.offset.x&&r.offset.y==crop.offset.y&&
                            r.extent.width==crop.extent.width&&r.extent.height==crop.extent.height);
                    const auto& a=v.pose.position;const auto& b=wanted.pose.position;
                    const auto& q=v.pose.orientation;const auto& u=wanted.pose.orientation;
                    REQUIRE(std::abs(a.x-b.x)+std::abs(a.y-b.y)+std::abs(a.z-b.z)<.000001f);
                    REQUIRE(std::abs(std::abs(q.x*u.x+q.y*u.y+q.z*u.z+q.w*u.w)-1.f)<.000001f);
                    REQUIRE(!std::memcmp(&v.fov,&wanted.fov,sizeof(XrFovf)));
                    continue;
                }
                REQUIRE(r.offset.x==int(eye*W)&&r.offset.y==3&&r.extent.width==int(W)&&r.extent.height==int(H)-6);
                REQUIRE(std::abs(v.pose.position.x-((eye?.032f:-.032f)+.002f*sample))<.000001f);
                REQUIRE(std::abs(v.pose.position.z+.006f*sample)<.000001f);
                REQUIRE(std::abs(v.fov.angleLeft-(-.9f+.08f*eye))<.000001f);
                REQUIRE(std::abs(v.pose.orientation.y-std::sin(sample*.004f))<.000001f);
            }
            ++t.ends;
            if(t.expectMiddle)++t.generated;
            t.previous=t.next;t.phase=0;
            return XR_SUCCESS;
        };
    }
};
