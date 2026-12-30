#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <dxgi1_4.h>
#include "coverage.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>

namespace {
namespace md=rcvr::fg::metadata;
namespace cv=md::coverage;
namespace ps=md::passes;
template<class T>using Ref=Microsoft::WRL::ComPtr<T>;
#define REQUIRE(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
#define OK(x) do{auto hr_=(x);if(hr_!=S_OK){std::fprintf(stderr,"HRESULT %08lx line %d: %s\n",(unsigned long)hr_,__LINE__,#x);std::exit(1);}}while(false)

enum class Pattern{sky,empty,late,invalid,duplicate,missingMV,stale,real};
struct Warp {
    Ref<ID3D12Device> d;
    Ref<ID3D12CommandQueue> queue;
    Ref<ID3D12CommandAllocator> alloc;
    Ref<ID3D12GraphicsCommandList> cmd;
    Ref<ID3D12Fence> produced;
    cv::Probe probe;
    uint64_t ordinal{};
    Warp(){
        Ref<IDXGIFactory4> factory;
        OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
        Ref<IDXGIAdapter1> adapter;
        OK(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter)));
        DXGI_ADAPTER_DESC1 desc{};
        OK(adapter->GetDesc1(&desc));
        REQUIRE(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE);
        OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
        D3D12_COMMAND_QUEUE_DESC q{};
        OK(d->CreateCommandQueue(&q,IID_PPV_ARGS(&queue)));
        OK(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(&alloc)));
        OK(d->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd)));
        OK(cmd->Close());OK(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&produced)));
        Ref<ID3DBlob> diagnostics;
        auto hr=probe.init(d.Get(),&diagnostics);
        if(diagnostics)std::fprintf(stderr,"%s\n",(const char*)diagnostics->GetBufferPointer());
        OK(hr);
    }
    void start(){
        OK(alloc->Reset());OK(cmd->Reset(alloc.Get(),nullptr));
    }
    void execute(){
        OK(cmd->Close());
        ID3D12CommandList* lists[]{cmd.Get()};
        queue->ExecuteCommandLists(1,lists);
    }
    void upload(const ps::Candidate& s,bool depth,Pattern pattern,const std::string& path,
                Ref<ID3D12Resource>& texture,Ref<ID3D12Resource>& staging){
        D3D12_HEAP_PROPERTIES heap{};heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;desc.Width=s.atlasWidth;desc.Height=s.atlasHeight;
        desc.MipLevels=desc.DepthOrArraySize=1;desc.SampleDesc.Count=1;
        desc.Format=depth?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R16G16B16A16_UNORM;
        OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(&texture)));
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
        d->GetCopyableFootprints(&desc,0,1,0,&fp,nullptr,nullptr,nullptr);
        const auto pitch=fp.Footprint.RowPitch;
        heap.Type=D3D12_HEAP_TYPE_UPLOAD;
        desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Width=uint64_t(pitch)*s.atlasHeight;desc.Height=1;
        desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;desc.Format=DXGI_FORMAT_UNKNOWN;
        OK(d->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,D3D12_RESOURCE_STATE_GENERIC_READ,nullptr,IID_PPV_ARGS(&staging)));
        void* data{};D3D12_RANGE empty{0,0};
        OK(staging->Map(0,&empty,&data));
        auto dst=static_cast<char*>(data);
        if(pattern==Pattern::real){
            std::ifstream in(path,std::ios::binary|std::ios::ate);
            REQUIRE(in);
            const auto used=s.atlasWidth*(depth?4:8);
            auto srcPitch=unsigned(in.tellg()/std::streamoff(s.atlasHeight));
            REQUIRE(srcPitch>=used&&srcPitch<=used+512&&in.tellg()==std::streamoff(srcPitch)*s.atlasHeight);
            for(unsigned y=0;y<s.atlasHeight;++y){
                in.seekg(std::streamoff(y)*srcPitch);REQUIRE(in.read(dst+y*pitch,used));
            }
        }else{
            std::memset(dst,0xff,size_t(desc.Width)); // NaN padding and gap
            for(unsigned eye=0;eye<2;++eye)for(unsigned y=0;y<s.height;++y)for(unsigned x=0;x<s.width;++x){
                auto off=eye*s.x+x;
                bool visible=pattern!=Pattern::empty&&y>s.height*3/4;
                bool moving=visible&&x>s.width/2&&x<s.width*2/3;
                if(pattern==Pattern::late&&eye&&!moving)visible=false;
                if(depth){
                    const float z=visible?(eye&&pattern!=Pattern::duplicate?.3f:.2f):0.f;
                    if(pattern!=Pattern::invalid||!eye)std::memcpy(dst+y*pitch+off*4,&z,4);
                }else{
                    uint64_t value=moving&&!(eye&&pattern==Pattern::missingMV)?0x7fff8222ull:0ull;
                    std::memcpy(dst+y*pitch+off*8,&value,8);
                }
            }
        }
        staging->Unmap(0,nullptr);
        D3D12_TEXTURE_COPY_LOCATION to{},from{};
        to.pResource=texture.Get();from.pResource=staging.Get();
        from.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;from.PlacedFootprint=fp;
        cmd->CopyTextureRegion(&to,0,0,0,&from,nullptr);
        D3D12_RESOURCE_BARRIER transition{};
        transition.Transition={texture.Get(),0,D3D12_RESOURCE_STATE_COPY_DEST,rcvr::readout::planes::read};
        cmd->ResourceBarrier(1,&transition);
    }
    void test(Pattern pattern,cv::Reason expected,bool ub=false,
              const std::string& z={},const std::string& mv={}){
        ps::Selection candidate{};
        auto& scene=candidate.scene;
        scene=pattern!=Pattern::real?ps::Candidate{1,2,3,507,495,405,1024,432,ps::Layout::sixTargets}:
            ub?ps::Candidate{1,2,3,2112,2112,2376,4224,2376,ps::Layout::separateVelocity}:
               ps::Candidate{1,2,3,1412,1409,1585,2824,1588,ps::Layout::sixTargets};
        const ps::Frame f{1,2,3,++ordinal,unsigned(ordinal)};
        candidate.z={f,4,1,3,16,0x60};
        candidate.mv={f,5,2,4,4,ub?8u:0x40u};
        candidate.rgb={f,6,3,5,4,ub?0x40u:0xc0u};
        candidate.queue=10;
        Ref<ID3D12Resource> depth,motion,uploads[2];
        start();
        upload(scene,true,pattern,z,depth,uploads[0]);
        upload(scene,false,pattern,mv,motion,uploads[1]);
        rcvr::readout::PlaneView view{depth.Get(),motion.Get(),rcvr::readout::planes::read,ordinal,produced.Get()};
        REQUIRE(probe.record(cmd.Get(),candidate,view)==E_PENDING);
        execute();OK(queue->Signal(produced.Get(),ordinal));
        auto stop=GetTickCount64()+6000;
        while(produced->GetCompletedValue()<ordinal){REQUIRE(GetTickCount64()<stop);Sleep(1);}
        start();
        auto bad=view;bad.state=D3D12_RESOURCE_STATE_COPY_SOURCE;
        REQUIRE(probe.record(cmd.Get(),candidate,bad)==E_INVALIDARG);
        bad=view;bad.velocity=depth.Get();
        REQUIRE(probe.record(cmd.Get(),candidate,bad)==E_INVALIDARG);
        bad=view;--bad.ordinal;
        REQUIRE(probe.record(cmd.Get(),candidate,bad)==E_INVALIDARG);
        auto wrong=candidate;wrong.scene.x=scene.atlasWidth;
        REQUIRE(probe.record(cmd.Get(),wrong,view)==E_INVALIDARG);
        if(pattern==Pattern::sky){
            OK(probe.record(cmd.Get(),candidate,view));
            OK(cmd->Close());OK(probe.discardUnsubmitted());start();
        }
        OK(probe.record(cmd.Get(),candidate,view));
        REQUIRE(probe.record(cmd.Get(),candidate,view)==E_PENDING);
        cv::Report report{};
        REQUIRE(probe.poll(candidate,report)==E_PENDING);
        execute();OK(probe.submitted(queue.Get()));
        REQUIRE(probe.discardUnsubmitted()==E_UNEXPECTED);
        wrong=candidate;++wrong.z.frame.at;
        REQUIRE(probe.poll(wrong,report)==E_INVALIDARG);
        if(pattern==Pattern::stale)OK(produced->Signal(++ordinal));
        HRESULT hr;
        while((hr=probe.poll(candidate,report))==E_PENDING){REQUIRE(GetTickCount64()<stop);Sleep(1);}
        if(pattern==Pattern::stale){
            REQUIRE(hr==E_INVALIDARG&&!report.depthEyes&&!report.motionEyes);
            return;
        }
        OK(hr);
        auto& c=report.counts;
        std::printf("WARP %-42s depth=%u/%u static=%u/%u mv=%u/%u disjoint=%u reason=%u\n",
            z.c_str(),c.depth[0],c.depth[1],c.background[0],c.background[1],c.motion[0],c.motion[1],c.disjoint,unsigned(report.reason));
        REQUIRE(report.frame.same(f)&&report.reason==expected);
        if(expected==cv::Reason::clear)REQUIRE(report.depthEyes==3&&report.motionEyes==3);
        else REQUIRE(report.depthEyes==0&&report.motionEyes==0);
        REQUIRE(probe.poll(candidate,report)==E_UNEXPECTED);
    }
};
}
int main(int argc,char** argv){
    Warp w;
    w.test(Pattern::sky,cv::Reason::clear);
    w.test(Pattern::empty,cv::Reason::emptyDepth);
    w.test(Pattern::late,cv::Reason::partialDepth);
    w.test(Pattern::invalid,cv::Reason::badDepth);
    w.test(Pattern::duplicate,cv::Reason::duplicate);
    w.test(Pattern::missingMV,cv::Reason::emptyMotion);
    w.test(Pattern::stale,cv::Reason::unknown);
    if(argc==3){
        for(unsigned j=0;j<2;++j)for(unsigned sample=0;sample<2;++sample){
            auto prefix=std::string(argv[1+j])+(j?"/ub-":"/rc-");
            auto suffix=std::to_string(sample)+".raw";
            auto motion=prefix+(j?"mvbase":"mv")+suffix;
            w.test(Pattern::real,cv::Reason::noBackground,j!=0,prefix+"z"+suffix,motion);
            w.test(Pattern::real,cv::Reason::partialDepth,j!=0,prefix+"zlate"+suffix,motion);
            w.test(Pattern::real,cv::Reason::clear,j!=0,prefix+"zlast"+suffix,motion);
        }
    }else REQUIRE(argc==1);
    std::printf("PASS WARP only, %u samples per eye, %zu bytes per readback\n",cv::samples,sizeof(cv::Counts)*cv::tiles);
}
