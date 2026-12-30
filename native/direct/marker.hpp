#pragma once
#include <stdint.h>

namespace host::marker {
constexpr int missing=-1,bad=-2,rawTag=256,cinemaTag=512;
inline unsigned col(unsigned width,int i){return unsigned((404+4+8*i)*uint64_t(width)/1000);}
inline unsigned row(unsigned height){return height/100;}
// Half-open GPU copy bounds, including the decoder's one-pixel neighbours.
// Retain the original X offsets and full-width row layout for older peers.
struct Strip { unsigned left,right,y; };
inline Strip strip(unsigned width,unsigned height){
    if(width<320)return {0,width,row(height)};
    return {col(width,0)-1,col(width,23)+2,row(height)};
}
inline int read(const uint32_t* pixels,unsigned width,unsigned greenShift=8){
    if(width<320)return missing;
    unsigned code=0,rb=0;
    bool colour=greenShift==8||greenShift==12;
    for(int i=0;i<24;++i){
        auto x=col(width,i);
        int light=0;
        for(int j=-1;j<=1;++j)light+=(pixels[x+j]>>greenShift)&255;
        if(light>3*60&&light<3*175)return i>=8?bad:missing;
        code=(code<<1)|(light>=3*175);
        if(i==7&&code!=0xb2&&code!=0xd6)return missing;
        if(colour){
            const auto v=pixels[x];
            const auto r=(v>>(greenShift==8?0:2))&255,b=(v>>(greenShift==8?16:22))&255;
            if((r<60&&b<60)||(r>175&&b>175))rb=(rb<<1)|(r>175);
            else colour=false;
        }
    }
    const auto id=(code>>8)&255;
    if((code&255)!=(id^255))return bad;
    const int base=int(id)+((code>>16)==0xd6?rawTag:0);
    if(colour&&rb!=code&&((rb^(rb>>8)^(rb>>16))&255)==0x5a)
        return base+cinemaTag+int((rb&65535)<<10);
    return base;
}
// A 4:3 view per eye gives equal angular density in Rogue City. Its
// Slate HUD can stay on a centered 16:9 canvas while the world fills both
// 4:3 views. The narrower decoder (including neighbours) lies entirely
// inside strip(width,height). Keep both the header and checksum mandatory.
struct FamilyRow {
    const uint32_t* pixels{};
    unsigned width{},greenShift{};
    int code{missing};
};
inline FamilyRow selectFamilyRow(const uint32_t* pixels,unsigned width,unsigned height,unsigned greenShift=8) noexcept {
    if(!pixels||width<320||greenShift>24)return {};
    const int full=read(pixels,width,greenShift);
    if(full>=0||width<960||width*3u!=height*8u||width%6u)return {pixels,width,greenShift,full};
    pixels+=width/6u;
    width=width/3u*2u;
    return {pixels,width,greenShift,read(pixels,width,greenShift)};
}
inline int readFamily(const uint32_t* pixels,unsigned width,unsigned height,unsigned greenShift=8) noexcept {
    return selectFamilyRow(pixels,width,height,greenShift).code;
}
// Zero means unverified. Read all three channels from the same fenced row.
// Never switch to a different canvas after accepting a legacy code. B2
// and the extended checksum can otherwise belong to different poses.
inline uint32_t readPose(const FamilyRow& selected,bool bgra=false) noexcept {
    const auto shift=selected.greenShift;
    if(!selected.pixels||selected.width<320||selected.code<0||selected.code>255||
       (shift!=8&&shift!=12)||(bgra&&shift!=8))return 0;
    // The XOR check is symmetric in R and B, so the order has to come
    // from the actual resource format. It cannot be inferred from the row.
    const unsigned offsets[]{shift==12?2u:bgra?16u:0u,shift,shift==12?22u:bgra?0u:16u};
    uint32_t word[3]{};
    for(int i=0;i<24;i++){
        const auto* p=selected.pixels+col(selected.width,i);
        for(unsigned k=0;k<3;k++){
            const unsigned bit=((p[0]>>offsets[k])&255)>175;
            for(int j=-1;j<=1;j++){
                const unsigned c=(p[j]>>offsets[k])&255;
                if(bit?c<=175:c>=60)return 0u;
            }
            word[k]=2*word[k]+bit;
        }
    }
    const unsigned low=unsigned(selected.code);
    if(word[1]!=(0xb20000u|(low<<8)|(255-low))||
       word[2]!=(word[0]^0x5D9C33u^(low*0x010101u)))return 0u;
    return (word[0]<<8)|low;
}
inline uint32_t readPose(const uint32_t* pixels,unsigned w,unsigned h,unsigned shift=8,bool bgra=false) noexcept {
    return readPose(selectFamilyRow(pixels,w,h,shift),bgra);
}
}
