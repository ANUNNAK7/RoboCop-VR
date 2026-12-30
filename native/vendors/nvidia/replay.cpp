// Standalone lab, using the same real NGX module and CUSTOM lab project as
// ngx_scene.cpp. The host's XR presentation callbacks and camera are synthetic.
#define RCVR_EMBED_XR_REPLAY
#define RCVR_REPLAY_HD
#include "../engine/xr_host_test.cpp"
#include "verified.hpp"

namespace {
static_assert(W==1280 && H==720 && bytes*8==58982400);
thread_local nvidia::VerifiedDlssg* verified{};
thread_local bool checked{};
bool verifyBound() {
    const HRESULT hr=verified?verified->bound():E_UNEXPECTED;
    std::printf("NGX DLSS-G release binding hr=%08lx\n",static_cast<unsigned long>(hr));
    checked=hr==S_OK;
    return checked;
}

bool readCapture(const wchar_t* path,std::vector<uint8_t>& image) {
    if (!path || std::wcslen(path)<4 || path[1]!=L':' || path[2]!=L'\\') return false;
    const auto attr=GetFileAttributesW(path);
    if (attr==INVALID_FILE_ATTRIBUTES || (attr&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))) return false;
    auto* f=_wfopen(path,L"rb");
    if (!f) return false;
    const bool complete=std::fread(image.data(),1,image.size(),f)==image.size() &&
        std::fgetc(f)==EOF && !std::ferror(f);
    if (std::fclose(f) || !complete) return false;
    if (!std::memcmp(image.data(),image.data()+4*bytes,bytes)) return false;
    for(unsigned frame=0;frame<2;++frame){
        const auto* base=image.data()+frame*4*bytes;
        unsigned changed=0,covered[2]{},written[2]{};
        for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x){
            const auto left=y*2*W+x;
            changed+=std::memcmp(base+4*left,base+4*(left+W),3)!=0;
            for(unsigned eye=0;eye<2;++eye){
                const auto px=left+eye*W;
                float depth;
                uint16_t u;
                std::memcpy(&depth,base+bytes+4*px,sizeof(depth));
                std::memcpy(&u,base+2*bytes+8*px,sizeof(u));
                if (!(depth>=0 && depth<=1)) return false;
                covered[eye]+=depth>0;
                written[eye]+=u!=0;
            }
        }
        std::printf("capture %u: stereo differences=%u depth=%u/%u velocity=%u/%u\n",
            frame,changed,covered[0],covered[1],written[0],written[1]);
        if (!changed || !covered[0] || !covered[1] || !written[0] || !written[1]) return false;
    }
    return true;
}

int replay(wchar_t** argv) {
    std::vector<uint8_t> in(bytes*8);
    CHECK(readCapture(argv[5],in));
    nvidia::VerifiedDlssg loader;
    OK(loader.load(argv[2],argv[3]));
    Options o{};
    OK(loader.configure(o,"eed0b47d-f3cb-4ec0-beb8-ce2a89222f2a","0.9.18-fg-lab",argv[4],false,true));
    CHECK(!o.module && o.provider==Provider::nvidia && nvidia::compatible(o.nvidiaApi) && o.nvidiaApi!=&fake);

    Ref<IDXGIFactory4> factory;
    OK(CreateDXGIFactory1(IID_PPV_ARGS(&factory)));
    Ref<IDXGIAdapter1> adapter;
    LUID selected{};
    for(UINT i=0;;++i){
        Ref<IDXGIAdapter1> candidate;
        const auto hr=factory->EnumAdapters1(i,&candidate);
        if(hr==DXGI_ERROR_NOT_FOUND)break;
        OK(hr);
        DXGI_ADAPTER_DESC1 desc{};
        OK(candidate->GetDesc1(&desc));
        if(desc.VendorId!=0x10de || (desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) ||
           std::wcscmp(desc.Description,L"NVIDIA GeForce RTX 5080"))continue;
        CHECK(!adapter);
        adapter=candidate;
        selected=desc.AdapterLuid;
    }
    CHECK(adapter);
    Ref<ID3D12Device> d;
    OK(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&d)));
    Ref<ID3D11Device> d11;
    OK(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,&d11,nullptr,nullptr));
    Ref<ID3D11Device5> receiver;
    OK(d11.As(&receiver));
    std::puts("RTX 5080 lab: NGX DLSS-G, 2 captured pairs at 1280x720 per eye, simulated XR and camera");
    verified=&loader;
    const int result=show(d.Get(),receiver.Get(),selected,DXGI_FORMAT_R8G8B8A8_UNORM,nullptr,
                          false,in.data(),&o,verifyBound);
    verified=nullptr;
    CHECK(!result && checked && !Mock::get().opens);
    return 0;
}
}

int wmain(int argc,wchar_t** argv) {
    if(argc!=6 || std::wcscmp(argv[1],L"--one-rtx5080-replay"))return 64;
    setbuf(stdout,nullptr);
    try { return replay(argv); }
    catch(const std::exception& e){ std::fprintf(stderr,"Replay exception: %s\n",e.what());return 2; }
}
