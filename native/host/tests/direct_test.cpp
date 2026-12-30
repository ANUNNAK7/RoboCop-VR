// Real D3D12 queue and D3D11 consumer, no window or headset required.
#include "../direct.hpp"
#include "../render.hpp"
#include "../../direct/producer.hpp"
using namespace host;
#define EXPECT(c) do{if(!(c))fail(#c);}while(false)

struct Source {
    Com<ID3D12Device> device;
    Com<ID3D12CommandQueue> queue;
    Com<ID3D12Fence> idle;
    Com<ID3D12Resource> image;
    Com<ID3D12DescriptorHeap> heap;
    Com<ID3D12CommandAllocator> alloc;
    Com<ID3D12GraphicsCommandList> list;
    UINT64 ticket=0;
    bool submitted=false;
    // The consumer may return an older completed slot while one or two
    // producer copies still refer to the current source texture. Wait for
    // our own queue tail before replacing any D3D12 draw resources. This
    // bounded drain is only for the hardware test, never a game frame.
    bool drain() noexcept {
        if(!submitted)return true;
        if(FAILED(queue->Signal(idle.p,++ticket)))return false;
        const auto limit=Clock::now()+std::chrono::milliseconds(1500);
        for(;;){
            const auto completed=idle->GetCompletedValue();
            if(completed==UINT64_MAX)return false;
            if(completed>=ticket){submitted=false;return true;}
            if(Clock::now()>=limit)return false;
            Sleep(1);
        }
    }
    void abandon() noexcept {
        // A timeout or failed Signal gives no proof of completion. The
        // standalone process exits on this error. Keep all references
        // until process teardown, including on exception unwinding.
        submitted=false;
        list.p=nullptr;alloc.p=nullptr;heap.p=nullptr;image.p=nullptr;
        idle.p=nullptr;queue.p=nullptr;device.p=nullptr;
    }
    ~Source(){if(!drain())abandon();}
    void finish(){
        if(!drain()){abandon();fail("test source queue did not drain");}
    }
    void init(){
        hr(D3D12CreateDevice(nullptr,D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(device.put())),"device");
        D3D12_COMMAND_QUEUE_DESC q{};
        hr(device->CreateCommandQueue(&q,IID_PPV_ARGS(queue.put())),"queue");
        hr(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(idle.put())),"source fence");
        D3D12_DESCRIPTOR_HEAP_DESC desc{D3D12_DESCRIPTOR_HEAP_TYPE_RTV,1};
        hr(device->CreateDescriptorHeap(&desc,IID_PPV_ARGS(heap.put())),"heap");
    }
    void draw(UINT w,UINT h,DXGI_FORMAT format,unsigned id){
        finish();
        D3D12_HEAP_PROPERTIES heapProps{};heapProps.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC tex{};
        tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Width=w;tex.Height=h;
        tex.DepthOrArraySize=tex.MipLevels=tex.SampleDesc.Count=1;
        tex.Format=format;tex.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        hr(device->CreateCommittedResource(&heapProps,D3D12_HEAP_FLAG_NONE,&tex,D3D12_RESOURCE_STATE_RENDER_TARGET,
            nullptr,IID_PPV_ARGS(image.put())),"target");
        hr(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,IID_PPV_ARGS(alloc.put())),"alloc");
        hr(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,alloc.p,nullptr,IID_PPV_ARGS(list.put())),"list");
        auto view=heap->GetCPUDescriptorHandleForHeapStart();
        device->CreateRenderTargetView(image.p,nullptr,view);
        const float red[]={1,0,0,1},blue[]={0,0,1,1},white[]={1,1,1,1};
        D3D12_RECT rect{LONG(w/2),0,LONG(w),LONG(h)};
        list->ClearRenderTargetView(view,red,0,nullptr);
        list->ClearRenderTargetView(view,blue,1,&rect);
        unsigned bits=0xb20000|(id<<8)|(255-id);
        const LONG y=marker::row(h);
        for(int i=0;i<24;++i)if(bits&(1<<(23-i))){
            const LONG x=marker::col(w,i);
            rect={x-1,y,x+2,y+1};
            list->ClearRenderTargetView(view,white,1,&rect);
        }
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={image.p,0,D3D12_RESOURCE_STATE_RENDER_TARGET,D3D12_RESOURCE_STATE_PRESENT};
        list->ResourceBarrier(1,&b);hr(list->Close(),"close");
        ID3D12CommandList* batch[]={list.p};queue->ExecuteCommandLists(1,batch);
        submitted=true;
    }
};
static void test(){
    for(UINT w=320;w<=16384;++w){
        const auto r=marker::strip(w,1080);
        EXPECT(r.y==marker::row(1080)&&r.left<r.right&&r.right<=w);
        EXPECT((r.right-r.left)*5<w);
        for(int i=0;i<24;++i){
            const auto x=marker::col(w,i);
            EXPECT(x-1>=r.left&&x+1<r.right);
        }
    }
    Graphics g;
    hr(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,g.device.put(),nullptr,g.context.put()),"D3D11");
    Source src;src.init();Direct input;
    input.start(GetCurrentProcessId(),nullptr);
    direct::Producer producer;
    Blit blit;
    for(UINT k=0;k<6;++k){
        UINT w=k==1?1920:k==4?1919:k==5?1023:1280,h=k==1?1080:720;
        const auto format=k>=3?DXGI_FORMAT_R10G10B10A2_UNORM:
                          (k?DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_B8G8R8A8_UNORM);
        src.draw(w,h,format,29+k);
        auto push=[&](){auto r=producer.present(src.queue.p,src.image.p);hr(r,"publish");return r;};
        for(int i=0;i<direct::ringSize;i++)EXPECT(push()==S_OK);
        EXPECT(push()==S_FALSE);
        // Force the D3D11 non-blocking readback fallback, including on
        // machines with D3D12 mapped heaps. Use a non-aligned width.
        if(k==5)direct::store(input.link->rows,0);
        auto start=Clock::now();
        for(unsigned j=0;j<128;++j){
            int code=0;
            ID3D11Texture2D* tex=nullptr;
            const auto deadline=Clock::now()+std::chrono::seconds(3);
            do{
                if(j)push();
                tex=input.receive(g,code);
                if(Clock::now()>deadline)fail("shared timeout");
                if(!tex)SwitchToThread();
            }while(!tex);
            EXPECT(code==int(29+k));
            if(!j){
                EXPECT(input.width==w&&input.greenShift==(k>=3?12u:8u));
                if(k==5)EXPECT(!input.rows);
                Com<ID3D11Texture2D> check;
                D3D11_TEXTURE2D_DESC d{};tex->GetDesc(&d);
                d.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
                d.MiscFlags=0;d.BindFlags=D3D11_BIND_RENDER_TARGET;
                Com<ID3D11Texture2D> output;
                hr(g.device->CreateTexture2D(&d,nullptr,output.put()),"swapchain image");
                Surface dst;dst.init(g,output.p,d.Format,false);
                blit.copy(g,tex,output.p,dst,d.Format);
                d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                hr(g.device->CreateTexture2D(&d,nullptr,check.put()),"readback");
                g.context->CopyResource(check.p,output.p);
                D3D11_MAPPED_SUBRESOURCE map{};
                hr(g.context->Map(check.p,0,D3D11_MAP_READ,0,&map),"read");
                const auto* row=static_cast<uint32_t*>(map.pData);
                EXPECT(row[0]==0xffff0000);
                EXPECT(row[w-1]==0xff0000ff);
                g.context->Unmap(check.p,0);
            }
            input.release();
        }
        std::printf("PASS DXGI %d %ux%u %s 128 frames in %.2f ms\n",int(format),w,h,
            input.rows?"shared row":"staged row",
            std::chrono::duration<double,std::milli>(Clock::now()-start).count());
    }
    src.finish();
    input.close();EXPECT(!producer.wants(nullptr));
    producer.stop();
}
int main(){
    try{test();return 0;}catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}
}
