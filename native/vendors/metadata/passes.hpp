#pragma once
#include "../probe/candidate.hpp"
#include <cstdio>

// CPU only. One instance per producer, under the same gate as DeviceTrace.
// The ticket identifies an observation, never a D3D object or a right to copy.
namespace rcvr::fg::metadata::passes {
using trace::Id;
using trace::Candidate;
using trace::Layout;
struct Frame {
    Id device{},chain{},generation{},source{};
    unsigned at{}; // t.frame BEFORE the matching present increments it
    bool same(Frame b)const noexcept{
        return device==b.device&&chain==b.chain&&generation==b.generation&&source==b.source&&at==b.at;
    }
};
struct Ticket {
    Frame frame{};
    Id list{},serial{}; // recording incarnation, resource generation
    unsigned index{},from{},to{};
    explicit operator bool()const noexcept{return index!=0;}
    bool same(const Ticket& b)const noexcept{
        return index&&index==b.index&&frame.same(b.frame)&&list==b.list&&serial==b.serial&&from==b.from&&to==b.to;
    }
};
struct Selection {
    Candidate scene{};
    Ticket z{},mv{},rgb{};
    Id queue{};
    bool reset{};
};
enum class Result {
    ok, inactive, stale, unsafe, overflow, unmatched, unsubmitted, replay, foreignQueue,
    wrongPass, missingDepth, missingMotion, missingColor, missingEye, notReady
};
inline bool geometry(const Candidate& a,const Candidate& b)noexcept{
    return a.layout==b.layout&&a.width==b.width&&a.height==b.height&&a.x==b.x&&
           a.atlasWidth==b.atlasWidth&&a.atlasHeight==b.atlasHeight;
}
inline bool sane(const Candidate& c)noexcept{
    return c&&c.motion!=c.depth&&c.motion!=c.color&&c.depth!=c.color&&
        (c.layout==Layout::sixTargets||c.layout==Layout::separateVelocity)&&
        c.width>=480&&c.height>=400&&c.atlasWidth<=16384&&c.atlasHeight<=8192&&
        c.x>=c.width&&c.x<=c.atlasWidth&&c.width<=c.atlasWidth-c.x&&c.height<=c.atlasHeight;
}
inline bool validSelection(const Selection& s)noexcept{
    const auto& f=s.z.frame;
    const bool ub=s.scene.layout==Layout::separateVelocity;
    return s.queue&&sane(s.scene)&&f.device&&f.chain&&f.generation&&f.source&&f.source!=UINT64_MAX&&
           f.at!=UINT32_MAX&&s.mv.frame.same(f)&&s.rgb.frame.same(f)&&
           s.z&&s.mv&&s.rgb&&s.z.list&&s.mv.list&&s.rgb.list&&
           s.z.index!=s.mv.index&&s.z.index!=s.rgb.index&&s.mv.index!=s.rgb.index&&
           s.z.serial==s.scene.depth&&s.z.from==0x10&&s.z.to==0x60&&
           s.mv.serial==s.scene.motion&&s.mv.from==4&&s.mv.to==(ub?8u:0x40u)&&
           s.rgb.serial==s.scene.color&&s.rgb.from==4&&s.rgb.to==(ub?0x40u:0xc0u);
}
class Filter {
    struct Row {Ticket ticket{};Id queue{};unsigned format{};bool safe{};};
    static constexpr unsigned limit=128;
    Row rows_[limit]{};
    unsigned order_[limit]{},count_{},submitted_{};
    Frame frame_{};
    Candidate hint_{},observed_{};
    Result state_=Result::inactive;
    bool live_{},reset_{true},lastOK_{};

