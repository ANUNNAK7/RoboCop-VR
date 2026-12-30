#pragma once
#include "view.hpp"
#include <d3d12shader.h>

namespace rcvr::fg::metadata {
namespace reflection_detail {
inline unsigned semantic(const char* name) noexcept {
    if(!name)return Layout::count;
    if(!std::strncmp(name,"View_",5)||!std::strncmp(name,"View.",5))name+=5;
    constexpr const char* names[]{"ViewToClip","ViewToClipNoAA","ClipToPrevClip",
        "ClipToPrevClipWithAA","TemporalAAJitter","ViewRectMinAndSize","FrameNumber","ViewRectMin","ViewSizeAndInvSize"};
    static_assert(sizeof(names)/sizeof(*names)==Layout::count);
    for(unsigned j=0;j<Layout::count;++j)if(!std::strcmp(name,names[j]))return j;
    return Layout::count;
}
// Reflection has no member byte count. Only these exact non-array, non-struct
// types have a known packed extent independent of neighbouring padding.
inline unsigned fieldBytes(unsigned j,const D3D12_SHADER_TYPE_DESC& t) noexcept {
    const bool matrix=j<Layout::jitter,scalar=j==Layout::frame;
    if(j>=Layout::count||t.Elements||t.Members||
       t.Type!=((j==Layout::region||scalar)?D3D_SVT_UINT:D3D_SVT_FLOAT)||
       t.Rows!=(matrix?4u:1u)||t.Columns!=(scalar?1u:4u))return 0;
    if(matrix)return t.Class==D3D_SVC_MATRIX_ROWS||t.Class==D3D_SVC_MATRIX_COLUMNS?64u:0u;
    if(t.Class!=(scalar?D3D_SVC_SCALAR:D3D_SVC_VECTOR))return 0;
    return scalar?4u:16u;
}
inline bool nested(ID3D12ShaderReflectionType* type,const D3D12_SHADER_TYPE_DESC& t,
                   const D3D12_SHADER_VARIABLE_DESC& d,Layout& l,unsigned& budget) noexcept {
    if(t.Class!=D3D_SVC_STRUCT||t.Elements||t.Members<Layout::count||t.Members>budget||
       !d.Size||d.Size>l.bytes||d.StartOffset>l.bytes-d.Size||d.StartOffset%16)return false;
    budget-=t.Members;
    unsigned next=0;
    for(unsigned i=0;i<t.Members;++i){
        auto* member=type->GetMemberTypeByIndex(i);
        auto* name=type->GetMemberTypeName(i);
        D3D12_SHADER_TYPE_DESC m{};
        if(!name||!member||FAILED(member->GetDesc(&m))||m.Offset<next||m.Offset>=d.Size)return false;
        const unsigned j=semantic(name);
        if(j==Layout::count){next=m.Offset+1;continue;}
        const unsigned bytes=fieldBytes(j,m);
        if(l.slots[j].bytes||!bytes||bytes>d.Size-m.Offset)return false;
        l.slots[j]={d.StartOffset+m.Offset,bytes,m.Class==D3D_SVC_MATRIX_COLUMNS};
        next=m.Offset+bytes;
    }
    return true;
}
inline bool candidate(ID3D12ShaderReflectionConstantBuffer* cb,const D3D12_SHADER_BUFFER_DESC& desc,
                      Layout& result,unsigned& budget) noexcept {
    Layout l{};
    l.bytes=desc.Size;
    if(!l.bytes||l.bytes>65536)return false;
    for(unsigned i=0;i<desc.Variables;++i){
        auto* v=cb->GetVariableByIndex(i);
        D3D12_SHADER_VARIABLE_DESC d{};
        if(!v||FAILED(v->GetDesc(&d))||!d.Name)return false;
        const unsigned j=semantic(d.Name);
        if(j==Layout::count&&desc.Variables!=1)continue;
        auto* type=v->GetType();
        D3D12_SHADER_TYPE_DESC t{};
        if(!type||FAILED(type->GetDesc(&t)))return false;
        if(desc.Variables==1){
            if(!nested(type,t,d,l,budget))return false;
            continue;
        }
        if(l.slots[j].bytes||!d.Size||fieldBytes(j,t)!=d.Size)return false;
        l.slots[j]={d.StartOffset,d.Size,t.Class==D3D_SVC_MATRIX_COLUMNS};
    }
    if(!l.valid())return false;
    // Aliased and nested buffers require the complete nine-field signature.
    if(desc.Variables==1||std::strcmp(desc.Name,"View"))
        for(const auto& s:l.slots)if(!s.bytes)return false;
    result=l;return true;
}
inline bool binding(ID3D12ShaderReflection* shader,const char* name,unsigned resources,Layout& l) noexcept {
    D3D12_SHADER_INPUT_BIND_DESC bound{};
    if(FAILED(shader->GetResourceBindingDescByName(name,&bound))||!bound.Name||std::strcmp(bound.Name,name)||
       bound.Type!=D3D_SIT_CBUFFER||bound.BindCount!=1||bound.BindPoint==UINT32_MAX||bound.Space==UINT32_MAX)
        return false;
    unsigned matches=0;
    for(unsigned i=0;i<resources;++i){
        D3D12_SHADER_INPUT_BIND_DESC b{};
        if(FAILED(shader->GetResourceBindingDesc(i,&b)))return false;
        if(b.Type!=D3D_SIT_CBUFFER||b.Space!=bound.Space||b.BindPoint>bound.BindPoint)continue;
        if(b.BindCount&&bound.BindPoint-b.BindPoint>=b.BindCount)continue;
        if(!b.Name||std::strcmp(b.Name,name)||b.BindPoint!=bound.BindPoint||b.BindCount!=1)return false;
        ++matches;
    }
    if(matches!=1)return false;
    l.reg=bound.BindPoint;l.space=bound.Space;
    return true;
}
} // namespace reflection_detail

// Keep only the resulting layout and stage. The optional index is used to
// report the same buffer when the shader includes unrelated constant buffers.
inline bool reflectUnique(ID3D12ShaderReflection* shader,Layout& result,unsigned& selected) noexcept {
    result={};selected=UINT32_MAX;
    D3D12_SHADER_DESC s{};
    if(!shader||FAILED(shader->GetDesc(&s))||s.ConstantBuffers>256||s.BoundResources>4096)return false;
    unsigned index=UINT32_MAX,budget=8192;
    Layout found{};
    for(unsigned i=0;i<s.ConstantBuffers;++i){
        auto* cb=shader->GetConstantBufferByIndex(i);
        D3D12_SHADER_BUFFER_DESC desc{};
        if(!cb||FAILED(cb->GetDesc(&desc))||!desc.Name||!*desc.Name)return false;
        if(desc.Type!=D3D_CT_CBUFFER)continue;
        if(desc.Variables>4096||desc.Variables>budget)return false;
        budget-=desc.Variables;
        Layout l{};
        if(!reflection_detail::candidate(cb,desc,l,budget))continue;
        if(index!=UINT32_MAX||!reflection_detail::binding(shader,desc.Name,s.BoundResources,l))return false;
        index=i;
        found=l;
    }
    if(index==UINT32_MAX)return false;
    result=found;selected=index;
    return true;
}
inline bool reflect(ID3D12ShaderReflection* shader,Layout& result) noexcept {
    unsigned ignored{};
    return reflectUnique(shader,result,ignored);
}
} // namespace rcvr::fg::metadata
