#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "dxil.hpp"
#include <cstdio>
#include <vector>

namespace m=rcvr::fg::metadata;
namespace x=m::dxil;
#define CHECK(expr) do{if(!(expr)){std::printf("FAIL line %d\n",__LINE__);return 1;}}while(false)
// Mirror the synthetic HLSL fixtures independently of the reflected offsets.
// A wrongly packed member must fail even if its descriptor has the right type.
struct alignas(16) Synthetic {
    float unrelated[20]{};
    m::Matrix projection{},clean{},prev{},prevAA{};
    float jitter[4]{},origin[4]{},dims[4]{};
    m::Region region{};
    unsigned frame{},padding[3]{};
};
static_assert(sizeof(Synthetic)==416);
static int exercise(const m::Layout& layout){
    m::View views[2]{};
    for(unsigned eye=0;eye<2;++eye){
        Synthetic u{};
        u.frame=53;
        u.region={eye*1412u,0,1409,1585};
        u.origin[0]=float(u.region.x);
        u.dims[0]=float(u.region.width);u.dims[1]=float(u.region.height);
        u.dims[2]=1.f/u.dims[0];u.dims[3]=1.f/u.dims[1];
        u.clean.v[0][0]=1.05f;u.clean.v[1][1]=1.27f;
        u.clean.v[2][3]=1.f;u.clean.v[3][2]=10.f;
        u.projection=u.clean;
        u.jitter[0]=.5f*u.dims[2];u.jitter[1]=-.75f*u.dims[3];
        u.projection.v[2][0]=u.jitter[0];u.projection.v[2][1]=u.jitter[1];
        for(unsigned j=0;j<4;++j)u.prev.v[j][j]=1;
        u.prevAA=u.prev;
        u.prevAA.v[3][0]=-u.jitter[0];u.prevAA.v[3][1]=-u.jitter[1];
        CHECK(m::decode(layout,&u,sizeof(u),u.region,views[eye]));
        CHECK(views[eye].frame==53 && m::equal(views[eye].jitterPx[0],.25f) &&
              m::equal(views[eye].jitterPx[1],.375f));
        m::View invalid{};
        CHECK(!m::decode(layout,&u,sizeof(u)-1,u.region,invalid));
        ++u.origin[0];CHECK(!m::decode(layout,&u,sizeof(u),u.region,invalid));
        auto bad=layout;
        bad.slots[m::Layout::jitter].offset=bad.slots[m::Layout::projection].offset;
        CHECK(!bad.valid());
        bad.slots[m::Layout::jitter].offset=UINT32_MAX-15;
        CHECK(!bad.valid());
    }
    CHECK(m::coherent(views));
    return 0;
}
int wmain(int argc,wchar_t** argv){
    CHECK(argc==2);
    auto module=LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    CHECK(module);
    auto create=x::factory(module);
    CHECK(create && !x::factory(nullptr));
    for(unsigned test=0;test<12;++test){
        const wchar_t* files[]{L"example.dxil",L"split.dxil",L"stripped.dxil",L"example.dxbc",
                               L"invalid.dxil",L"nested.dxil",L"other.dxil",L"alias.dxil",L"duplicate.dxil",
                               L"partial.dxil",L"structure.dxil",L"wrong.dxil"};
        auto* f=_wfopen(files[test],L"rb");
        CHECK(f && !std::fseek(f,0,SEEK_END));
        auto bytes=std::ftell(f);
        CHECK(bytes>32 && !std::fseek(f,0,SEEK_SET));
        std::vector<unsigned char> data(static_cast<size_t>(bytes));
        CHECK(std::fread(data.data(),1,data.size(),f)==data.size() && !std::fclose(f));
        m::Layout layout{};
        x::Report r{};
        constexpr unsigned ps=D3D12_SHVER_PIXEL_SHADER;
        const auto ok=x::read(create,data.data(),data.size(),ps,layout,&r);
        std::printf("%ls status=%u hr=%08lx bytes=%u vars=%u reg=%u space=%u fields=%03x bad=%03x used=%03x stat=%u\n",
            files[test],unsigned(r.status),static_cast<unsigned long>(r.hr),r.bytes,r.variables,r.slot,r.space,
            r.fields,r.bad,r.used,r.statBytes);
        if(test==7||test==10){
            CHECK(ok && layout.valid() && layout.reg==7 && layout.space==3);
            CHECK(layout.slots[0].offset==80 && !layout.slots[0].columnMajor);
            CHECK(r.fields==0x1ff && !r.bad && r.cbuffers==2 && r.nested==(test==10?1u:0u));
            CHECK(test==10?r.used==r.fields:r.used!=r.fields);
            for(unsigned j=0;j<m::Layout::count;++j)
                CHECK(r.type[j].offset==layout.slots[j].offset && r.type[j].size==layout.slots[j].bytes);
            CHECK(x::read(create,data.data(),data.size(),ps,layout));
            CHECK(!exercise(layout));
            continue;
        }
        if(test>=2){
            CHECK(!ok && !layout.valid());
            if(test==8)CHECK(r.status==x::Status::incompatible && r.fields==0x1ff && !r.bad);
            if(test==9)CHECK(r.status==x::Status::noView && r.fields==0x7f);
            if(test==11)CHECK(r.status==x::Status::incompatible && r.fields==0x1ff && r.bad==0x40);
            if(test==2)CHECK(r.status==x::Status::missingStat);
            if(test==4||test==6){
                CHECK(r.status==(test==4?x::Status::incompatible:x::Status::noView));
                CHECK(r.fields==0x70 && r.bad==0x60 && r.slot==6 && r.space==2);
                CHECK(r.type[m::Layout::region].scalar==D3D_SVT_FLOAT);
                CHECK(r.type[m::Layout::frame].scalar==D3D_SVT_INT);
            }
            if(test==5){
                CHECK(r.status==x::Status::incompatible && r.nested==1);
                CHECK(r.fields==0x14 && r.slot==7 && r.space==3);
                CHECK(r.type[m::Layout::jitter].offset==64);
            }
            continue;
        }
        CHECK(ok && layout.valid() && layout.reg==5 && layout.space==1);
        CHECK(r.fields==(test?0x1dfu:0x7fu) && r.fields==r.used && !r.bad && r.bytes==layout.bytes);
        CHECK(r.type[m::Layout::jitter].offset==layout.slots[m::Layout::jitter].offset);
        CHECK(r.type[m::Layout::projection].kind==D3D_SVC_MATRIX_COLUMNS && r.statBytes);
        CHECK(!x::read(create,data.data(),data.size(),D3D12_SHVER_VERTEX_SHADER,layout,&r));
        CHECK(!layout.valid() && r.status==x::Status::wrongStage);
        CHECK(!x::read(nullptr,data.data(),data.size(),ps,layout,&r) && r.status==x::Status::noFactory);
        CHECK(!x::read(create,data.data(),data.size()-1,ps,layout,&r) && r.status==x::Status::badContainer);
        CHECK(!x::read(create,nullptr,data.size(),ps,layout));
    }
    CHECK(FreeLibrary(module));
    std::puts("PASS: compiler metadata only, no graphics device");
    return 0;
}
