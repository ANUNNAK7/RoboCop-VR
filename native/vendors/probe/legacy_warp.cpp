// Standalone QA only. ReShade is loaded from the isolated fixture directory.
// There is no swapchain and no hardware adapter fallback.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../readout/readout.hpp"
#include <dxgi1_4.h>
#include <cwchar>
#ifdef RCVR_CHECK_CALLBACK
#include <reshade.hpp>
namespace {
using namespace reshade;
using Hook=void(WINAPI*)(api::command_list*,ID3D12GraphicsCommandList*,ID3D12Device*,UINT,const D3D12_RESOURCE_BARRIER*);
using Reg=BOOL(WINAPI*)(Hook,BOOL);
Reg reg{};
api::command_list* target{};
rcvr::readout::Capture captured[2];
HRESULT recorded[2]{E_PENDING,E_PENDING};
HRESULT signalled[2]{E_PENDING,E_PENDING};
void WINAPI before(api::command_list* c,ID3D12GraphicsCommandList* raw,ID3D12Device* facade,UINT n,const D3D12_RESOURCE_BARRIER* b){
    if(n!=1||b->Type!=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION||b->Flags)return;
    const auto& t=b->Transition;
    if(!t.pResource||t.Subresource!=0||t.StateAfter!=D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)return;
    if(t.StateBefore!=D3D12_RESOURCE_STATE_DEPTH_WRITE&&t.StateBefore!=D3D12_RESOURCE_STATE_RENDER_TARGET)return;
    const auto d=t.pResource->GetDesc();
    if(d.Width!=128||d.Height!=64||(target&&c!=target))return;
    target=c;
    const auto i=unsigned(t.StateBefore==D3D12_RESOURCE_STATE_DEPTH_WRITE);
    auto* native=reinterpret_cast<ID3D12Device*>(c->get_device()->get_native());
    auto fmt=i?DXGI_FORMAT_D32_FLOAT_S8X24_UINT:DXGI_FORMAT_R16G16B16A16_UNORM;
    recorded[i]=captured[i].record(raw,t.pResource,t.StateBefore,fmt,facade,native);
}
void submit(api::command_queue* q,api::command_list* c){
    if(!target||target!=c)return;
    for(unsigned i=0;i<2;++i)if(recorded[i]==S_OK)
        signalled[i]=captured[i].submitted(reinterpret_cast<ID3D12CommandQueue*>(q->get_native()));
}
}
extern "C" {
__declspec(dllexport) const char* NAME="RCVR WARP readout check";
__declspec(dllexport) bool AddonInit(HMODULE addon,HMODULE runtime){
    wchar_t file[1024]{};
    auto n=GetModuleFileNameW(nullptr,file,1024);
    if(!n||n>=1024)return false;
    auto* app=std::wcsrchr(file,L'\\');
    if(!app||_wcsicmp(app+1,L"rcvr-readout-warp.exe"))return false;
    if(!reshade::register_addon(addon,runtime))return false;
    reg=reinterpret_cast<Reg>(GetProcAddress(runtime,"RCVRRegisterLegacy38b"));
    if(!reg||!reg(before,TRUE)){reshade::unregister_addon(addon,runtime);return false;}
    reshade::register_event<reshade::addon_event::finish_execute_command_list>(submit);
    return true;
}
__declspec(dllexport) int CollectWarpData(){
    for(unsigned i=0;i<2;++i){
        auto hr=recorded[i]==S_OK&&signalled[i]==S_OK?captured[i].poll():E_FAIL;
        std::printf("plane %u record=%08x signal=%08x read=%08x\n",i,unsigned(recorded[i]),unsigned(signalled[i]),unsigned(hr));
        if(hr!=S_OK||captured[i].save(i?L"fixture-z":L"fixture-mv")!=S_OK||captured[i].retire()!=S_OK)return 1;
    }
    return 0;
}
__declspec(dllexport) void AddonUninit(HMODULE addon,HMODULE){
    if(reg)reg(before,FALSE);
    reshade::unregister_event<reshade::addon_event::finish_execute_command_list>(submit);
    reshade::unregister_addon(addon);
}
}
#else
template<typename T> using Ref=Microsoft::WRL::ComPtr<T>;
#define GOOD(expr) do{auto hr_=(expr);if(hr_!=S_OK){std::printf("failure line %u hr %08x\n",__LINE__,unsigned(hr_));return 1;}}while(0)
int main(){
    setbuf(stdout,nullptr);
    auto dxgi=GetModuleHandleW(L"dxgi.dll");
    if(!dxgi||!GetProcAddress(dxgi,"RCVRRegisterLegacy38b"))return 2;
    Ref<IDXGIFactory4> f; GOOD(CreateDXGIFactory1(IID_PPV_ARGS(&f)));
    Ref<IDXGIAdapter1> warp; GOOD(f->EnumWarpAdapter(IID_PPV_ARGS(&warp)));
    DXGI_ADAPTER_DESC1 desc{};GOOD(warp->GetDesc1(&desc));
    if(desc.VendorId!=0x1414||!(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE))return 3;
    Ref<ID3D12Device> d;GOOD(D3D12CreateDevice(warp.Get(),D3D_FEATURE_LEVEL_11_0,IID_PPV_ARGS(&d)));
    auto a=GetModuleHandleW(L"rcvr-readout-warp.addon64");
    if(!a)return 4;
    auto check=reinterpret_cast<int(*)()>(GetProcAddress(a,"CollectWarpData"));
    if(!check)return 5;
    D3D12_COMMAND_QUEUE_DESC qd{};
    Ref<ID3D12CommandQueue> queue;GOOD(d->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue)));
    Ref<ID3D12CommandAllocator> alloc;GOOD(d->CreateCommandAllocator(qd.Type,IID_PPV_ARGS(&alloc)));
    Ref<ID3D12GraphicsCommandList> cmd;GOOD(d->CreateCommandList(0,qd.Type,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd)));
    Ref<ID3D12Resource> plane[2];Ref<ID3D12DescriptorHeap> heap[2];
    for(unsigned i=0;i<2;++i){
        D3D12_RESOURCE_DESC tex{};
        tex.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;tex.Width=128;tex.Height=64;
        tex.MipLevels=tex.DepthOrArraySize=tex.SampleDesc.Count=1;
        tex.Format=i?DXGI_FORMAT_R32G8X24_TYPELESS:DXGI_FORMAT_R16G16B16A16_TYPELESS;
        tex.Flags=i?D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL:D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
        auto initial=i?D3D12_RESOURCE_STATE_DEPTH_WRITE:D3D12_RESOURCE_STATE_RENDER_TARGET;
        D3D12_HEAP_PROPERTIES h{};h.Type=D3D12_HEAP_TYPE_DEFAULT;h.CreationNodeMask=h.VisibleNodeMask=1;
        GOOD(d->CreateCommittedResource(&h,D3D12_HEAP_FLAG_NONE,&tex,initial,nullptr,IID_PPV_ARGS(&plane[i])));
        D3D12_DESCRIPTOR_HEAP_DESC hd{};hd.NumDescriptors=1;hd.Type=i?D3D12_DESCRIPTOR_HEAP_TYPE_DSV:D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        GOOD(d->CreateDescriptorHeap(&hd,IID_PPV_ARGS(&heap[i])));
        auto handle=heap[i]->GetCPUDescriptorHandleForHeapStart();
        if(i){
            D3D12_DEPTH_STENCIL_VIEW_DESC v{};v.ViewDimension=D3D12_DSV_DIMENSION_TEXTURE2D;v.Format=DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
            d->CreateDepthStencilView(plane[i].Get(),&v,handle);
            cmd->ClearDepthStencilView(handle,D3D12_CLEAR_FLAG_DEPTH,.625f,0,0,nullptr);
        }else{
            D3D12_RENDER_TARGET_VIEW_DESC v{};v.ViewDimension=D3D12_RTV_DIMENSION_TEXTURE2D;v.Format=DXGI_FORMAT_R16G16B16A16_UNORM;
            d->CreateRenderTargetView(plane[i].Get(),&v,handle);
            const float color[]{.25f,.75f,1,0};
            cmd->ClearRenderTargetView(handle,color,0,nullptr);
        }
        D3D12_RESOURCE_BARRIER b{};b.Transition={plane[i].Get(),0,initial,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE};
        cmd->ResourceBarrier(1,&b);
    }
    GOOD(cmd->Close());ID3D12CommandList* lists[]{cmd.Get()};queue->ExecuteCommandLists(1,lists);
    Ref<ID3D12Fence> fence;GOOD(d->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence)));
    GOOD(queue->Signal(fence.Get(),1));
    const auto until=GetTickCount64()+6000;
    while(!fence->GetCompletedValue()&&GetTickCount64()<until)Sleep(1);
    if(fence->GetCompletedValue()!=1)return 6;
    return check();
}
#endif
