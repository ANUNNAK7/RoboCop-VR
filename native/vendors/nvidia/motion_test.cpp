#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <dxgi1_4.h>
#include "motion.hpp"
#include <cstdio>
#include <cwchar>
#include <algorithm>
#include <vector>

namespace {
using namespace rcvr;
template<class T> using Ref = Microsoft::WRL::ComPtr<T>;
#define CHECK(expr) do { if (!(expr)) { std::printf("check failed on line %d\n",__LINE__);return 1; } } while (false)
#define OK(expr) do { const auto result_ = (expr);if (result_ != S_OK) { std::printf("line=%d hr=%08lx\n",__LINE__,static_cast<unsigned long>(result_));return 1; } } while (false)
constexpr auto readState = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
constexpr auto src = D3D12_RESOURCE_STATE_COPY_SOURCE, dst = D3D12_RESOURCE_STATE_COPY_DEST;

struct Raw {
    const unsigned char* data{};
    HANDLE file{INVALID_HANDLE_VALUE},mapping{};
    ~Raw() {
        if (data) UnmapViewOfFile(data);
        if (mapping) CloseHandle(mapping);
        if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    }
    bool open(const wchar_t* path,UINT bytes) {
        file = CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
        LARGE_INTEGER size{};
        if (file == INVALID_HANDLE_VALUE || !GetFileSizeEx(file,&size) || size.QuadPart != bytes) return false;
        mapping = CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr);
        if (mapping) data = static_cast<const unsigned char*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,bytes));
        return data != nullptr;
    }
};

