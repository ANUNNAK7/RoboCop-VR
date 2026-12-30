#pragma once
#include "passes.hpp"
#include <cstdio>

namespace rcvr::fg::metadata::final_color {
// Read-only trace of the display-sized native target. A matching pair of
// viewports is useful evidence, not proof of tonemapping or UI exclusion.
using trace::Id;
using passes::Frame;
using passes::Selection;
enum class Kind : unsigned { transition, draw, copy };
enum class Eye : unsigned { other, left, right, full };
enum class Status : unsigned { candidate, noScene, stale, overflow, replay, incomplete, noPair,
                                ambiguous, unsafe, noBoundary, noAnchor };
enum class Edge : unsigned { none, draw, release, copy, present };
struct Prediction {
    Frame frame{};
    Id list{},resource{};
    unsigned format{},width{},height{},index{};
    Id priorQueue{}; // process-local token, never include it in the log
    explicit operator bool()const noexcept{return index!=0;}
};
struct Report {
    Frame frame{};
    Status status{Status::noScene};
    Id resource{},queue{},list{};
    unsigned format{},width{},height{},anchor{},left{},right{},edge{},pairs{};
    Edge edgeKind{};
    unsigned index{};
    bool preUI{},priorSubmitted{};
    bool matches(const Prediction& p)const noexcept{
        return p&&status==Status::candidate&&preUI&&edgeKind==Edge::draw&&p.frame.same(frame)&&
               p.list==list&&p.resource==resource&&p.format==format&&p.width==width&&p.height==height&&p.index==index&&
               (!p.priorQueue||p.priorQueue==queue);
    }
    // No hudless bit. A separately validated display copy and an independent
    // comparison of pre/post-HUD output are required by the host.
};
inline bool displayFormat(unsigned fmt)noexcept{return fmt==24||fmt==28;}
inline bool possible(unsigned fmt)noexcept{
    return displayFormat(fmt)||fmt==23||fmt==27||fmt==29||fmt==87||fmt==90||fmt==91;
}
struct Event {
    Kind kind{};
    Id list{},resource{},other{},queue{};
    unsigned format{},a{},b{},repeat{1};
    Eye eye{};
    bool safe{};
    Id priorQueue{};
};
class Monitor {
    static constexpr unsigned limit=512;
    struct Pair {
        Id resource{};
        unsigned format{},left{},right{},boundary{};
        Edge kind{};
        bool bad{};
    };
    Event entries_[limit]{};
    unsigned order_[limit]{};
    unsigned count_{},sent_{},width_{},height_{},renderW_{},renderH_{};
    Frame frame_{};
    bool active_{};
    Status error_{Status::candidate};
    void add(Frame f,Event e)noexcept{
        if(!active_||error_!=Status::candidate)return;
        if(!frame_.same(f)||!e.list||!e.resource){error_=Status::stale;return;}
        for(unsigned n=count_;n>0;--n){
            auto& prev=entries_[n-1];
            if(prev.list!=e.list)continue;
            if(prev.queue){error_=Status::replay;return;}
            if(e.kind==Kind::draw&&prev.kind==Kind::draw&&prev.resource==e.resource&&prev.eye==e.eye&&
               prev.safe==e.safe&&prev.format==e.format&&prev.a==e.a&&prev.b==e.b){
                if(prev.repeat<UINT32_MAX)++prev.repeat;
                return;
            }
            break;
        }
        if(count_==limit){error_=Status::overflow;return;}
        entries_[count_++]=e;
    }
    static bool anchor(const Event& e,const Selection& s)noexcept{
        return e.kind==Kind::transition&&e.list==s.rgb.list&&e.resource==s.rgb.serial&&
               e.a==s.rgb.from&&e.b==s.rgb.to&&e.queue==s.queue&&e.safe;
    }
    static bool explicitStereo(const trace::DeviceTrace& t,const Selection& s,const Pair& p,
                               unsigned width,unsigned height)noexcept{
        bool seen=false;
        for(const auto& q:t.db.queues.items)if(q.key==s.queue){
            for(unsigned i=0;i<q.hits.count;++i){
                const auto& h=q.hits.data[i];
                if(h.s.generation==p.resource&&h.mrt>1&&h.depth==s.scene.depth)return false;
                if(h.s.generation==p.resource&&h.s.format==p.format&&h.mask==3&&
                   !h.inferred()&&!h.depth&&h.slot==0&&h.mrt==1&&h.w==width/2&&h.rightX==h.w&&
                   h.h==height&&h.s.w==width&&h.s.h==height)seen=true;
            }
        }
        return seen;
    }
    static bool sceneTarget(const Selection& s,Id serial)noexcept{
        return serial==s.scene.color||serial==s.scene.motion||serial==s.scene.depth;
    }
    // The full-width UI list is recorded separately from the lens pair.
    // A provisional observation never asserts resource state at draw time.
    Prediction predict(Id list,Id resource,unsigned format)const noexcept{
        if(format!=24||!active_||error_!=Status::candidate)return {};
        bool entered=false,left=false,right=false;
        Id eyeList=0;
        for(unsigned i=0;i<count_;++i){
            const auto& e=entries_[i];
            if(e.resource!=resource){
                if(e.kind==Kind::copy&&e.other==resource)return {};
                continue;
            }
            if(!e.safe||e.format!=format)return {};
            if(e.kind==Kind::transition){
                if(e.a||e.b!=4||entered)return {};
                entered=true;continue;
            }
            if(e.kind!=Kind::draw||e.a!=3||e.b!=1||e.list==list)return {};
            if(!left&&e.eye==Eye::left&&e.repeat==1){left=true;eyeList=e.list;}
            else if(left&&!right&&e.eye==Eye::right&&e.repeat==2&&e.list==eyeList)right=true;
            else return {};
        }
        if(!right||count_>=limit)return {};
        Prediction result{frame_,list,resource,format,width_,height_,count_+1};
        // A later matching execution order does not prove that the earlier
        // lists had already been submitted during this callback.
        unsigned stage=0;
        Id prior=0;
        for(unsigned n=0;n<sent_;++n){
            const auto& e=entries_[order_[n]];
            if(e.resource!=resource)continue;
            if(prior&&prior!=e.queue)return result;
            if((stage==0&&e.kind!=Kind::transition)||(stage==1&&e.eye!=Eye::left)||
               (stage==2&&e.eye!=Eye::right))return result;
            prior=e.queue;++stage;
        }
        if(stage==3)result.priorQueue=prior;
        return result;
    }
    bool preUI(const Pair& p,Id queue)const noexcept{
        if(p.kind!=Edge::draw||p.format!=24||p.left>=p.right||p.right>=p.boundary)return false;
        unsigned stage=0;
        Id eyeList=0,uiList=0;
        bool compactStation=false;
        for(unsigned n=0;n<sent_;++n){
            const auto& e=entries_[order_[n]];
            if(e.resource!=p.resource){
                if(e.kind==Kind::copy&&e.other==p.resource)return false;
                continue;
            }
            // The outgoing spectator copy after the RT release is not a
            // producer of this target. It is never used as queue evidence.
            if(stage==6&&e.kind==Kind::copy&&e.a&&e.queue!=queue)continue;
            if(e.queue!=queue||e.format!=24||!e.safe)return false;
            if(stage==0){
                if(e.kind!=Kind::transition||e.a||e.b!=4)return false;
            }else if(stage==1||stage==2){
                if(e.kind!=Kind::draw||e.a!=3||e.b!=1||e.repeat!=stage||
                   e.eye!=(stage==1?Eye::left:Eye::right))return false;
                if(stage==1)eyeList=e.list;
                else if(eyeList!=e.list)return false;
            }else if(stage==3||stage==4){
                // The TV station alternates between its full overlay and
                // a single group of quads followed immediately by release.
                const bool station=stage==3&&renderW_==2824&&renderH_==1588&&
                    (e.repeat==55||e.repeat==29);
                if(e.kind!=Kind::draw||e.eye!=Eye::full||e.a!=(stage==3?6u:18u)||e.b!=1||
                   (e.repeat!=stage&&!station))return false;
                if(stage==3){
                    if(e.list==eyeList||n+1!=p.boundary)return false;
                    uiList=e.list;
                    if(station&&e.repeat==29){compactStation=true;stage=5;continue;}
                }else if(e.list!=uiList)return false;
            }else if(stage==5){
                if(!compactStation&&e.kind==Kind::draw&&e.eye==Eye::full&&e.b==1&&e.list==uiList)continue;
                // UB releases the back buffer on a separate command list.
                // It must still be a plain 4->0 on the same submitting queue.
                if(e.kind!=Kind::transition||e.a!=4||e.b!=0)return false;
            }else return false;
            ++stage;
        }
        return stage==6;
    }
public:
    void begin(Frame f,const passes::Candidate& hint,unsigned width,unsigned height)noexcept{
        frame_=f;width_=width;height_=height;renderW_=hint.atlasWidth;renderH_=hint.atlasHeight;
        active_=true;count_=sent_=0;
        error_=passes::sane(hint)&&width>=960&&width<=16384&&!(width&1)&&height>=400&&height<=8192?
            Status::candidate:Status::stale;
    }
    void invalidate()noexcept{if(active_)error_=Status::unsafe;}
    bool display(const trace::Surface& s)const noexcept{
        return s.generation&&possible(s.format)&&s.w==width_&&s.h==height_;
    }
    bool interested(const trace::Surface& s,unsigned before,unsigned after)const noexcept{
        if(before==4&&s.w==renderW_&&s.h==renderH_&&(s.format==9||s.format==10||s.format==26))
            return after==0x40||after==0xc0||after==8;
        return display(s)&&(before==4||after==4||before==8||after==8||before==0||after==0||
            ((before|after)&0xc00)!=0);
    }
    void transition(Frame f,Id list,const trace::Surface& s,unsigned before,unsigned after,bool safe)noexcept{
        if(interested(s,before,after))
            add(f,{Kind::transition,list,s.generation,0,0,s.format,before,after,1,Eye::other,safe});
    }
    Prediction draw(Frame f,Id list,const trace::Surface& s,unsigned x,unsigned w,unsigned h,
              unsigned vertices,unsigned instances,bool explicitSolo)noexcept{
        if(!display(s)||!vertices||!instances)return {};
        const auto eye=h!=height_?Eye::other:!x&&w==width_?Eye::full:w!=width_/2?Eye::other:
                       !x?Eye::left:x==w?Eye::right:Eye::other;
        const auto candidate=eye==Eye::full&&vertices==6&&instances==1&&explicitSolo&&!s.inferred?
            predict(list,s.generation,s.format):Prediction{};
        add(f,{Kind::draw,list,s.generation,0,0,s.format,vertices,instances,1,eye,explicitSolo&&!s.inferred,candidate.priorQueue});
        return error_==Status::candidate?candidate:Prediction{};
    }
    void copy(Frame f,Id list,const trace::Surface* src,const trace::Surface* dst,bool whole)noexcept{
        if((!src||!display(*src))&&(!dst||!display(*dst)))return;
        const bool source=src&&display(*src);
        auto& surface=source?*src:*dst;
        add(f,{Kind::copy,list,surface.generation,source?(dst?dst->generation:0):(src?src->generation:0),
               0,surface.format,source?1u:0u,0,1,Eye::other,whole});
    }
    void submitted(Frame f,Id list,Id queue)noexcept{
        if(!active_||error_!=Status::candidate)return;
        if(!frame_.same(f)||!queue||!list){error_=Status::stale;return;}
        for(unsigned i=0;i<count_;++i)if(entries_[i].list==list){
            if(entries_[i].queue){error_=Status::replay;return;}
            entries_[i].queue=queue;
            order_[sent_++]=i;
        }
    }
    Report finish(const trace::DeviceTrace& t,const Selection& scene)noexcept{
        Report r{};r.frame=frame_;r.width=width_;r.height=height_;
        auto stop=[&](Status status){active_=false;r.status=status;return r;};
        if(!active_||!passes::validSelection(scene))return stop(Status::noScene);
        r.queue=scene.queue;
        if(error_!=Status::candidate)return stop(error_);
        if(!t.active||!t.key||!t.chain||t.deviceSerial!=frame_.device||t.chainSerial!=frame_.chain||
           t.frame!=frame_.at+1||!frame_.same(scene.rgb.frame)||t.db.stats.stale||t.db.stats.foreign||
           scene.scene.atlasWidth!=renderW_||scene.scene.atlasHeight!=renderH_)return stop(Status::stale);
        if(t.db.stats.overflows)return stop(Status::overflow);
        if(sent_!=count_)return stop(Status::incomplete);
        Pair targets[32]{};
        unsigned targetCount=0;
        for(unsigned n=0;n<sent_;++n){
            const auto& e=entries_[order_[n]];
            if(!r.anchor){
                if(anchor(e,scene))r.anchor=n+1;
                continue;
            }
            if(e.queue!=scene.queue||sceneTarget(scene,e.resource)||!displayFormat(e.format))continue;
            bool eye=e.eye==Eye::left||e.eye==Eye::right;
            unsigned k=0;
            for(;k<targetCount;++k)if(targets[k].resource==e.resource)break;
            if(k==targetCount){
                if(e.kind!=Kind::draw||!eye||!e.safe)continue;
                if(k==32)return stop(Status::overflow);
                targets[k].resource=e.resource;targets[k].format=e.format;++targetCount;
            }
            auto& p=targets[k];
            if(p.boundary)continue;
            const bool pair=p.left&&p.right;
            if(e.kind==Kind::draw){
                if(pair){
                    p.boundary=n+1;p.kind=Edge::draw;
                }else if(!eye||!e.safe||e.format!=p.format){
                    p.bad=true;
                }else{
                    auto& pos=e.eye==Eye::left?p.left:p.right;
                    if(pos||e.repeat!=1)p.bad=true;
                    pos=n+1;
                }
            }else if(e.kind==Kind::transition&&pair&&e.a==4){
                p.boundary=n+1;p.kind=e.b?Edge::release:Edge::present;
            }else if(e.kind==Kind::copy&&pair&&e.a){
                p.boundary=n+1;p.kind=Edge::copy;
            }
        }
        if(!r.anchor)return stop(Status::noAnchor);
        bool unsafe=false;
        for(unsigned k=0;k<targetCount;++k){
            const auto& p=targets[k];
            if(!p.left||!p.right||!explicitStereo(t,scene,p,width_,height_))continue;
            ++r.pairs;
            if(r.pairs>1)return stop(Status::ambiguous);
            r.resource=p.resource;r.format=p.format;r.left=p.left;r.right=p.right;r.edge=p.boundary;r.edgeKind=p.kind;
            if(r.edge){
                r.list=entries_[order_[r.edge-1]].list;
                r.index=order_[r.edge-1]+1;
                r.priorSubmitted=entries_[r.index-1].priorQueue==r.queue;
            }
            if(preUI(p,r.queue)){r.preUI=true;continue;}
            unsafe=p.bad;
            for(unsigned i=0;i<sent_;++i){
                const auto& e=entries_[order_[i]];
                if(e.resource!=p.resource&&!(e.kind==Kind::copy&&e.other==p.resource))continue;
                if(e.queue!=scene.queue||(!e.safe&&e.kind==Kind::transition))unsafe=true;
            }
        }
        if(!r.pairs)return stop(Status::noPair);
        if(unsafe)return stop(Status::unsafe);
        if(!r.edge||r.edgeKind==Edge::present)return stop(Status::noBoundary);
        return stop(Status::candidate);
    }
    template<class Emit>void report(const Report& r,Emit emit)const{
        char line[768]{};
        auto u=[](Id v){return static_cast<unsigned long long>(v);};
        std::snprintf(line,sizeof(line),"RCVR_COLOR f=%u status=%u dev=%llu chain=%llu gen=%llu src=%llu display=%ux%u "
            "events=%u/%u anchor=%u pairs=%u resource=%llu fmt=%u L=%u R=%u edge=%u kind=%u epoch=%llu preUI=%u ticket=%u prior=%u hudless=0",
            r.frame.at,unsigned(r.status),u(r.frame.device),u(r.frame.chain),u(r.frame.generation),u(r.frame.source),
            r.width,r.height,sent_,count_,r.anchor,r.pairs,u(r.resource),r.format,r.left,r.right,r.edge,unsigned(r.edgeKind),u(r.list),
            unsigned(r.preUI),r.index,unsigned(r.priorSubmitted));
        emit(line);
        unsigned used=0;
        for(unsigned i=0;i<sent_;++i){
            const auto& e=entries_[order_[i]];
            if(!used)used=unsigned(std::snprintf(line,sizeof(line),"RCVR_COLOR_EVENTS f=%u start=%u",r.frame.at,i+1));
            const auto at=sizeof(line)-used;
            const char queue=e.queue==r.queue?'+':'-';
            const char* risk=e.safe?"":"!";
            int n=0;
            if(e.kind==Kind::transition)n=std::snprintf(line+used,at," %c%llu:T%llu/%u:%x>%x%s",
                queue,u(e.list),u(e.resource),e.format,e.a,e.b,risk);
            else if(e.kind==Kind::draw)n=std::snprintf(line+used,at," %c%llu:%c%llu/%u:%ux%u*%u%s",
                queue,u(e.list),"?LRF"[unsigned(e.eye)],u(e.resource),e.format,e.a,e.b,e.repeat,risk);
            else n=std::snprintf(line+used,at," %c%llu:C%llu%s%llu%s",queue,u(e.list),u(e.resource),e.a?">":"<",u(e.other),risk);
            if(n<=0||size_t(n)>=at)return;
            used+=unsigned(n);
            if(used+128>sizeof(line)||i+1==sent_){emit(line);used=0;}
        }
    }
};
} // namespace rcvr::fg::metadata::final_color