    Result stop(Result code)noexcept{
        live_=false;
        lastOK_=code==Result::ok;
        return state_=code;
    }
    // Called after submission order and the actual GBuffer serials are known.
    // Do not filter by color serial while recording: UE rotates this target.
    Result select(const Candidate& scene,Id queue,Selection& out)noexcept{
        const bool ub=scene.layout==Layout::separateVelocity;
        Selection tmp{scene,{},{},{},queue,reset_};
        unsigned depths=0,colors=0,tail=0;
        bool base=false,hasMotion=false,hasColor=false;
        for(unsigned n=0;n<count_;++n){
            const auto& row=rows_[n];
            const auto id=row.ticket.serial;
            if(id!=scene.depth&&id!=scene.motion&&id!=scene.color)continue;
            if(!row.safe)return Result::unsafe;
            if(!row.queue)return Result::unsubmitted;
            if(row.queue!=queue)return Result::foreignQueue;
            hasMotion|=id==scene.motion;
            hasColor|=id==scene.color;
        }
        if(!hasMotion)return Result::missingMotion;
        if(!hasColor)return Result::missingColor;
        if(ub){
            // UB audit2, in EXECUTION order. The earlier capture callback
            // capped color at two entries in RECORDING order. It omitted a
            // second RT->UAV exit and the entire tail of the same target.
            // Keep the first sampled 0x40 on the paired list, and require
            // the entire signature before accepting that ticket.
            struct Release{char plane;unsigned to;};
            constexpr Release expected[]={
                {'z',0x60},{'z',0x60},{'z',0x60},
                {'c',8},{'v',8},{'c',8},{'c',0x40},{'c',0x40},
                {'c',0xc0},{'c',0xc0},{'c',0xc0},{'c',0xc0},{'c',0xc0}
            };
            constexpr auto length=sizeof(expected)/sizeof(*expected);
            unsigned pos=0;
            for(unsigned n=0;n<submitted_;++n){
                const auto& row=rows_[order_[n]];
                const auto& e=row.ticket;
                const char role=e.serial==scene.depth?'z':e.serial==scene.motion?'v':e.serial==scene.color?'c':0;
                if(!role)continue;
                if(pos>=length)return Result::wrongPass;
                if(pos<3&&role!='z')return Result::missingDepth;
                if(role!=expected[pos].plane||e.to!=expected[pos].to||
                   e.from!=(role=='z'?0x10u:4u))return Result::wrongPass;
                if(role=='z'?(row.format!=19&&row.format!=20):
                   role=='v'?(row.format!=9&&row.format!=11):row.format!=26)return Result::wrongPass;
                if(pos==2)tmp.z=e;
                if(pos==4)tmp.mv=e;
                if(pos==6)tmp.rgb=e;
                if(pos==7&&tmp.rgb.list!=e.list)return Result::wrongPass;
                ++pos;
            }
            if(pos!=length||!validSelection(tmp))return Result::wrongPass;
            out=tmp;
            return Result::ok;
        }
        for(unsigned n=0;n<submitted_;++n){
            const auto& row=rows_[order_[n]];
            const auto& e=row.ticket;
            if(e.serial==scene.depth){
                if(e.from!=0x10||(row.format!=19&&row.format!=20))return Result::wrongPass;
                // Known post-base depth updates are not an extra prepass.
                // A fourth BEFORE the base releases always invalidates z3.
                if(base){
                    if(++tail>1||e.to!=0xe0)return Result::wrongPass;
                    continue;
                }
                if(e.to!=0x60||++depths>3)return Result::wrongPass;
                if(depths==3)tmp.z=e;
            }else if(e.serial==scene.color){
                if(!tmp.z)return Result::missingDepth;
                if(e.from!=4||(row.format!=9&&row.format!=10))return Result::wrongPass;
                base=true;
                ++colors;
                if(colors!=1||e.to!=0xc0)return Result::wrongPass;
                tmp.rgb=e;
            }else if(e.serial==scene.motion){
                if(e.from!=4||(row.format!=9&&row.format!=11)||tmp.mv)return Result::wrongPass;
                if(!tmp.z)return Result::missingDepth;
                if(e.to!=0x40)return Result::wrongPass;
                base=true;
                tmp.mv=e;
            }
        }
        if(!tmp.z)return Result::missingDepth;
        if(!tmp.mv)return Result::missingMotion;
        if(!tmp.rgb)return Result::missingColor;
        out=tmp;
        return Result::ok;
    }
public:
    Result begin(Frame f,const Candidate& hint)noexcept{
        if(live_)return stop(Result::stale);
        if(!sane(hint))return stop(Result::unmatched);
        if(!f.device||!f.chain||!f.generation||!f.source||f.source==UINT64_MAX||f.at==UINT32_MAX||
           f.generation<frame_.generation)return stop(Result::stale);
        const bool same=f.generation==frame_.generation;
        if(same&&(f.device!=frame_.device||f.chain!=frame_.chain||
           f.at<=frame_.at||f.source<=frame_.source))return stop(Result::stale);
        reset_=!lastOK_||!same||f.source!=frame_.source+1||f.at!=frame_.at+1||
               !geometry(hint,hint_)||hint.depth!=hint_.depth;
        count_=submitted_=0;
        frame_=f;hint_=hint;observed_={};live_=true;lastOK_=false;
        return state_=Result::ok;
    }
    // Call on an incomplete barrier batch, global alias, lost observation,
    // unknown submit order or another condition with no trustworthy serial.
    void invalidate()noexcept{if(live_)state_=Result::unsafe;}
    // Feed ALL plane-0 releases from DEPTH_WRITE or RENDER_TARGET for this
    // atlas size, before shot's ordinal caps. Include unsafe releases with
    // safe=false. Use the actual resource format, not a guessed view format.
    [[nodiscard]] Ticket observe(Frame f,Id list,const trace::Surface& s,
                                 unsigned from,unsigned to,bool safe)noexcept{
        if(!live_||state_!=Result::ok)return {};
        if(!frame_.same(f)){state_=Result::stale;return {};}
        if((from!=4&&from!=0x10)||s.w!=hint_.atlasWidth||s.h!=hint_.atlasHeight)return {};
        if(!list||!s.generation||!s.key){invalidate();return {};}
        if(count_==limit){state_=Result::overflow;return {};}
        for(unsigned i=0;i<submitted_;++i)
            if(rows_[order_[i]].ticket.list==list){state_=Result::replay;return {};}
        Ticket t{f,list,s.generation,count_+1,from,to};
        rows_[count_++]={t,0,s.format,safe&&!s.inferred};
        return t;
    }
    // list must change on every reset, even when the object address does not.
    // Emit in actual DIRECT execution order, independent of recording threads.
    void submitted(Frame f,Id list,Id queue)noexcept{
        if(!live_||state_!=Result::ok)return;
        if(!frame_.same(f)){state_=Result::stale;return;}
        if(!list||!queue){invalidate();return;}
        for(unsigned i=0;i<count_;++i)if(rows_[i].ticket.list==list){
            if(rows_[i].queue){state_=Result::replay;return;}
            rows_[i].queue=queue;order_[submitted_++]=i;
        }
    }
    // At accepted Present, after ++t.frame and BEFORE db.boundary(). The
    // previous candidate was only a geometry hint. Require submitted explicit
    // hits on BOTH eyes of this frame and queue, including the rotating RGB.
    [[nodiscard]] Result finish(const trace::DeviceTrace& t,Selection& out)noexcept{
        out={};
        if(!live_)return Result::inactive;
        if(state_!=Result::ok)return stop(state_);
        if(!t.active||!t.key||!t.chain||t.deviceSerial!=frame_.device||
           t.chainSerial!=frame_.chain||t.frame!=frame_.at+1)return stop(Result::stale);
        const auto& db=t.db;
        if(db.stats.overflows||db.stats.foreign||db.stats.stale)return stop(Result::unmatched);
        Candidate scene{};Id queue=0;
        for(const auto& q:db.queues.items)if(q.key){
            auto cand=trace::detect(q.hits);
            if(cand.ambiguous||(cand&&queue))return stop(Result::unmatched);
            if(cand){queue=q.key;scene=cand;}
        }
        if(!queue||!sane(scene)||!geometry(scene,hint_)||scene.depth!=hint_.depth)return stop(Result::unmatched);
        observed_=scene;
        return stop(select(scene,queue,out));
    }
    // Print immediately after finish and before begin. Diagnostic contains
    // only plane role, resource format, states and the opaque recording epoch.
    void timeline(char* out,size_t size)const noexcept{
        if(!out||!size)return;
        const auto& c=observed_?observed_:hint_;
        const int n=std::snprintf(out,size,"RCVR_PASSES f=%u status=%u layout=%u events=%u/%u",
            frame_.at,unsigned(state_),unsigned(c.layout),submitted_,count_);
        if(n<0||size_t(n)>=size)return;
        size_t used=size_t(n);
        for(unsigned i=0;i<submitted_;++i){
            const auto& row=rows_[order_[i]];
            const auto& e=row.ticket;
            char kind=e.serial==c.depth?'z':e.serial==c.motion?'v':e.serial==c.color?'c':0;
            if(!kind)continue;
            const int wrote=std::snprintf(out+used,size-used," %c%u:%x>%x@%llu%s",kind,row.format,e.from,e.to,
                static_cast<unsigned long long>(e.list),row.safe?"":"!");
            if(wrote<0||size_t(wrote)>=size-used)return;
            used+=size_t(wrote);
        }
    }
};

// Fence completions and measured eye coverage come separately. No metadata
// alone can certify that a pass wrote valid content for both eyes. No state
// here sets hudless, verifiedMotion, the codec or the pose history.
struct Receipt {
    Ticket ticket{};
    Id queue{},generation{},source{};
    uint32_t poseSequence{},sceneFrame{};
    unsigned eyes{}; // mask measured on this private copy
    bool complete{},replayed{};
};
[[nodiscard]] inline Result confirm(const Selection& s,Frame current,uint32_t pose,uint32_t ueFrame,
                                    const Receipt& z,const Receipt& mv,const Receipt& rgb)noexcept{
    if(!pose||!validSelection(s))return Result::unmatched;
    const Ticket* expected[]={&s.z,&s.mv,&s.rgb};
    const Receipt* got[]={&z,&mv,&rgb};
    for(unsigned i=0;i<3;++i){
        const auto& r=*got[i];
        if(!r.ticket.same(*expected[i])||!r.ticket.frame.same(current)||
           r.generation!=current.generation||r.source!=current.source||
           r.sceneFrame!=ueFrame||r.poseSequence!=pose)return Result::stale;
        if(r.queue!=s.queue)return Result::foreignQueue;
        if(r.replayed)return Result::replay;
        if(!r.complete)return Result::notReady;
        if(r.eyes!=3)return Result::missingEye;
    }
    return Result::ok;
}
} // namespace rcvr::fg::metadata::passes
