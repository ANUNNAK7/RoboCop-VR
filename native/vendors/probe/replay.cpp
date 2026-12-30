#include "candidate.hpp"
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <set>
using namespace rcvr::trace;
// Offline reproduction against the captured diagnostic samples only.
// One ViewTrace file per invocation. Older builds enforced x == width.
int wmain(int argc,wchar_t** argv){
    if(argc!=3)return 1;
    const bool rc=std::wcscmp(argv[2],L"rc")==0;
    if(!rc&&std::wcscmp(argv[2],L"ub")!=0)return 1;
    auto* log=_wfopen(argv[1],L"rb");
    if(!log)return 2;
    Hits<192> lines;
    std::set<Id> velocity;
    unsigned inspected=0,matched=0,negative=0,last=0;
    auto process=[&]{
        if(!lines.count)return;
        ++inspected;
        auto found=detect(lines);
        if(found&&found.layout==(rc?Layout::sixTargets:Layout::separateVelocity)&&
           found.x==(rc?1412u:2112u)&&found.width==(rc?1409u:2112u)&&found.height==(rc?1585u:2376u)){
            ++matched;
            velocity.insert(found.motion);
            auto copy=lines;
            for(unsigned i=0;i<copy.count;++i)if(copy.data[i].s.generation==found.motion)
                copy.data[i].mask=1;
            if(!detect(copy))++negative;
            copy=lines;
            for(unsigned i=0;i<copy.count;++i)if(copy.data[i].s.generation==found.depth)
                copy.data[i].s.generation+=500000;
            if(!detect(copy))++negative;
            copy=lines;
            for(unsigned i=0;i<copy.count;++i)if(copy.data[i].s.generation==found.motion)
                copy.data[i].flags|=defaultRT;
            if(!detect(copy))++negative;
            copy=lines;
            for(unsigned i=0;i<lines.count;++i)if(lines.data[i].s.generation==found.motion){
                auto h=lines.data[i];h.s.generation+=500000;copy.record(h);
            }
            if(detect(copy).ambiguous)++negative;
        }
        lines.count=0;
    };
    char line[2048];
    while(std::fgets(line,sizeof line,log)){
        auto* p=std::strstr(line,"RCVR_PLANE ");
        if(!p)continue;
        Hit h{};
        unsigned f=0,dev=0,chain=0,rt=0,ds=0,unknown=0,read=0,origin=0;
        int n=std::sscanf(p,"RCVR_PLANE f=%u mask=%u view=%ux%u tex=%ux%u fmt=%u id=%llu dsv=%llu slot=%u mrt=%u dev=%u chain=%u defaultRTV=%u defaultDSV=%u unknownDSV=%u dsvReadHint=%u origin=%u rightX=%u",
            &f,&h.mask,&h.w,&h.h,&h.s.w,&h.s.h,&h.s.format,&h.s.generation,&h.depth,&h.slot,&h.mrt,
            &dev,&chain,&rt,&ds,&unknown,&read,&origin,&h.rightX);
        if(n==18&&!rc)h.rightX=h.w;
        else if(n!=19)return 3;
        if(!origin||dev!=1||chain!=3||h.w!=(rc?1409u:2112u)||h.h!=(rc?1585u:2376u))continue;
        if(f!=last)process();
        last=f;
        h.flags=rt|(ds<<1)|(unknown<<2)|(read<<3);
        if(!lines.record(h))return 4;
    }
    process();
    std::fclose(log);
    std::printf("%s candidate frames=%u/%u distinct_motion_ids=%zu rejected_mutations=%u/%u verified=0\n",
        rc?"rc":"ub",matched,inspected,velocity.size(),negative,4*inspected);
    return inspected>=4&&matched==inspected&&negative==matched*4?0:5;
}
