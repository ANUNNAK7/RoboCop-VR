#pragma once
#include "channel.hpp"
#include "theater.hpp"

namespace host {
inline Rig desktopRig(XrTime time){
    RigOrigin origin;
    RigInput raw;
    raw.head={Pose{},true};
    raw.predictedNs=time;
    constexpr double half=.7853981633974483;
    for(int i=0;i<2;++i){
        Pose eye{{i?.032:-.032,0,0},{}};
        raw.eyes[i]={{eye,true},{-half,half,half,-half},time};
    }
    return buildRig(raw,origin,768,768,{},1);
}

inline void preview(HANDLE stop,const std::wstring& file,unsigned mode=0,int limitSeconds=0){
    Channel writer;
    writer.open(file);
    GameWindow game;game.file=file;
    auto started=Clock::now(),checkAt=started;
    report("READY");
    bool last=false;
    const auto statusFile=modDirectory(file)+L"\\QA\\state.txt";
    while(!stop||WaitForSingleObject(stop,0)==WAIT_TIMEOUT){
        auto now=Clock::now();
        if(limitSeconds&&now-started>std::chrono::seconds(limitSeconds))break;
        if(!game.hwnd){
            if(now-started>std::chrono::minutes(3))fail("Game window not found");
            game.find();
            if(!game.hwnd){Sleep(200);continue;}
            report("MONO");
        }
        if(!game.live())break;
        if(IsIconic(game.hwnd)){writer.clear();Sleep(100);continue;}
        auto time=std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
        auto sample=desktopRig(time);
        auto p=wire::pack(sample,writer.token,++writer.seq,Channel::seconds(),768,768,wire::desktop|mode);
        if(!writer.send(p))fail("Cannot publish game pose");
        if(now>=checkAt){
            checkAt=now+std::chrono::milliseconds(300);
            auto* fp=_wfopen(statusFile.c_str(),L"rb");
            if(fp){
                char state[40]{};
                unsigned token=0;
                int parsed=std::fscanf(fp,"%u %39s",&token,state);
                std::fclose(fp);
                if(parsed==2&&token==writer.token){
                    bool showing=std::strcmp(state,"STEREO")==0;
                    if(showing!=last){report(showing?"STEREO":"MONO");last=showing;}
                    if(std::strcmp(state,"ERROR")==0)fail("Game camera adapter failed. See UE4SS.log");
                }
            }
        }
        Sleep(14);
    }
}
}
