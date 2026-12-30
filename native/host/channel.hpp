#pragma once
#include "common.hpp"
#include "../bridge/wire.hpp"
#include <ctime>
namespace host {
inline std::wstring modDirectory(const std::wstring& file){
    return file.substr(0,file.find_last_of(L'\\'))+L"\\ue4ss\\Mods\\RCVRStereo";
}
struct Channel {
    HANDLE handle=INVALID_HANDLE_VALUE;
    std::uint32_t token=0,seq=0;
    bool active=false;
    Channel()=default;
    Channel(const Channel&)=delete;
    ~Channel(){
        if(handle!=INVALID_HANDLE_VALUE){
            clear();
            CloseHandle(handle);
        }
    }
    void open(const std::wstring& file){
        const auto dir=modDirectory(file);
        for(auto sub:{L"\\RCVR-v2.txt",L"\\Scripts\\main.lua",L"\\Scripts\\rig.lua",L"\\Scripts\\display.lua",
                      L"\\Scripts\\stream.lua",L"\\Scripts\\avatar.lua",L"\\Scripts\\grasp.lua",L"\\Scripts\\controls.lua",
                      L"\\Scripts\\equipment_vr.lua",L"\\Scripts\\weapon.lua",L"\\Scripts\\fire.lua",L"\\Scripts\\hud.lua",
                      L"\\Scripts\\holster_vr.lua",L"\\Scripts\\scanner.lua",L"\\Scripts\\action.lua",
                      L"\\Scripts\\holster.lua",L"\\Scripts\\shoulder.lua",L"\\Scripts\\gait.lua",L"\\Scripts\\palms.lua",L"\\Scripts\\contact_vr.lua",L"\\Scripts\\props_vr.lua",L"\\Scripts\\impact.lua",L"\\Scripts\\armor.lua",L"\\Scripts\\impact_vr.lua",L"\\Scripts\\armor_vr.lua",L"\\Scripts\\glass_vr.lua",L"\\Scripts\\rcvr_paths.lua"}){
            auto attr=GetFileAttributesW((dir+sub).c_str());
            if(attr==INVALID_FILE_ATTRIBUTES||(attr&FILE_ATTRIBUTE_DIRECTORY))fail("Stereo module 0.9.22 is not installed");
        }
        const auto path=dir+L"\\frame.rcvr";
        // Precreated, fixed length file in our own mod directory. A single
        // writer is allowed. A stale packet expires even after hard exit.
        handle=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
                           FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
        if(handle==INVALID_HANDLE_VALUE)fail("Cannot open stereo channel");
        BY_HANDLE_FILE_INFORMATION info{};
        if(!GetFileInformationByHandle(handle,&info)||(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||
           info.nNumberOfLinks!=1||info.nFileSizeHigh||info.nFileSizeLow!=sizeof(wire::Packet))
            fail("Invalid stereo channel");
        char magic[4]{};DWORD got=0;
        if(!ReadFile(handle,magic,4,&got,nullptr)||got!=4||std::memcmp(magic,"RCV2",4))
            fail("Stereo channel version mismatch");
        token=std::uint32_t(GetTickCount64()^(std::uint64_t(GetCurrentProcessId())<<13))|1u;
        seq=token%256;
    }
    static std::uint32_t seconds(){return std::uint32_t(std::time(nullptr));}
    bool send(const wire::Packet& packet)noexcept{
        DWORD n=0;
        LARGE_INTEGER zero{};
        if(!SetFilePointerEx(handle,zero,nullptr,FILE_BEGIN)||
           !WriteFile(handle,&packet,sizeof(packet),&n,nullptr)||n!=sizeof(packet))return false;
        active=(packet.flags&wire::live)!=0;
        return true;
    }
    void clear()noexcept{
        if(active)send(wire::pack({},token,++seq,seconds(),0,0,0));
    }
};
}
