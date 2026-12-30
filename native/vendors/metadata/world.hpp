#pragma once
#include "reflection.hpp"
#include <cstdio>

namespace rcvr::fg::metadata::world {
// The probe caches up to 16,384 layouts. Store exact semantic IDs instead
// of duplicating a string per field per shader or retaining DXC pointers.
inline constexpr const char* names[]{
    "TranslatedWorldToView","ViewToTranslatedWorld","TranslatedWorldToCameraView","CameraViewToTranslatedWorld",
    "ViewTilePosition","MatrixTilePosition","ViewForward","ViewUp","ViewRight","RelativeWorldCameraOrigin",
    "TranslatedWorldCameraOrigin","RelativeWorldViewOrigin","RelativePreViewTranslation",
    "RelativePrevPreViewTranslation","WorldCameraMovementSinceLastFrame","NearPlane","SkyCameraTranslatedWorldOrigin",
    "TLASRelativePreViewTranslation","TLASViewTilePosition","TLASPreViewTranslationLow","TLASPreViewTranslationHigh",
    "RelativePrevPreViewTranslationTO","RelativePreViewTranslationTO","RelativeWorldViewOriginTO",
    "RelativeWorldCameraOriginTO","PreViewTranslationLow","PreViewTranslationHigh","WorldViewOriginLow",
    "WorldViewOriginHigh","ViewOriginLow","ViewOriginHigh","WorldCameraOriginHigh","WorldCameraOriginLow",
    "WorldCameraOrigin","TilePosition","FarPlane"
};
inline constexpr unsigned fieldCount=unsigned(sizeof(names)/sizeof(names[0]));
struct Field {
    uint16_t offset{};
    uint8_t bytes{},key{},kind{},scalar{},rows{},cols{};
};
struct Layout {
    Field fields[fieldCount]{};
    metadata::Layout camera{};
    unsigned count{},bytes{},reg{},space{};
    bool overflow{};
};
static_assert(sizeof(Field)==8&&sizeof(Layout)<=448&&fieldCount<=64);
namespace detail {
inline unsigned keyOf(const char* name) noexcept {
    if(!name)return fieldCount;
    if(!std::strncmp(name,"View_",5)||!std::strncmp(name,"View.",5))name+=5;
    switch(*name){
        case 'C':case 'F':case 'M':case 'N':case 'P':case 'R':
        case 'S':case 'T':case 'V':case 'W':break;
        default:return fieldCount;
    }
    for(unsigned i=0;i<fieldCount;++i)
        if(*name==*names[i]&&!std::strcmp(names[i],name))return i;
    return fieldCount;
}
inline void add(Layout& l,unsigned key,unsigned offset,unsigned available,
                const D3D12_SHADER_TYPE_DESC& t) noexcept {
    if(key==fieldCount)return;
    if(l.count>=fieldCount||offset>UINT16_MAX||unsigned(t.Class)>UINT8_MAX||unsigned(t.Type)>UINT8_MAX||
       t.Rows>UINT8_MAX||t.Columns>UINT8_MAX){l.overflow=true;return;}
    auto& f=l.fields[l.count];
    f.key=uint8_t(key);f.offset=uint16_t(offset);f.kind=uint8_t(t.Class);f.scalar=uint8_t(t.Type);
    f.rows=uint8_t(t.Rows);f.cols=uint8_t(t.Columns);
    if(!t.Elements&&!t.Members&&t.Type==D3D_SVT_FLOAT&&offset%4==0){
        if(t.Rows==1&&((t.Class==D3D_SVC_VECTOR&&t.Columns>=2&&t.Columns<=4)||
           (t.Class==D3D_SVC_SCALAR&&t.Columns==1)))f.bytes=uint8_t(4*t.Columns);
        if(t.Rows==4&&t.Columns==4&&offset%16==0&&
           (t.Class==D3D_SVC_MATRIX_ROWS||t.Class==D3D_SVC_MATRIX_COLUMNS))f.bytes=64;
        if(f.bytes>available)f.bytes=0;
    }
    ++l.count;
}
} // namespace detail
inline bool reflect(ID3D12ShaderReflection* shader,unsigned selected,Layout& result,
                    const metadata::Layout* confirmed=nullptr) noexcept {
    result={};
    if(!shader||selected>=256)return false;
    auto* cb=shader->GetConstantBufferByIndex(selected);
    D3D12_SHADER_BUFFER_DESC desc{};
    if(!cb||FAILED(cb->GetDesc(&desc))||!desc.Name||desc.Type!=D3D_CT_CBUFFER||
       !desc.Size||desc.Size>65536||!desc.Variables||desc.Variables>4096)return false;
    D3D12_SHADER_INPUT_BIND_DESC b{};
    if(FAILED(shader->GetResourceBindingDescByName(desc.Name,&b))||b.Type!=D3D_SIT_CBUFFER||b.BindCount!=1)return false;
    Layout l{};l.bytes=desc.Size;l.reg=b.BindPoint;l.space=b.Space;
    if(confirmed)l.camera=*confirmed;
    else{
        unsigned matched{};
        if(!reflectUnique(shader,l.camera,matched)||matched!=selected)return false;
    }
    if(!l.camera.valid()||l.camera.bytes!=l.bytes||l.camera.reg!=l.reg||l.camera.space!=l.space)return false;
    for(unsigned i=0;i<desc.Variables;++i){
        auto* v=cb->GetVariableByIndex(i);
        D3D12_SHADER_VARIABLE_DESC d{};
        if(!v||FAILED(v->GetDesc(&d))||!d.Name||d.Size>l.bytes||d.StartOffset>l.bytes-d.Size)return false;
        const auto key=detail::keyOf(d.Name);
        if(desc.Variables!=1&&key==fieldCount)continue;
        auto* type=v->GetType();
        D3D12_SHADER_TYPE_DESC t{};
        if(!type||FAILED(type->GetDesc(&t)))return false;
        if(desc.Variables!=1){
            detail::add(l,key,d.StartOffset,d.Size,t);
            continue;
        }
        if(t.Class!=D3D_SVC_STRUCT||t.Elements||!t.Members||t.Members>8192)return false;
        unsigned end=d.Size;
        for(unsigned j=t.Members;j>0;--j){
            auto* m=type->GetMemberTypeByIndex(j-1);
            D3D12_SHADER_TYPE_DESC mt{};
            if(!m||FAILED(m->GetDesc(&mt))||mt.Offset>=end)return false;
            detail::add(l,detail::keyOf(type->GetMemberTypeName(j-1)),d.StartOffset+mt.Offset,end-mt.Offset,mt);
            end=mt.Offset;
        }
    }
    result=l;return l.count&&!l.overflow;
}
inline size_t format(const Layout& l,char* line,size_t capacity) noexcept {
    if(!line||!capacity)return 0;
    int start=std::snprintf(line,capacity,"RCVR_WORLD count=%u bytes=%u slot=%u space=%u overflow=%u",
        l.count,l.bytes,l.reg,l.space,unsigned(l.overflow));
    if(start<0||size_t(start)>=capacity)return 0;
    size_t pos=size_t(start);
    for(unsigned i=0;i<l.count&&i<sizeof(l.fields)/sizeof(l.fields[0]);++i){
        const auto& f=l.fields[i];
        if(f.key>=fieldCount)return 0;
        int n=std::snprintf(line+pos,capacity-pos," %s=%u/%u/%u/%u/%ux%u",names[f.key],unsigned(f.offset),
                           unsigned(f.bytes),unsigned(f.kind),unsigned(f.scalar),unsigned(f.rows),unsigned(f.cols));
        if(n<0||size_t(n)>=capacity-pos)break;
        pos+=size_t(n);
    }
    return pos;
}
enum class Origin : unsigned { invalid, absolute, highLow, relativeZeroTile };
struct Sample {
    metadata::View observation{};
    double position[3]{}; // actual Unreal world coordinates, centimetres
    float axis[3][3]{};   // right, up, forward in Unreal world coordinates
    Origin origin{};
    float movement[3]{};
    bool hasMovement{};
};
namespace detail {
inline bool safe(const Layout& l) noexcept {
    if(l.overflow||!l.count||l.count>sizeof(l.fields)/sizeof(l.fields[0])||!l.camera.valid()||
       l.camera.reg!=l.reg||l.camera.space!=l.space||l.camera.bytes!=l.bytes)return false;
    uint64_t seen=0;
    for(unsigned i=0;i<l.count;++i){
        const auto& f=l.fields[i];
        if(f.key>=fieldCount||f.bytes>l.bytes||f.offset>l.bytes-f.bytes||(seen&(1ull<<f.key)))return false;
        seen|=1ull<<f.key;
        auto overlap=[&](unsigned at,unsigned n){
            return f.bytes&&n&&f.offset<at+n&&at<unsigned(f.offset)+f.bytes;
        };
        for(const auto& s:l.camera.slots)if(overlap(s.offset,s.bytes))return false;
        for(unsigned j=0;j<i;++j){
            const auto& g=l.fields[j];
            if(overlap(g.offset,g.bytes))return false;
        }
    }
    return true;
}
struct Reader {
    const Layout& l;
    const unsigned char* data;
    const Field* find(const char* name)const noexcept{
        const auto key=keyOf(name);
        for(unsigned i=0;i<l.count;++i)
            if(l.fields[i].key==key)return &l.fields[i];
        return nullptr;
    }
    bool vector(const char* name,float (&v)[3])const noexcept{
        const auto* f=find(name);
        if(!f||f->scalar!=D3D_SVT_FLOAT||f->kind!=D3D_SVC_VECTOR||
           f->rows!=1||(f->cols!=3&&f->cols!=4)||f->bytes!=4*f->cols||f->offset%4)return false;
        std::memcpy(v,data+f->offset,sizeof(v));
        for(float x:v)if(!std::isfinite(x))return false;
        return true;
    }
    bool rotation(const char* name,bool inverse,float (&axes)[3][3])const noexcept{
        const auto* f=find(name);
        if(!f||f->scalar!=D3D_SVT_FLOAT||f->bytes!=64||f->offset%16||
           f->rows!=4||f->cols!=4||(f->kind!=D3D_SVC_MATRIX_COLUMNS&&f->kind!=D3D_SVC_MATRIX_ROWS))return false;
        Matrix m{};
        std::memcpy(&m,data+f->offset,sizeof(m));
        auto get=[&](unsigned i,unsigned j){return f->kind==D3D_SVC_MATRIX_COLUMNS?m.v[j][i]:m.v[i][j];};
        for(unsigned i=0;i<3;++i){
            if(!equal(get(i,3),0.f)||!std::isfinite(get(3,i)))return false;
            for(unsigned j=0;j<3;++j)axes[i][j]=inverse?get(j,i):get(i,j);
        }
        return equal(get(3,3),1.f);
    }
};
} // namespace detail
inline bool valid(const Sample& s) noexcept {
    if(s.origin!=Origin::absolute&&s.origin!=Origin::highLow&&s.origin!=Origin::relativeZeroTile)return false;
    const auto& a=s.axis;
    for(unsigned i=0;i<3;++i){
        if(!std::isfinite(s.position[i])||(s.hasMovement&&!std::isfinite(s.movement[i])))return false;
        for(unsigned j=0;j<3;++j){
            float dot=0.f;
            for(unsigned k=0;k<3;++k)dot+=a[i][k]*a[j][k];
            if(!equal(dot,i==j?1.f:0.f))return false;
        }
        unsigned j=(i+1)%3,k=(i+2)%3;
        if(!equal(a[0][j]*a[1][k]-a[0][k]*a[1][j],a[2][i]))return false;
    }
    return true;
}
// Only decode a completed, CPU-owned copy. Re-read all nine metadata fields
// here to ensure this world's eye, frame and projection belong to that view.
inline bool decode(const Layout& l,const void* bytes,size_t size,const metadata::View& view,
                   Sample& result) noexcept {
    result={};
    Sample s{};
    if(!bytes||size<l.bytes||!detail::safe(l)||
       !metadata::decode(l.camera,bytes,size,view.region,s.observation)||
       std::memcmp(&s.observation,&view,sizeof(view)))return false;
    const detail::Reader r{l,static_cast<const unsigned char*>(bytes)};
    float p[3]{},low[3]{};
    if(r.find("WorldCameraOriginHigh")||r.find("WorldCameraOriginLow")){
        if(!r.vector("WorldCameraOriginHigh",p)||!r.vector("WorldCameraOriginLow",low))return false;
        s.origin=Origin::highLow;
    }else if(r.find("ViewOriginHigh")||r.find("ViewOriginLow")){
        // UB exposes both the double-float origin and a tile-relative
        // position. Disambiguate camera versus world-view origins by
        // requiring the two independent camera encodings to agree.
        float tile[3]{},relative[3]{};
        if(!r.vector("ViewOriginHigh",p)||!r.vector("ViewOriginLow",low)||
           !r.vector("RelativeWorldCameraOriginTO",relative)||!r.vector("ViewTilePosition",tile))return false;
        for(unsigned j=0;j<3;++j){
            if(tile[j]!=0.f||float(double(p[j])+low[j])!=relative[j])return false;
        }
        s.origin=Origin::highLow;
    }else if(r.find("WorldCameraOrigin")){
        if(!r.vector("WorldCameraOrigin",p))return false;
        s.origin=Origin::absolute;
    }else{
        float tile[3]{};
        if(!r.vector("RelativeWorldCameraOrigin",p)||
           !r.vector(r.find("ViewTilePosition")?"ViewTilePosition":"TilePosition",tile))return false;
        // RC's FLWC tile scale is a build parameter. A zero tile gives an
        // absolute coordinate without assuming an engine-version constant.
        for(float x:tile)if(x!=0.f)return false;
        s.origin=Origin::relativeZeroTile;
    }
    for(unsigned i=0;i<3;++i)s.position[i]=double(p[i])+low[i];
    if(r.find("WorldCameraMovementSinceLastFrame")){
        if(!r.vector("WorldCameraMovementSinceLastFrame",s.movement))return false;
        s.hasMovement=true;
    }
    bool located=false;
    for(unsigned n=0;n<2;++n){
        const auto* name=n?"TranslatedWorldToView":"ViewToTranslatedWorld";
        if(!r.find(name))continue;
        float axes[3][3]{};
        if(!r.rotation(name,n!=0,axes))return false;
        for(unsigned i=0;i<3;++i)for(unsigned j=0;j<3;++j){
            if(located&&!equal(axes[i][j],s.axis[i][j]))return false;
            s.axis[i][j]=axes[i][j];
        }
        located=true;
    }
    const char* axesNames[]{"ViewRight","ViewUp","ViewForward"};
    for(unsigned i=0;i<3;++i){
        if(located&&!r.find(axesNames[i]))continue;
        float v[3]{};
        if(!r.vector(axesNames[i],v))return false;
        for(unsigned j=0;j<3;++j){
            if(located&&!equal(v[j],s.axis[i][j]))return false;
            s.axis[i][j]=v[j];
        }
    }
    if(!valid(s))return false;
    result=s;return true;
}
} // namespace rcvr::fg::metadata::world
