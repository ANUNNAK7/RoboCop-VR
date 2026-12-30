#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "../protocol.hpp"
#include "../marker.hpp"
#include <cstdlib>
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"pose id check failed at %d\n",__LINE__);return 1;}}while(false)
#include <cstdio>
#include <array>
using namespace host;
using namespace rcvr::direct;
namespace {
void paint(uint32_t* p,unsigned width,uint32_t id,bool ten,bool bgra,unsigned prefix=0xb20000u){
    const auto low=id&255,red=id>>8,green=prefix|(low<<8)|(255-low);
    const auto blue=red^0x5D9C33u^(low*0x010101u);
    for(int i=0;i<24;i++){
        auto* q=p+marker::col(width,i);
        const auto v=1u<<(23-i);
        const uint32_t m=ten?1023:255;
        const auto r=(red&v)?m:0,g=(green&v)?m:0,b=(blue&v)?m:0;
        q[-1]=q[0]=q[1]=ten?r|(g<<10)|(b<<20):bgra?b|(g<<8)|(r<<16):r|(g<<8)|(b<<16);
    }
}
}
int main(){
    std::array<uint32_t,4224> values{};
    for(auto id:{1u,137u,256u,266u,0x81545f7bu,0xffffffffu})
    for(unsigned format=0;format<3;format++)for(auto narrow:{true,false}){
        const bool ten=format==0,bgra=format==2;
        values.fill(0);
        const auto w=narrow?4224u:1920u,h=narrow?1584u:1080u;
        const auto width=narrow?w/3*2:w;
        auto p=values.data()+(narrow?w/6:0);
        auto low=id&255;
        auto shift=ten?12u:8u;
        paint(p,width,id,ten,bgra);
        CHECK(marker::readFamily(values.data(),w,h,shift)==int(low));
        CHECK(marker::readPose(values.data(),w,h,shift,bgra)==id);
        const auto picked=marker::selectFamilyRow(values.data(),w,h,shift);
        CHECK(picked.pixels==p&&picked.width==width&&marker::readPose(picked,bgra)==id);
        if(ten)CHECK(!marker::readPose(picked,true));
        if(bgra){
            const auto swapped=(id^((0x5D9C33u^(low*0x010101u))<<8));
            CHECK(swapped!=id&&marker::readPose(picked,bgra)!=swapped);
        }
        CHECK(poseCode(poseTag(7,id),7,int(low))==id);
        CHECK(!poseCode(poseTag(7,id),12,int(low)));
        CHECK(!poseCode(poseTag(7,id),7,int(low^4)));
        for(int j=0;j<24;j++)for(unsigned k=0;k<3;k++){
            auto& bit=p[marker::col(width,j)];
            const auto saved=bit;
            bit^=(ten?1023u:255u)<<(k*(ten?10u:8u));
            CHECK(!marker::readPose(values.data(),w,h,shift,bgra));
            bit=saved;
        }
    }
    // Both samples lie inside the full-width strip. The fallback carries
    // a different high word and the SAME low byte as the full-width code.
    for(unsigned format=0;format<3;format++){
        values.fill(0);
        const bool ten=format==0,bgra=format==2;
        const unsigned shift=ten?12u:8u;
        const unsigned w=4224,h=1584,full=0x187u,inner=0x8bcdef87u;
        auto* p=values.data();
        paint(p+w/6,2*w/3,inner,ten,bgra);
        CHECK(marker::readPose(p,w,h,shift,bgra)==inner);
        paint(p,w,full,ten,bgra);
        CHECK(marker::readPose(p,w,h,shift,bgra)==full);
        // A broken red check on the primary canvas MUST NOT select the
        // still-decodable inner marker, even if its low byte matches.
        auto* bad=p+marker::col(w,8);
        for(int i=-1;i<=1;i++)bad[i]^=ten?1023u:bgra?0xff0000u:255u;
        CHECK(marker::readFamily(p,w,h,shift)==int(full&255));
        CHECK(marker::readPose(p+w/6,2*w/3,h,shift,bgra)==inner);
        CHECK(!marker::readPose(p,w,h,shift,bgra));
        paint(p,w,full,ten,bgra,0xd60000u);
        CHECK(marker::readFamily(p,w,h,shift)==marker::rawTag+int(full&255));
        CHECK(!marker::readPose(p,w,h,shift,bgra));
        // An invalid green header, in contrast, permits both readers to
        // select the same centered canvas.
        bad=p+marker::col(w,0);
        for(int i=-1;i<=1;i++)bad[i]^=(ten?1023u:255u)<<(ten?10:8);
        CHECK(marker::readFamily(p,w,h,shift)==int(inner&255));
        CHECK(marker::readPose(p,w,h,shift,bgra)==inner);
    }
    CHECK(!marker::readPose(nullptr,4224,1584,12));
    CHECK(!marker::readPose(values.data(),4224,1584,32));
    puts("PASS 36 full pose variants, 2592 damaged channels, BGRA, mixed canvases, stale/mixed tags");
}
