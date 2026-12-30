#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifndef UNICODE
#define UNICODE 1
#endif
#ifndef _UNICODE
#define _UNICODE 1
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#include <windows.h>
#include <dxgi1_2.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#define XR_NO_PROTOTYPES
#include "../vendor/openxr/openxr.h"
#include "../vendor/openxr/openxr_platform.h"
#include "../core/tracking.hpp"
#include <algorithm>
#include <array>
#include <vector>
#include <string>
#include <memory>
#include <cstring>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <chrono>

namespace host {
using namespace rcvr;
using Clock=std::chrono::steady_clock;
inline void report(const char* line){ std::puts(line); std::fflush(stdout); }
[[noreturn]] inline void fail(const char* what){throw std::runtime_error(what);}
inline bool wristOption(const std::wstring& option,Calibration& calibration){
    for(int angle=-60;angle<=-20;angle+=5){
        if(option==L"wrist="+std::to_wstring(angle)){
            calibration.pitchDeg=angle;
            return true;
        }
    }
    return false;
}
inline void hr(HRESULT r,const char* why){
    if(FAILED(r)){char s[200];std::snprintf(s,sizeof(s),"%s 0x%08lx",why,(unsigned long)r);fail(s);}
}
inline void check(XrResult result,const char* why){
    if(XR_FAILED(result))throw std::runtime_error(std::string(why)+" xr="+std::to_string(int(result)));
}
template<class T> struct Com {
    T* p=nullptr;
    Com()=default;
    Com(const Com&)=delete;
    Com& operator=(const Com&)=delete;
    Com(Com&& b) noexcept : p(b.p){ b.p=nullptr; }
    Com& operator=(Com&& b) noexcept {if(this!=&b){reset();p=b.p;b.p=nullptr;}return *this;}
    ~Com(){reset();}
    void reset(){if(p)p->Release();p=nullptr;}
    T** put(){reset();return &p;}
    T* operator->()const{return p;}
    explicit operator bool()const{return p!=nullptr;}
};
inline XrPosef identity(){return {{0,0,0,1},{0,0,0}};}
inline Sample sample(XrPosef t,bool valid=true){
    const auto& p=t.position;const auto& q=t.orientation;
    return {{{p.x,p.y,p.z},{q.x,q.y,q.z,q.w}},valid};
}
inline XrPosef xrPose(Pose p){
    const auto& q=p.q;
    return {{float(q.x),float(q.y),float(q.z),float(q.w)},
            {float(p.p.x),float(p.p.y),float(p.p.z)}};
}
struct Graphics {
    Com<ID3D11Device> device;
    Com<ID3D11DeviceContext> context;
    void create(const XrGraphicsRequirementsD3D11KHR* req){
        Com<IDXGIAdapter1> adapter;
        if(req){
            Com<IDXGIFactory1> factory;
            hr(CreateDXGIFactory1(__uuidof(IDXGIFactory1),(void**)factory.put()),"DXGI factory");
            for(UINT i=0;;++i){
                auto r=factory->EnumAdapters1(i,adapter.put());
                if (r==DXGI_ERROR_NOT_FOUND) fail("XR graphics adapter missing");
                hr(r,"DXGI adapter");
                DXGI_ADAPTER_DESC1 desc{};
                hr(adapter->GetDesc1(&desc),"DXGI description");
                if(std::memcmp(&req->adapterLuid,&desc.AdapterLuid,sizeof(LUID))==0) break;
            }
        }
        const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
        D3D_FEATURE_LEVEL obtained{};
        hr(D3D11CreateDevice(adapter.p,req?D3D_DRIVER_TYPE_UNKNOWN:D3D_DRIVER_TYPE_WARP,
            nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,levels,2,D3D11_SDK_VERSION,
            device.put(),&obtained,context.put()),"D3D11 device");
        if(req && obtained<req->minFeatureLevel)fail("XR requires a newer D3D feature level");
    }
};
}
