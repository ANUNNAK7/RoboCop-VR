#pragma once
#include "vendor_planes.hpp"
#include "../vendors/nvidia/verified.hpp"

// One XR owner, one matching adapter. No runtime, slot, or DLL is touched
// unless the launcher explicitly requested the Family vendor experiment.
namespace host {
class LiveVendor {
    using Runtime=rcvr::fg::engine::Runtime;
    using Options=rcvr::fg::engine::Options;
    using Provider=rcvr::fg::engine::Provider;
    template<class T>using Ref=Microsoft::WRL::ComPtr<T>;
    struct PinnedFI {
        HANDLE file{INVALID_HANDLE_VALUE};
        HMODULE module{};
        ~PinnedFI(){if(module)FreeLibrary(module);if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);}
        bool open(const std::wstring& fileName){
            static constexpr unsigned char pin[]={0x56,0x72,0xee,0x42,0x02,0xaa,0x54,0x17,0xe2,0x33,0x69,0xd5,0x48,0xa1,0x40,0x65,
                0x23,0x67,0x49,0x42,0x99,0xa7,0x67,0x8b,0x42,0xaa,0x5b,0x33,0x95,0xf7,0x6a,0xd7};
            if(GetFileAttributesW(fileName.c_str())&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))return false;
            file=CreateFileW(fileName.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(file==INVALID_HANDLE_VALUE)return false;
            struct SHA {
                BCRYPT_ALG_HANDLE alg{};BCRYPT_HASH_HANDLE hash{};
                ~SHA(){if(hash)BCryptDestroyHash(hash);if(alg)BCryptCloseAlgorithmProvider(alg,0);}
            } s;
            if(BCryptOpenAlgorithmProvider(&s.alg,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0||
               BCryptCreateHash(s.alg,&s.hash,nullptr,0,nullptr,0,0)<0)return false;
            unsigned char data[16384],digest[32];
            for(;;){
                DWORD n{};
                if(!ReadFile(file,data,sizeof(data),&n,nullptr))return false;
                if(!n)break;
                if(BCryptHashData(s.hash,data,n,0)<0)return false;
            }
            if(BCryptFinishHash(s.hash,digest,sizeof(digest),0)<0||std::memcmp(pin,digest,sizeof(pin)))return false;
            module=LoadLibraryExW(fileName.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
            wchar_t path[MAX_PATH]{};
            return module&&GetModuleFileNameW(module,path,MAX_PATH)<MAX_PATH&&fileName==path;
        }
    };
    struct Context {
        rcvr::nvidia::VerifiedDlssg verified;
        PinnedFI fi;
        Ref<ID3D12Device> device;
        Ref<ID3D11Device5> receiver;
        Ref<ID3D12CommandQueue> queue;
        FamilyWireRing ring;
        Runtime runtime;
        std::unique_ptr<FamilyVendorInput> input;
        rcvr::amd::Config config{};
        LONG64 token{},generation{};
        bool ub{},nvidia{},ready{},active{},reported{};
        unsigned ticks{},tries{},opened{};
        HRESULT init(XR& x,bool dlc,bool nv){
            ub=dlc;nvidia=nv;
            wchar_t path[MAX_PATH]{};
            auto count=GetModuleFileNameW(nullptr,path,MAX_PATH);
            if(!count||count>=MAX_PATH)return E_FAIL;
            auto sep=std::wcsrchr(path,L'\\');if(!sep)return E_FAIL;
            *sep=0;
            auto dir=std::wstring(path)+L"\\providers\\";
            if(GetFileAttributesW(dir.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)return E_FAIL;
            Ref<IDXGIDevice> dx;Ref<IDXGIAdapter> adapter;
            if(FAILED(x.gfx.device->QueryInterface(IID_PPV_ARGS(&dx)))||FAILED(dx->GetAdapter(&adapter))||
               FAILED(x.gfx.device->QueryInterface(IID_PPV_ARGS(&receiver))))return E_FAIL;
            DXGI_ADAPTER_DESC desc{};
            if(FAILED(adapter->GetDesc(&desc))||(nv&&desc.VendorId!=0x10de))return E_NOINTERFACE;
            if(FAILED(D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device))))return E_FAIL;
            D3D12_COMMAND_QUEUE_DESC q{};
            if(FAILED(device->CreateCommandQueue(&q,IID_PPV_ARGS(&queue))))return E_FAIL;
            Options o{};
            o.config={{2112,2376},{ub?2112u:1409u,ub?2376u:1585u},DXGI_FORMAT_R10G10B10A2_UNORM,true,true,false};
            o.device=device.Get();o.receiver=receiver.Get();o.adapter=desc.AdapterLuid;
            config=o.config;
            if(nv){
                auto hr=verified.load((dir+L"rcvr-dlssg.dll").c_str(),(dir+L"nvngx_dlssg.dll").c_str());
                if(hr!=S_OK)return hr;
                hr=verified.configure(o,"eed0b47d-f3cb-4ec0-beb8-ce2a89222f2a","0.9.22-fg-lab",(dir+L"data").c_str(),false,true);
                if(hr!=S_OK)return hr;
            }else{
                if(!fi.open(dir+L"amd_fidelityfx_dx12.dll"))return E_FAIL;
                o.provider=Provider::amd;o.module=fi.module;
            }
            auto hr=runtime.init(o);
            if(hr!=S_OK)return hr;
            if(nv&&(hr=verified.bound())!=S_OK)return hr;
            input=std::make_unique<FamilyVendorInput>(runtime,ring,config);
            return S_OK;
        }
        bool tick(const StereoFeed& f){
            auto& d=f.gpu;
            if(!d.link||!d.generation||!d.tags||!d.token||!d.showing||d.width!=4224||d.pairHeight!=2376)return false;
            if(token&&(token!=d.token||generation!=d.generation))return false;
            if(!ready){
                if(++tries%15!=1)return false;
                token=d.token;generation=d.generation;
                for(;opened<rcvr::direct::ringSize;++opened){
                    auto hr=ring.openSlot(device.Get(),token,generation,int(opened),ub?4224:2824,ub?2376:1588,config,queue.Get());
                    if(hr!=S_OK){
                        if(tries==1||tries%300==1)std::printf("FG waiting for input slot=%u hr=%08lx\n",opened,(unsigned long)hr);
                        return false;
                    }
                }
                ready=true;report(nvidia?"FG_READY nvidia":"FG_READY amd");
            }
            ++ticks;
            input->collect();
            if(ticks%360==0)stats();
            return true;
        }
        void stats(){
            if(!input)return;
            std::printf("FG_STATS provider=%s ticks=%u slots=%u submitted=%u rejected=%u fast=%u late=%u status=%u sdk=%08lx\n",
                nvidia?"nv":"amd",ticks,opened,input->accepted,input->rejected,input->fast,input->late,
                unsigned(input->lastStatus),(unsigned long)runtime.diagnostics().error);
            std::printf("FG_LINK polls=%u blocked=%u pending=%u notFound=%u invalid=%u unusable=%u acquireMiss=%u failure=%08lx runtime=%u route=%u\n",
                input->polls,input->blocked,input->pending,input->miss,input->invalid,input->unusable,input->notAcquired,
                (unsigned long)input->lastFailure,unsigned(runtime.ready()),unsigned(input->route.available()));
            std::printf("FG_COVERAGE primed=%u",ring.primed);
            for(unsigned k=0;k<opened;++k)std::printf(" %u",unsigned(ring.at(k)->lastCoverage().reason));
            std::putchar('\n');
            std::fflush(stdout);
        }
        bool stop(){
            if(input){input->suspend();stats();}
            auto end=GetTickCount64()+900;
            HRESULT hr;
            while((hr=runtime.shutdown())==E_PENDING&&GetTickCount64()<end)Sleep(1);
            if(hr!=S_OK)return false;
            if(input)input->collect(true);
            input.reset();
            while((hr=ring.close())==E_PENDING&&GetTickCount64()<end)Sleep(1);
            return hr==S_OK;
        }
    };
    std::unique_ptr<Context> c;
public:
    ~LiveVendor(){if(c&&!c->stop())(void)c.release();}
    VendorInput* start(XR& x,StereoFeed& f,const SIZE& packed){
        wchar_t value[12]{};
        if(!GetEnvironmentVariableW(L"RCVR_VENDOR_PROVIDER",value,12))return nullptr;
        bool nv=!std::wcscmp(value,L"nvidia");
        if(!nv&&std::wcscmp(value,L"amd"))return nullptr;
        if(packed.cx!=4224||packed.cy!=2376||f.familyScale80){
            report("FG_FALLBACK geometry");return nullptr;
        }
        c=std::make_unique<Context>();
        auto hr=c->init(x,f.familyModel==FamilyOptics::Model::unfinishedBusiness,nv);
        if(hr!=S_OK){
            std::printf("FG init hr=%08lx\n",(unsigned long)hr);
            report("FG_FALLBACK sdk");return nullptr;
        }
        f.gpu.eyeRequest|=rcvr::direct::requestVendorPlanes|rcvr::direct::requestFamilyTags;
        std::printf("FG requested %s on 4224x2376\n",nv?"nvidia":"amd");
        return c->input.get();
    }
    bool tick(StereoFeed& f,XrTime time){
        if(!c)return true;
        if(c->reported&&!c->active){
            // Stop the extra copies too when the live experiment falls
            // back. Keep the Family marker requested by the normal path.
            auto& d=f.gpu;
            if(d.eyeRequest&rcvr::direct::requestVendorPlanes){
                d.eyeRequest&=~rcvr::direct::requestVendorPlanes;
                if(d.link&&d.token&&rcvr::direct::load(d.link->token)==d.token)
                    InterlockedAnd64(&d.link->eyeRequest,~rcvr::direct::requestVendorPlanes);
            }
            return false;
        }
        if(!c->input||!c->tick(f))return false;
        prime(f,time);
        return true;
    }
    void prime(const StereoFeed& f,XrTime time){
        if(c&&c->ready&&!c->reported)c->ring.prime(f,c->config,time);
    }
    void note(unsigned generated){
        if(!c||!c->input||c->active)return;
        if(generated){c->active=true;report(c->nvidia?"FG_ACTIVE nvidia":"FG_ACTIVE amd");}
        else if(!c->reported&&(c->tries>360||c->ticks>=720)){
            report("FG_FALLBACK no-pairs");c->reported=true;
        }
    }
};
}
