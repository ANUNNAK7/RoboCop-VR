#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include "final_color.hpp"
#include <cstdlib>
#include <string>
#include <vector>
#include <memory>
#include <algorithm>
#include <fstream>
#include <sstream>

namespace {
namespace pp=rcvr::fg::metadata::passes;
namespace fc=rcvr::fg::metadata::final_color;
namespace tr=rcvr::trace;
using tr::Id;
#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
constexpr Id testQueue=4321;
constexpr pp::Frame f{1,2,3,4,36};
constexpr tr::Surface display{400,74,4224,2376,24};
constexpr tr::Surface other{401,75,4224,2376,28};
pp::Selection scene(bool ub){
    pp::Selection s{};
    s.scene=ub?pp::Candidate{236,225,237,2112,2112,2376,4224,2376,pp::Layout::separateVelocity}:
        pp::Candidate{182,191,187,1412,1409,1585,2824,1588,pp::Layout::sixTargets};
    s.z={f,1,s.scene.depth,3,16,96};
    s.mv={f,2,s.scene.motion,4,4,ub?8u:64u};
    s.rgb={f,3,s.scene.color,5,4,ub?64u:192u};
    s.queue=testQueue;
    return s;
}
void setup(tr::DeviceTrace& t){
    t.deviceSerial=f.device;t.chainSerial=f.chain;t.frame=f.at+1;t.active=true;t.key=111;t.chain=222;
}
void hit(tr::DeviceTrace& t,tr::Surface s,unsigned mask,unsigned n=1,Id depth=0){
    auto* row=t.db.queues.slot(testQueue,true);
    CHECK(row);row->key=testQueue;
    CHECK(row->hits.record({s,depth,2112,2376,0,n,mask,0,2112}));
}
struct Fixture {
    std::unique_ptr<tr::DeviceTrace> t=std::make_unique<tr::DeviceTrace>();
    fc::Monitor m{};
    pp::Selection s;
    tr::Surface raw;
    Fixture(bool ub=false):s(scene(ub)),raw{500,s.scene.color,s.scene.atlasWidth,s.scene.atlasHeight,ub?26u:10u}{
        setup(*t);
        m.begin(f,s.scene,4224,2376);
    }
    void anchor(){m.transition(f,3,raw,4,s.rgb.to,true);}
    void stereo(tr::Surface target=display,unsigned mask=3,bool solo=true){
        hit(*t,target,mask);
        for(unsigned eye=0;eye<2;++eye){
            m.draw(f,5,target,eye*2112,2112,2376,3,1,solo);
        }
    }
    void edge(tr::Surface target=display,unsigned to=0x40,bool safe=true){
        m.transition(f,5,target,4,to,safe);
    }
    fc::Report finish(){
        m.submitted(f,3,testQueue);m.submitted(f,5,testQueue);
        return m.finish(*t,s);
    }
};
void cases(bool ub){
    auto exercise=[&](fc::Status status,auto change){
        Fixture c(ub);
        change(c);
        const auto report=c.finish();
        CHECK(report.status==status);
        CHECK(c.m.finish(*c.t,c.s).status==fc::Status::noScene);
        return report;
    };
    auto ok=exercise(fc::Status::candidate,[](Fixture& c){
        c.stereo();c.edge();c.anchor(); // submission order supersedes recording order
    });
    CHECK(ok.resource==display.generation&&ok.format==24&&ok.anchor==1&&ok.left==2&&ok.right==3&&
          ok.edge==4&&ok.edgeKind==fc::Edge::release&&ok.frame.same(f));
    auto overlay=exercise(fc::Status::candidate,[](Fixture& c){
        c.anchor();c.stereo();
        c.m.draw(f,5,display,0,4224,2376,96,1,true);c.edge(display,0);
    });
    CHECK(overlay.edgeKind==fc::Edge::draw&&overlay.edge==4);
    auto copy=exercise(fc::Status::candidate,[](Fixture& c){
        c.anchor();c.stereo();c.m.copy(f,5,&display,&other,true);
    });
    CHECK(copy.edgeKind==fc::Edge::copy);
    exercise(fc::Status::noPair,[](Fixture& c){c.anchor();c.stereo(display,1);c.edge();});
    exercise(fc::Status::noPair,[](Fixture& c){c.anchor();c.stereo(display,3,false);c.edge();});
    exercise(fc::Status::noPair,[](Fixture& c){c.anchor();auto rt=display;rt.inferred=true;c.stereo(rt);c.edge(rt);});
    exercise(fc::Status::noPair,[](Fixture& c){c.anchor();c.stereo();c.edge();hit(*c.t,display,3,5,c.s.scene.depth);});
    exercise(fc::Status::noPair,[](Fixture& c){c.anchor();auto rt=display;rt.generation=c.s.scene.color;c.stereo(rt);c.edge(rt);});
    exercise(fc::Status::noPair,[](Fixture& c){c.anchor();auto rt=display;rt.w=2824;rt.h=1588;c.stereo(rt);c.edge(rt);});
    exercise(fc::Status::noBoundary,[](Fixture& c){c.anchor();c.stereo();c.edge(display,0);});
    exercise(fc::Status::noBoundary,[](Fixture& c){c.anchor();c.stereo();});
    exercise(fc::Status::unsafe,[](Fixture& c){c.anchor();c.stereo();c.edge(display,0x40,false);});
    exercise(fc::Status::noAnchor,[](Fixture& c){c.stereo();c.edge();});
    exercise(fc::Status::ambiguous,[](Fixture& c){c.anchor();c.stereo();c.edge();c.stereo(other);c.edge(other);});
    exercise(fc::Status::stale,[](Fixture& c){c.anchor();c.stereo();c.edge();++c.t->frame;});
    exercise(fc::Status::stale,[](Fixture& c){c.anchor();c.stereo();c.edge();++c.t->chainSerial;});
    exercise(fc::Status::stale,[](Fixture& c){c.anchor();c.stereo();c.edge();auto wrong=f;--wrong.source;c.m.submitted(wrong,3,testQueue);});
    exercise(fc::Status::incomplete,[](Fixture& c){c.anchor();c.stereo();c.m.transition(f,9,display,4,0xc0,true);});
    exercise(fc::Status::replay,[](Fixture& c){c.anchor();c.stereo();c.edge();c.m.submitted(f,3,testQueue);});
    exercise(fc::Status::unsafe,[](Fixture& c){
        c.anchor();c.stereo();c.edge();c.m.transition(f,8,display,4,0,true);c.m.submitted(f,8,testQueue+1);
    });
    exercise(fc::Status::overflow,[](Fixture& c){for(unsigned n=0;n<513;++n)c.edge();});
    exercise(fc::Status::noPair,[](Fixture& c){
        c.stereo();c.edge();c.anchor();c.m.submitted(f,5,testQueue);c.m.submitted(f,3,testQueue);
        // Check the earlier pair before a fresh attempt.
        CHECK(c.m.finish(*c.t,c.s).status==fc::Status::noPair);
        c.m.begin(f,c.s.scene,4224,2376);c.anchor();
    });
}
void overlayPattern(){
    for(unsigned change=0;change<=16;++change){
        Fixture c(change==12||change==16);
        auto& m=c.m;
        hit(*c.t,display,3);c.anchor();
        m.draw(f,5,display,0,2112,2376,3,1,true);
        m.draw(f,5,display,2112,2112,2376,3,1,true);
        if(change!=1)m.draw(f,5,display,2112,2112,2376,3,1,true);
        m.transition(f,6,display,0,4,change!=2);
        if(change==10){
            m.submitted(f,3,testQueue);m.submitted(f,6,testQueue);m.submitted(f,5,testQueue);
        }
        Id list=change==3?5:7;
        auto p=m.draw(f,list,display,0,4224,2376,6,1,true);
        CHECK(bool(p)==(!change||change>=4));
        CHECK(p.priorQueue==(change==10?testQueue:0));
        if(change==4)m.transition(f,8,display,4,8,true);
        const unsigned extra=change>=14?28:change==13?53:change>=11?54:2;
        for(unsigned n=0;n<extra;++n)CHECK(!m.draw(f,list,display,0,4224,2376,6,1,true));
        if(change!=14&&change!=16)
            for(unsigned n=0;n<(change==5?3u:4u);++n)CHECK(!m.draw(f,list,display,0,4224,2376,18,1,true));
        if(change!=6)m.transition(f,list,display,4,0,true);
        if(change==7)m.copy(f,8,&other,&display,true);
        else m.copy(f,8,&display,nullptr,true);
        if(change!=10){
            m.submitted(f,3,testQueue);m.submitted(f,6,testQueue);m.submitted(f,5,testQueue);
        }
        if(change==8)m.submitted(f,8,testQueue+1);
        m.submitted(f,7,testQueue);
        if(change!=8)m.submitted(f,8,testQueue+1);
        auto r=m.finish(*c.t,c.s);
        if(change==9)++p.index;
        CHECK(r.matches(p)==(change==0||change==10||change==11||change==14));
        CHECK(r.priorSubmitted==(change==10));
    }
}
// Repeat diagnostic logs with the observed command-list epochs. Registry
// hits are reconstructed from the draw trace. They are not engine receipts.
struct LogFrame {
    pp::Frame scope{};
    unsigned anchor{},count{},w{},h{};
    std::vector<fc::Event> events;
    void parse(const std::string& line){
        std::istringstream input(line);
        std::string token;
        for(unsigned i=0;i<3;++i)CHECK(input>>token);
        while(input>>token){
            fc::Event e{};
            unsigned long long epoch=0,res=0,otherId=0;
            char sign{},op{};
            CHECK(std::sscanf(token.c_str(),"%c%llu:%c%llu",&sign,&epoch,&op,&res)==4);
            e.list=epoch;e.resource=res;e.queue=sign=='+'?testQueue:testQueue+1;
            e.safe=token.back()!='!';
            if(op=='C'){
                e.kind=fc::Kind::copy;
                auto off=token.find_first_of("<>");
                CHECK(off!=std::string::npos&&std::sscanf(token.c_str()+off+1,"%llu",&otherId)==1);
                e.other=otherId;e.a=token[off]=='>';e.format=24;
            }else{
                auto off=token.find('/');
                CHECK(off!=std::string::npos);
                if(op=='T'){
                    e.kind=fc::Kind::transition;
                    CHECK(std::sscanf(token.c_str()+off,"/%u:%x>%x",&e.format,&e.a,&e.b)==3);
                }else{
                    e.kind=fc::Kind::draw;
                    e.eye=op=='L'?fc::Eye::left:op=='R'?fc::Eye::right:op=='F'?fc::Eye::full:fc::Eye::other;
                    CHECK(std::sscanf(token.c_str()+off,"/%u:%ux%u*%u",&e.format,&e.a,&e.b,&e.repeat)==4);
                }
            }
            events.push_back(e);
        }
    }
    void repeat(){
        CHECK(count==events.size()&&anchor&&anchor<=count);
        const auto& base=events[anchor-1];
        Fixture c(base.format==26);
        setup(*c.t);c.t->deviceSerial=scope.device;c.t->chainSerial=scope.chain;c.t->frame=scope.at+1;
        auto& s=c.s;s.z.frame=s.mv.frame=s.rgb.frame=scope;
        s.scene.color=s.rgb.serial=base.resource;s.rgb.list=base.list;
        if(s.scene.motion==base.resource)s.scene.motion=s.mv.serial=8003;
        if(s.scene.depth==base.resource)s.scene.depth=s.z.serial=8004;
        auto& m=c.m;
        m.begin(scope,s.scene,w,h);
        auto recorded=events;
        std::stable_sort(recorded.begin(),recorded.end(),[](auto& a,auto& b){return a.list<b.list;});
        fc::Prediction p{};
        for(auto& e:recorded){
            tr::Surface rt{e.resource+100,e.resource,w,h,e.format};
            if(e.format==10||e.format==26||e.format==9){rt.w=s.scene.atlasWidth;rt.h=s.scene.atlasHeight;}
            if(e.kind==fc::Kind::transition)m.transition(scope,e.list,rt,e.a,e.b,e.safe);
            if(e.kind==fc::Kind::draw){
                auto eye=e.eye;
                unsigned x=eye==fc::Eye::right?w/2:0;
                unsigned width=eye==fc::Eye::other?0:eye==fc::Eye::full?w:w/2;
                if(e.safe&&(eye==fc::Eye::left||eye==fc::Eye::right))hit(*c.t,rt,unsigned(eye));
                for(unsigned n=0;n<e.repeat;++n){
                    auto pick=m.draw(scope,e.list,rt,x,width,h,e.a,e.b,e.safe);
                    if(pick){CHECK(!p);p=pick;}
                }
            }
            if(e.kind==fc::Kind::copy){
                tr::Surface peer{e.other+100,e.other,w,h,e.format};
                m.copy(scope,e.list,e.a?&rt:&peer,e.a?&peer:&rt,e.safe);
            }
        }
        Id last=0;
        for(auto& e:events)if(e.list!=last){last=e.list;m.submitted(scope,last,e.queue);}
        auto report=m.finish(*c.t,s);
        if(!report.matches(p))m.report(report,[](const char* l){std::puts(l);});
        CHECK(report.matches(p));
    }
};
void audit(const char* log){
    std::ifstream in(log);CHECK(in);
    std::string line;
    LogFrame trace{};
    unsigned tested=0;
    while(std::getline(in,line)){
        auto start=line.find("RCVR_COLOR f=");
        if(start!=std::string::npos){
            if(trace.count){trace.repeat();++tested;}
            trace={};
            unsigned status,submitted;
            unsigned long long device,chain,generation,source;
            CHECK(std::sscanf(line.c_str()+start,"RCVR_COLOR f=%u status=%u dev=%llu chain=%llu gen=%llu src=%llu display=%ux%u events=%u/%u anchor=%u",
                &trace.scope.at,&status,&device,&chain,&generation,&source,&trace.w,&trace.h,&submitted,&trace.count,&trace.anchor)==11);
            trace.scope.device=device;trace.scope.chain=chain;trace.scope.generation=generation;trace.scope.source=source;
            CHECK(submitted==trace.count&&trace.count);
        }
        start=line.find("RCVR_COLOR_EVENTS f=");
        if(start!=std::string::npos)trace.parse(line.substr(start));
    }
    CHECK(trace.count);trace.repeat();
    std::printf("PASS first UI draw matched on %u ordered timelines in %s (reconstructed viewport hits)\n",tested+1,log);
}
// CPU mock of the live hook with registry IDs. No D3D interfaces are created.
namespace shot {
using namespace rcvr::trace;
struct Recording {Id key{},epoch{};};
Map<Recording,1024> lists{};
Id serial{},dev=111,chain=222;
bool armed=true;
Devices<1> devices{};
auto frame=f;
pp::Candidate hint{};
Id id(const void* p){return reinterpret_cast<uintptr_t>(p);}
namespace log {
enum class level{info};
std::vector<std::string> lines;
void message(level,const char* text){lines.emplace_back(text);}
}
#include "../probe/final_color.inl"
void exercise(){
    auto* t=devices.add(dev);
    CHECK(t);setup(*t);t->frame=frame.at;
    auto s=scene(false);
    hint=s.scene;
    auto& db=t->db;
    db.serial=hint.color-1;
    db.surface(100,2824,1588,10);
    db.surface(200,4224,2376,24);
    db.view(300,200,24,false);
    auto release=[&](Id list,Id res,unsigned to){
        D3D12_RESOURCE_BARRIER b{};
        b.Transition={reinterpret_cast<ID3D12Resource*>(uintptr_t(res)),0,D3D12_RESOURCE_STATE_RENDER_TARGET,
                      static_cast<D3D12_RESOURCE_STATES>(to)};
        color::barriers(db,list,1,&b);
    };
    color::begin();
    serial=2;
    release(9,100,0xc0);
    color::submitted(9,testQueue);
    Id view=300;
    db.bind(11,1,&view,0);
    for(unsigned i=0;i<2;++i){
        db.viewport(11,float(i*2112),0,2112,2376);
        color::draw(db,11,3,1);db.draw(11);
    }
    color::copy(db,11,200,0,true);
    release(11,200,0);
    color::submitted(11,testQueue);db.submit(testQueue,11);
    ++t->frame;
    color::finish(*t,s);
    CHECK(log::lines.size()==2);
    CHECK(log::lines[0].find("status=0")!=std::string::npos&&log::lines[0].find("hudless=0")!=std::string::npos);
    CHECK(log::lines[1].find("L188/24")!=std::string::npos&&log::lines[1].find("R188/24")!=std::string::npos);
    for(auto& line:log::lines)std::puts(line.c_str());
}
}
}
int main(int argc,char** argv){
    cases(false);cases(true);overlayPattern();shot::exercise();
    for(int i=1;i<argc;++i)audit(argv[i]);
    std::puts("PASS CPU only, RC and UB, queue ordering, frame identity, early MRT exclusion, stereo draws, boundary and ambiguity");
}
