#pragma once
#include <windows.h>
#include <objidl.h>
#include <dxcapi.h>
#include <wrl/client.h>
#include "world.hpp"

namespace rcvr::fg::metadata::dxil {
// Read-only, synchronous init_pipeline inspection. The caller owns a trusted
// dxcompiler.dll handle for the duration of all calls. No loader calls under
// DllMain, no retained shader bytes, COM objects or engine pointers.
enum class Status : unsigned {
    ok, badContainer, missingDxil, missingStat, wrongStage, noFactory,
    noUtils, noReflection, noDescription, noView, incompatible
};
struct FieldInfo {
    unsigned offset{},size{},kind{},scalar{},rows{},cols{},elements{},members{};
};
struct Report {
    Status status{Status::badContainer};
    HRESULT hr{S_OK};
    unsigned fields{},bad{},slot{UINT_MAX},space{UINT_MAX},bytes{},variables{},nested{},used{};
    unsigned cbuffers{},stage{UINT_MAX},statBytes{};
    FieldInfo type[Layout::count]{};
};
inline DxcCreateInstanceProc factory(HMODULE trustedDxc) noexcept {
    DxcCreateInstanceProc create{};
    auto proc=trustedDxc?GetProcAddress(trustedDxc,"DxcCreateInstance"):nullptr;
    static_assert(sizeof(proc)==sizeof(create));
    std::memcpy(&create,&proc,sizeof(proc));
    return create;
}

namespace detail {
inline unsigned word(const unsigned char* p) noexcept {
    unsigned x;
    std::memcpy(&x,p,sizeof(x));
    return x;
}
// Only inspect a complete, ordinary shader-model 6 DXIL container. Require
// both program and STAT headers and bound every offset before touching it.
inline Status validate(const void* code,size_t length,unsigned expected,Report& r) noexcept {
    auto* data=static_cast<const unsigned char*>(code);
    if(!data || length<32 || length>16*1024*1024 || std::memcmp(data,"DXBC",4) ||
       word(data+24)!=length)return Status::badContainer;
    const unsigned parts=word(data+28);
    unsigned end=32+4*parts;
    if(!parts || parts>128 || end>length)return Status::badContainer;
    unsigned version[2]{};
    for(unsigned i=0;i<parts;++i){
        const auto start=word(data+32+4*i);
        if(start<end || start%4 || start>length-8)return Status::badContainer;
        const auto bytes=word(data+start+4);
        if(bytes>length-start-8)return Status::badContainer;
        end=start+8+bytes;
        const bool dx=!std::memcmp(data+start,"DXIL",4),stat=!std::memcmp(data+start,"STAT",4);
        if(!dx && !stat)continue;
        auto* p=data+start+8;
        auto& tag=version[stat?1:0];
        if(tag || bytes<28 || bytes%4 || word(p+4)!=bytes/4 || std::memcmp(p+8,"DXIL",4))
            return Status::badContainer;
        const auto offset=word(p+16),size=word(p+20);
        if(offset<16 || offset>bytes-12 || size<4 || size>bytes-8-offset ||
            word(p+8+offset)!=0xdec04342u)return Status::badContainer;
        tag=word(p);
        if((tag&0xf0u)!=0x60u)return Status::badContainer;
        if(stat)r.statBytes=bytes;
    }
    if(!version[0])return Status::missingDxil;
    r.stage=version[0]>>16;
    if(!version[1])return Status::missingStat;
    if(version[0]!=version[1])return Status::badContainer;
    if(r.stage!=expected || (expected!=D3D12_SHVER_PIXEL_SHADER && expected!=D3D12_SHVER_VERTEX_SHADER &&
                            expected!=D3D12_SHVER_COMPUTE_SHADER))return Status::wrongStage;
    return Status::ok;
}
inline void field(Report& r,const char* name,unsigned start,unsigned size,bool used,
                  const D3D12_SHADER_TYPE_DESC& t) noexcept {
    const unsigned j=reflection_detail::semantic(name);
    if(j==Layout::count)return;
    const unsigned bit=1u<<j;
    if((r.fields&bit)||!size||size!=reflection_detail::fieldBytes(j,t)||start%(j==Layout::frame?4u:16u)||
       size>r.bytes||start>r.bytes-size)r.bad|=bit;
    r.fields|=bit;
    if(used)r.used|=bit;
    r.type[j]={start,size,unsigned(t.Class),unsigned(t.Type),t.Rows,t.Columns,t.Elements,t.Members};
}
// Reports alone never authorize reading memory in place of a valid View layout.
inline bool inspect(ID3D12ShaderReflection* shader,Report& r,unsigned selected) noexcept {
    bool found=false;
    unsigned budget=8192,best=0;
    for(unsigned i=0;i<r.cbuffers && !found;++i){
        if(selected!=UINT_MAX && i!=selected)continue;
        auto* cb=shader->GetConstantBufferByIndex(i);
        D3D12_SHADER_BUFFER_DESC desc{};
        if(!cb || FAILED(cb->GetDesc(&desc)) || !desc.Name || desc.Type!=D3D_CT_CBUFFER ||
           desc.Variables>4096 || desc.Variables>budget)continue;
        found=selected==i || !std::strcmp(desc.Name,"View");
        Report item{};
        item.stage=r.stage;item.cbuffers=r.cbuffers;item.statBytes=r.statBytes;
        item.bytes=desc.Size;item.variables=desc.Variables;
        D3D12_SHADER_INPUT_BIND_DESC binding{};
        if(SUCCEEDED(shader->GetResourceBindingDescByName(desc.Name,&binding)) && binding.Type==D3D_SIT_CBUFFER){
            item.slot=binding.BindPoint;
            item.space=binding.Space;
        }
        budget-=desc.Variables;
        for(unsigned j=0;j<desc.Variables;++j){
            auto* var=cb->GetVariableByIndex(j);
            D3D12_SHADER_VARIABLE_DESC d{};
            if(!var || FAILED(var->GetDesc(&d)))continue;
            auto* type=var->GetType();
            D3D12_SHADER_TYPE_DESC t{};
            if(!type || FAILED(type->GetDesc(&t)))continue;
            const bool used=(d.uFlags&D3D_SVF_USED)!=0;
            field(item,d.Name,d.StartOffset,d.Size,used,t);
            if(t.Class!=D3D_SVC_STRUCT || t.Members>budget || t.Elements)continue;
            ++item.nested;
            budget-=t.Members;
            for(unsigned k=0;k<t.Members;++k){
                auto* member=type->GetMemberTypeByIndex(k);
                D3D12_SHADER_TYPE_DESC m{};
                if(!member || FAILED(member->GetDesc(&m)) || m.Offset>d.Size ||
                   m.Offset>UINT_MAX-d.StartOffset)continue;
                auto* name=type->GetMemberTypeName(k);
                unsigned size=reflection_detail::fieldBytes(reflection_detail::semantic(name),m);
                if(size>d.Size-m.Offset)size=0;
                field(item,name,d.StartOffset+m.Offset,size,used,m);
            }
        }
        unsigned score=0;
        for(unsigned mask=item.fields;mask;mask&=mask-1)++score;
        if(found || score>best){best=score;r=item;}
    }
    return found;
}
} // namespace detail

inline bool read(DxcCreateInstanceProc create,const void* code,size_t bytes,unsigned expected,
                 Layout& output,Report* report=nullptr,world::Layout* camera=nullptr) noexcept {
    output={};
    if(camera)*camera={};
    Report r{};
    auto done=[&](Status status){
        r.status=status;
        if(report)*report=r;
        return status==Status::ok;
    };
    const auto status=detail::validate(code,bytes,expected,r);
    if(status!=Status::ok)return done(status);
    if(!create)return done(Status::noFactory);
    // Keep every DXC/COM object on the calling thread, released before
    // shader_desc.code goes out of scope. Never call D3DReflect on DXIL.
    Microsoft::WRL::ComPtr<IDxcUtils> utils;
    r.hr=create(CLSID_DxcUtils,IID_PPV_ARGS(&utils));
    if(FAILED(r.hr)||!utils)return done(Status::noUtils);
    DxcBuffer buffer{code,bytes,0};
    Microsoft::WRL::ComPtr<ID3D12ShaderReflection> shader;
    r.hr=utils->CreateReflection(&buffer,IID_PPV_ARGS(&shader));
    if(FAILED(r.hr)||!shader)return done(Status::noReflection);
    D3D12_SHADER_DESC d{};
    r.hr=shader->GetDesc(&d);
    if(FAILED(r.hr)||d.ConstantBuffers>256)return done(Status::noDescription);
    if((d.Version>>16)!=expected)return done(Status::wrongStage);
    r.cbuffers=d.ConstantBuffers;
    unsigned selected{};
    const bool valid=reflectUnique(shader.Get(),output,selected);
    if(report && !detail::inspect(shader.Get(),r,selected) && !valid &&
       r.fields!=((1u<<Layout::count)-1))return done(Status::noView);
    if(!valid)return done(Status::incompatible);
    if(camera)world::reflect(shader.Get(),selected,*camera,&output);
    return done(Status::ok);
}
} // namespace rcvr::fg::metadata::dxil
