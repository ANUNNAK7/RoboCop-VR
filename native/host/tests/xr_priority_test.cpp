// CPU-only. No D3D device, OpenXR runtime, game or real priority change.
#include "../common.hpp"
namespace host::tests {
inline void spectator(Graphics&,IDXGISwapChain1*,UINT,UINT){}
}
#define RCVR_TEST_SPECTATOR
#include "../session.hpp"

#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"FAIL XR priority %d\n",__LINE__);return 1;} } while(false)

struct FakeDevice final : IDXGIDevice {
    ULONG refs=1;
    int queried=0,reads=0,writes=0,priority=0;
    bool missing=false,failWrite=false;
    int failRead=0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id,void** out) override {
        ++queried;
        if(missing||id!=__uuidof(IDXGIDevice))return E_NOINTERFACE;
        *out=static_cast<IDXGIDevice*>(this);AddRef();return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override {return ++refs;}
    ULONG STDMETHODCALLTYPE Release() override {return --refs;}
    HRESULT STDMETHODCALLTYPE GetGPUThreadPriority(INT* p) override {
        if(++reads==failRead)return E_FAIL;
        *p=priority;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetGPUThreadPriority(INT p) override {
        ++writes;
        if(failWrite)return E_FAIL;
        priority=p;return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetAdapter(IDXGIAdapter**) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE CreateSurface(const DXGI_SURFACE_DESC*,UINT,DXGI_USAGE,
        const DXGI_SHARED_RESOURCE*,IDXGISurface**) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE QueryResourceResidency(IUnknown* const*,DXGI_RESIDENCY*,UINT) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID,UINT,const void*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE SetPrivateDataInterface(REFGUID,const IUnknown*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID,UINT*,void*) override {return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetParent(REFIID,void**) override {return E_NOTIMPL;}
};

int main(){
    constexpr auto name=L"RCVR_QA_XR_PRIORITY";
    for(const wchar_t* value:std::array<const wchar_t*,6>{nullptr,L"",L"0",L"01",L"11",L"yes"}){
        SetEnvironmentVariableW(name,value);
        FakeDevice d;
        {host::QaXrPriority guard;guard.start(&d);}
        CHECK(!d.queried&&!d.reads&&!d.writes&&d.refs==1);
    }
    CHECK(SetEnvironmentVariableW(name,L"1"));
    for(int original:{-1,1,2}){
        FakeDevice d;d.priority=original;
        {host::QaXrPriority guard;guard.start(&d);}
        CHECK(d.reads==1&&!d.writes&&d.priority==original&&d.refs==1);
    }
    for(int failure:{1,2,3}){
        FakeDevice d;d.missing=failure==1;d.failRead=failure==2?1:0;d.failWrite=failure==3;
        {host::QaXrPriority guard;guard.start(&d);}
        CHECK(d.queried==1&&d.writes==(failure==3?1:0)&&d.priority==0&&d.refs==1);
    }
    for(bool interrupted:{false,true}){
        FakeDevice d;
        // Even a failed verification read must not suppress restoration.
        if(interrupted)d.failRead=2;
        try {
            host::QaXrPriority guard;guard.start(&d);guard.start(&d);
            CHECK(d.queried==1&&d.writes==1&&d.priority==1&&d.refs==2);
            if(interrupted)throw 1;
        }catch(int){}
        CHECK(d.reads==3&&d.writes==2&&d.priority==0&&d.refs==1);
    }
    std::puts("PASS CPU XR priority opt-in, errors, cleanup and exception unwind");
}
