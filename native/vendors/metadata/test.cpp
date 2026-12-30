#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3dcompiler.h>
#include <dxcapi.h>
#include <wrl/client.h>
#include "reflection.hpp"
#include <cstdio>
#include <vector>

using namespace rcvr::fg::metadata;
using Microsoft::WRL::ComPtr;
#define TEST(x) do{if(!(x)){std::printf("FAIL line %d: %s\n",__LINE__,#x);return 1;}}while(false)
struct Uniform {
    Matrix projection,clean,prev,prevAA;
    float jitter[4];
    Region region;
    uint32_t frame;
    float padding[3];
};
static_assert(sizeof(Uniform)==304);
static Matrix transpose(const Matrix& a){
    Matrix b{};
    for(int i=0;i<4;i++)for(int j=0;j<4;j++)b.v[i][j]=a.v[j][i];
    return b;
}
static Uniform fixture(Region r,unsigned frame){
    Uniform u{};
    u.region=r;u.frame=frame;
    auto& p=u.clean.v;
    p[0][0]=1.25f;p[1][1]=1.4f;p[2][3]=1;p[3][2]=10.f;
    p[2][0]=r.x?-.027f:.027f;
    u.projection=u.clean;
    const auto sign=frame==41?1.f:-1.f;
    u.jitter[0]=sign*.5f/r.width;
    u.jitter[1]=sign*.75f/r.height;
    u.jitter[2]=-u.jitter[0];u.jitter[3]=-u.jitter[1];
    u.projection.v[2][0]+=u.jitter[0];
    u.projection.v[2][1]+=u.jitter[1];
    for(int i=0;i<4;++i)u.prev.v[i][i]=1;
    u.prev.v[3][0]=.0625f;
    u.prevAA=u.prev;
    u.prevAA.v[3][0]-=2*u.jitter[0];
    u.prevAA.v[3][1]-=2*u.jitter[1];
    return u;
}
static std::vector<uint8_t> serialize(Uniform u,unsigned prefix,bool col){
    if(col){
        u.projection=transpose(u.projection);u.clean=transpose(u.clean);
        u.prev=transpose(u.prev);u.prevAA=transpose(u.prevAA);
    }
    std::vector<uint8_t> bytes(prefix+sizeof(Uniform));
    std::memcpy(bytes.data()+prefix,&u,sizeof(u));
    return bytes;
}
static int exercise(IDxcUtils* utils,const wchar_t* file,bool dxil,bool stripped){
    ComPtr<IDxcBlobEncoding> code;
    TEST(SUCCEEDED(utils->LoadFile(file,nullptr,&code)));
    ComPtr<ID3D12ShaderReflection> reflection;
    DxcBuffer b{code->GetBufferPointer(),code->GetBufferSize(),0};
    const HRESULT hr=dxil?utils->CreateReflection(&b,IID_PPV_ARGS(&reflection)):
        D3DReflect(b.Ptr,b.Size,IID_PPV_ARGS(&reflection));
    Layout layout{};
    bool ok=reflect(SUCCEEDED(hr)?reflection.Get():nullptr,layout);
    if(stripped){
        TEST(!ok&&!layout.valid());
        return 0;
    }
    TEST(ok&&layout.valid());
    TEST(layout.reg==(dxil?5u:3u)&&layout.space==(dxil?1u:0u));
    const unsigned prefix=dxil?48u:16u;
    TEST(layout.slots[0].offset==prefix&&layout.slots[0].columnMajor==dxil);
    TEST(layout.slots[Layout::region].offset==prefix+offsetof(Uniform,region));
    View old[2]{},now[2]{};
    for(unsigned eye=0;eye<2;++eye){
        Region region{eye*1412,0,1409,1585};
        auto read=[&](Uniform u,View& v){
            auto bytes=serialize(u,prefix,dxil);
            return decode(layout,bytes.data(),bytes.size(),region,v);
        };
        TEST(read(fixture(region,41),old[eye]));
        auto u=fixture(region,42);
        TEST(read(u,now[eye]));
        TEST(equal(now[eye].jitterPx[0],-.25f)&&equal(now[eye].jitterPx[1],.375f));
        TEST(equal(now[eye].toPrevious.v[3][0],.0625f));
        View bad=now[eye];
        auto bytes=serialize(u,prefix,dxil);
        TEST(!decode(layout,bytes.data(),bytes.size()-16,region,bad)&&!bad.frame);
        auto invalid=layout;
        invalid.slots[Layout::frame].offset=invalid.slots[0].offset;
        TEST(!decode(invalid,bytes.data(),bytes.size(),region,bad));
        invalid=layout;invalid.slots[Layout::frame].offset=0xfffffffc;
        TEST(!invalid.valid());
        auto m=u;m.region.x+=1;TEST(!read(m,bad));
        m=u;m.prevAA.v[3][0]+=.001f;TEST(!read(m,bad));
        m=u;m.jitter[0]=.99f;TEST(!read(m,bad));
        m=u;m.projection.v[2][0]=u.clean.v[2][0];TEST(!read(m,bad));
        m=u;m.prevAA=m.prev={};TEST(!read(m,bad));
        m=u;m.jitter[2]=NAN;TEST(!read(m,bad));
    }
    TEST(coherent(now,old));
    ++now[1].frame;TEST(!coherent(now));
    ++now[0].frame;TEST(!coherent(now,old));
    now[0].frame=now[1].frame=0;
    old[0].frame=old[1].frame=UINT32_MAX;
    TEST(coherent(now,old));
    old[0]=now[0];old[0].frame=UINT32_MAX;
    TEST(!coherent(now,old));
    now[1]=now[0];TEST(!coherent(now));
    std::printf("PASS %s b%u space%u: two offsets, temporal jitter, clip transforms, continuity and rejection\n",
                dxil?"DXIL":"DXBC",layout.reg,layout.space);
    return 0;
}
static int splitRectangle(IDxcUtils* utils){
    ComPtr<IDxcBlobEncoding> code;
    TEST(SUCCEEDED(utils->LoadFile(L"split.dxil",nullptr,&code)));
    ComPtr<ID3D12ShaderReflection> reflection;
    DxcBuffer b{code->GetBufferPointer(),code->GetBufferSize(),0};
    TEST(SUCCEEDED(utils->CreateReflection(&b,IID_PPV_ARGS(&reflection))));
    Layout l{};
    TEST(reflect(reflection.Get(),l)&&!l.slots[Layout::region].bytes);
    Region r{2112,0,2112,2376};
    auto bytes=serialize(fixture(r,42),48,true);
    const unsigned at=48+offsetof(Uniform,region);
    bytes.insert(bytes.begin()+at,16,0);
    const float xywh[]{2112,0,0,0,2112,2376,1.f/2112,1.f/2376};
    std::memcpy(bytes.data()+at,xywh,sizeof(xywh));
    View v{};
    TEST(decode(l,bytes.data(),bytes.size(),r,v)&&v.frame==42&&v.region.x==2112);
    bytes[at+31]=0;
    TEST(!decode(l,bytes.data(),bytes.size(),r,v));
    return 0;
}
int wmain(int argc,wchar_t** argv){
    TEST(argc==2);
    auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    TEST(module);
    auto create=reinterpret_cast<DxcCreateInstanceProc>(GetProcAddress(module,"DxcCreateInstance"));
    TEST(create);
    ComPtr<IDxcUtils> utils;
    TEST(SUCCEEDED(create(CLSID_DxcUtils,IID_PPV_ARGS(&utils))));
    TEST(!exercise(utils.Get(),L"example.dxbc",false,false));
    TEST(!exercise(utils.Get(),L"example.dxil",true,false));
    TEST(!splitRectangle(utils.Get()));
    TEST(!exercise(utils.Get(),L"stripped.dxbc",false,true));
    TEST(!exercise(utils.Get(),L"stripped.dxil",true,true));
    utils.Reset();
    FreeLibrary(module);
    std::puts("PASS stripped DXIL/DXBC rejected. Compiler and reflection only. No graphics device.");
    return 0;
}