using M = float[4][4];
bool inverse(const M& a,const M& b) {
    for(unsigned i=0;i<4;++i)for(unsigned j=0;j<4;++j){
        double v=0;
        for(unsigned k=0;k<4;++k)v+=double(a[i][k])*b[k][j];
        if(!(std::abs(v-(i==j))<1e-5))return false;
    }
    return true;
}
struct Capture {
    fg::Stage stage;
    Ref<ID3D12CommandQueue> queue;
    Ref<ID3D12Fence> fence;
    nvidia::Camera fit[2]{};
    double delta[2]{};
    UINT first{};
    int init(ID3D12Device* d,wchar_t** argv) {
        first=std::wcstoul(argv[8],nullptr,10);
        const auto nearZ=std::wcstod(argv[9],nullptr);
        for(int i=0;i<2;++i)delta[i]=std::wcstod(argv[10+i],nullptr);
        CHECK(first && first<UINT_MAX && nearZ>0 && nearZ<100 && std::abs(delta[0])<=2 && std::abs(delta[1])<=2);
        unsigned at=12;
        for(auto& c:fit) {
            for(M* m:{&c.viewToClip,&c.clipToView,&c.clipToPrevious,&c.previousToClip})
                for(auto& row:*m)for(auto& scalar:row){
                    const auto* start=argv[at++];
                    wchar_t* end{};
                    scalar=std::wcstof(start,&end);
                    CHECK(start!=end && !*end && std::isfinite(scalar));
                }
            CHECK(inverse(c.viewToClip,c.clipToView) && inverse(c.clipToPrevious,c.previousToClip));
            CHECK(std::abs(c.viewToClip[3][2]-nearZ)<1e-6);
            c.nearPlane=float(nearZ); c.farPlane=100000;
            c.fovRadians=2*std::atan(1.f/c.viewToClip[1][1]);
            c.aspect=c.viewToClip[1][1]/c.viewToClip[0][0];
            c.up[1]=c.forward[2]=c.right[0]=1;
        }
        CHECK(std::memcmp(fit[0].clipToPrevious,fit[1].clipToPrevious,sizeof(M)));
        D3D12_COMMAND_QUEUE_DESC qd{};
        OK(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
        OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
        return 0;
    }
};

// Evaluate every eligible pixel on held-out tiles, not only the solver's
// subsample. Use the actual WARP output to address the previous depth plane.
// The measured temporal sampling delta belongs only in this comparison.
struct Residual {
    std::vector<float> errors,identity;
    unsigned close{};
    void sample(UINT x,UINT y,UINT w,UINT h,const float* now,const float* old,UINT stride,
                double dx,double dy,double projectedDepth) {
        if(!x || !y || x+1>=w || y+1>=h || ((x/32+y/32)&1)==0)return;
        const double z=now[x],l=now[x-1],r=now[x+1],u=*(now+x-stride),v=now[x+stride];
        const double g=.5*std::hypot(l-r,u-v);
        if(!(z>0 && g>z*1e-5 && g<z*.02 && std::abs(l+r-2*z)+std::abs(u+v-2*z)<.04*g))return;
        identity.push_back(float(std::abs(old[y*stride+x]-z)/g));
        const double a=x+dx,b=y+dy;
        double e=1e6;
        if(a>=0 && a<w-1 && b>=0 && b<h-1){
            const UINT i=UINT(a),j=UINT(b);
            const double tx=a-i,ty=b-j;
            auto* p=old+j*stride+i;
            const double value=(p[0]*(1-tx)+p[1]*tx)*(1-ty)+(p[stride]*(1-tx)+p[stride+1]*tx)*ty;
            e=std::abs(value-projectedDepth)/g;
        }
        errors.push_back(float(e));
        close+=e<.25;
    }
    bool check() {
        if(errors.size()<500)return false;
        auto median=[](auto& v){
            auto mid=v.begin()+v.size()/2;
            std::nth_element(v.begin(),mid,v.end());
            return *mid;
        };
        const float neutral=median(identity),fitted=median(errors);
        double percent=100.*close/errors.size();
        std::printf("  heldOut=%zu medianIdentityPx=%.7f medianWarpPx=%.7f underQuarter=%.4f%%\n",
            errors.size(),neutral,fitted,percent);
        return fitted<neutral && fitted<.15 && percent>60;
    }
};

int run(ID3D12Device* d,Capture& test,const wchar_t* name,const wchar_t* motion,const wchar_t* depth,
        UINT pitch,UINT zp,const wchar_t* previous) {
    const bool rc = !std::wcscmp(name,L"rc");
    CHECK(rc || !std::wcscmp(name,L"ub"));
    const UINT w=rc?1409:2112,h=rc?1585:2376,aw=rc?2824:4224,ah=rc?1588:2376,rx=rc?1412:2112;
    const UINT outPitch=(w*8+255)&~255u, outBytes=(outPitch*h+511)&~511u;
    CHECK(pitch >= aw*8 && pitch < aw*8+512 && pitch%256 == 0);
    CHECK(zp >= aw*4 && zp < aw*4+512 && zp%256 == 0);
    const auto offset=(pitch*ah+511)&~511u;
    Raw mv,z,old;
    CHECK(mv.open(motion,pitch*ah));
    CHECK(z.open(depth,zp*ah));
    if(previous)CHECK(old.open(previous,zp*ah));
    amd::Config cfg{{2112,2376},{w,h},DXGI_FORMAT_R10G10B10A2_UNORM,true,true,false};
    fg::Atlas a{};
    CHECK(!nvidia::rawRegions(a,cfg,aw,ah,rc ? w : w+3));
    CHECK(!nvidia::rawRegions(a,cfg,aw-1,ah,rx));
    CHECK(nvidia::rawRegions(a,cfg,aw,ah,rx) && !a.verifiedMotion);
    a.hudless = a.verifiedMotion = true; // Offline QA fixture only.
    a.deltaMs=27.78f; a.unitsToMeters=.01f;
    const UINT id=test.first+(previous?1u:0u);
    for (auto& s : a.stamps) s={1,id};
    for (unsigned i=0;i<2;++i) {
        a.cameraStamp[i]=a.stamps[0];
        auto& c=a.cameras[i];
        c=test.fit[i];
        // No frame 35 is available. Warm up on 36, then use the exact
        // fitted 37 -> 36 matrix for each eye on the adjacent capture.
        if(!previous)for(unsigned j=0;j<4;++j)for(unsigned k=0;k<4;++k)
            c.clipToPrevious[j][k]=c.previousToClip[j][k]=float(j==k);
        std::memcpy(a.regions[i].clipToPrevious,c.clipToPrevious,sizeof(c.clipToPrevious));
    }
    if(!previous)OK(test.stage.init(d,cfg));
    auto& queue=test.queue;
    auto& fence=test.fence;
    auto qd=queue->GetDesc();
    Ref<ID3D12CommandAllocator> alloc;
    OK(d->CreateCommandAllocator(qd.Type,IID_PPV_ARGS(&alloc)));
    Ref<ID3D12GraphicsCommandList> cmd;
    OK(d->CreateCommandList(0,qd.Type,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd)));
    Ref<ID3D12Resource> upload,readback,color,velocity,ds;
    auto make=[&](auto& r,UINT width,UINT height,DXGI_FORMAT fmt,D3D12_RESOURCE_STATES state,
                  D3D12_HEAP_TYPE kind=D3D12_HEAP_TYPE_DEFAULT){
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type=kind;heap.CreationNodeMask=heap.VisibleNodeMask=1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=height==1?D3D12_RESOURCE_DIMENSION_BUFFER:D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        if(height==1)desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Width=width;desc.Height=height;desc.Format=fmt;
        desc.SampleDesc.Count=desc.MipLevels=desc.DepthOrArraySize=1;
        return d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,IID_PPV_ARGS(&r));
    };
    OK(make(color,4224,2376,cfg.colorFormat,src));
    OK(make(velocity,aw,ah,DXGI_FORMAT_R16G16B16A16_UNORM,dst));
    OK(make(ds,aw,ah,DXGI_FORMAT_R32_FLOAT,dst));
    OK(make(upload,offset+zp*ah,1,DXGI_FORMAT_UNKNOWN,D3D12_RESOURCE_STATE_GENERIC_READ,D3D12_HEAP_TYPE_UPLOAD));
    OK(make(readback,outBytes*2,1,DXGI_FORMAT_UNKNOWN,dst,D3D12_HEAP_TYPE_READBACK));
    D3D12_RANGE empty{0,0};
    unsigned char* ptr{};
    OK(upload->Map(0,&empty,reinterpret_cast<void**>(&ptr)));
    std::memcpy(ptr,mv.data,pitch*ah);
    std::memcpy(ptr+offset,z.data,zp*ah);
    upload->Unmap(0,nullptr);
    auto copy=[&](ID3D12Resource* tex,UINT start,UINT row,bool restore){
        auto spec=tex->GetDesc();
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={tex,0,restore?dst:readState,restore?readState:src};
        D3D12_TEXTURE_COPY_LOCATION buf{},image{};
        image.pResource=tex;
        buf.pResource=restore?upload.Get():readback.Get();
        buf.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
        buf.PlacedFootprint={start,{spec.Format,UINT(spec.Width),spec.Height,1,row}};
        if(!restore)cmd->ResourceBarrier(1,&b);
        cmd->CopyTextureRegion(restore?&image:&buf,0,0,0,restore?&buf:&image,nullptr);
        if(!restore)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        cmd->ResourceBarrier(1,&b);
    };
    copy(velocity.Get(),0,pitch,true);
    copy(ds.Get(),offset,zp,true);
    a.velocity=amd::Texture::owned(velocity.Get(),d,readState);
    a.depth=amd::Texture::owned(ds.Get(),d,readState);
    a.color=amd::Texture::owned(color.Get(),d,src);
    amd::Pair pair{};
    const UINT64 signal=previous?2:1;
    CHECK(fence->GetCompletedValue()==signal-1);
    OK(test.stage.record(a,amd::List::owned(cmd.Get(),d),signal-1,signal,pair));
    const nvidia::Output flags[2]{};
    auto inputs=fg::Stage::asNvidia(pair,a,flags);
    for(unsigned i=0;i<2;++i){
        const auto& e=inputs.eyes[i];
        CHECK(e.frame==id && e.cut==!previous && e.index==i && !e.motion.x && !e.motion.y && e.motion.state==readState);
        CHECK(e.motionToPixels[0]==1 && e.motionToPixels[1]==1 && e.motion.resource==pair.eyes[i].motion.resource);
        CHECK(!std::memcmp(&e.camera,&a.cameras[i],sizeof(e.camera)));
        CHECK(e.motion.resource->GetDesc().Format==DXGI_FORMAT_R32G32_FLOAT);
        copy(e.motion.resource,i*outBytes,outPitch,false);
    }
    OK(cmd->Close());
    ID3D12CommandList* lists[]{cmd.Get()};
    queue->ExecuteCommandLists(1,lists);
    OK(queue->Signal(fence.Get(),signal));
    const auto end=GetTickCount64()+15000;
    while(fence->GetCompletedValue()<signal && GetTickCount64()<end) Sleep(1);
    CHECK(fence->GetCompletedValue()==signal);
    OK(readback->Map(0,nullptr,reinterpret_cast<void**>(&ptr)));
    auto decode=[](UINT raw,double scale){
        // Independent double reference in integer UNORM units.
        const double n=(double(raw)-32767.)/(65535.*.2495);
        return n*std::abs(n)*scale*.25;
    };
    for(unsigned i=0;i<2;++i){
        const UINT origin=i?rx:0;
        UINT active=0, written=0;
        double maxError[2]{};
        const auto& m=a.cameras[i].clipToPrevious;
        Residual residual;
        for(UINT y=0;y<h;++y){
            auto* in=reinterpret_cast<const uint16_t*>(mv.data+y*pitch)+4*origin;
            auto* drow=reinterpret_cast<const float*>(z.data+y*zp)+origin;
            auto* out=reinterpret_cast<const float*>(ptr+outBytes*i+y*outPitch);
            for(UINT x=0;x<w;++x){
                UINT u=in[x*4],v=in[x*4+1];
                double vx{},vy{};
                CHECK(drow[x]>=0 && drow[x]<=1);
                if(u){
                    vx=decode(u,-double(w));
                    vy=decode(v,h);
                }else if(previous){
                    const double nx=(x+.5)*2/w-1,ny=1-(y+.5)*2/h;
                    auto transform=[&](unsigned col){
                        return nx*m[0][col]+ny*m[1][col]+double(drow[x])*m[2][col]+m[3][col];
                    };
                    const auto q=transform(3);
                    CHECK(q>1e-6);
                    vx=(transform(0)/q-nx)*.5*w;
                    vy=(ny-transform(1)/q)*.5*h;
                    if(!v)residual.sample(x,y,w,h,drow,reinterpret_cast<const float*>(old.data)+origin,
                        zp/4,out[2*x]+test.delta[0],out[2*x+1]+test.delta[1],transform(2)/q);
                }
                const double dx=std::abs(vx-out[2*x]),dy=std::abs(vy-out[2*x+1]);
                CHECK(dx<=.0015 && dy<=.0015);
                auto& peak=maxError[u==0];
                peak=(std::max)(peak,(std::max)(dx,dy));
                written+=u!=0;
                active+=u&&(std::abs(vx)>1. || std::abs(vy)>1.);
            }
        }
        std::printf("%ls frame=%u %c origin=%u %ux%u written=%u moving=%u fallback=%u maxMvPx=%.7f maxBgPx=%.7f\n",
            name,id,i?'R':'L',origin,w,h,written,active,w*h-written,maxError[0],maxError[1]);
        CHECK(written && written<w*h);
        if(previous)CHECK(active && residual.check());
    }
    readback->Unmap(0,&empty);
    return 0;
}
}

int wmain(int argc,wchar_t** argv) {
    CHECK(argc==140);
    Ref<IDXGIFactory4> factory;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
    DXGI_ADAPTER_DESC1 desc{};
    OK(adapter->GetDesc1(&desc));
    CHECK(desc.VendorId==0x1414 && (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE));
    Ref<ID3D12Device> d;
    OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    Capture capture;
    CHECK(!capture.init(d.Get(),argv));
    const UINT pitch=std::wcstoul(argv[6],nullptr,10),zp=std::wcstoul(argv[7],nullptr,10);
    CHECK(!run(d.Get(),capture,argv[1],argv[2],argv[3],pitch,zp,nullptr));
    return run(d.Get(),capture,argv[1],argv[4],argv[5],pitch,zp,argv[3]);
}
