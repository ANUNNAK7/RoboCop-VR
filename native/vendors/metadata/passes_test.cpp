#include "passes.hpp"
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include <cstring>

#define REQUIRE(x) do{if(!(x)){std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);std::exit(1);}}while(false)
namespace {
using namespace rcvr::fg::metadata::passes;
namespace tr=rcvr::trace;
constexpr Id q=42;
constexpr Frame frame{1,3,7,300,36};

// The logs contain neither queue handles nor poses. Exercise those parts
// separately with a synthetic registry, never manufacture a runtime packet.
struct Case {
    bool ub;
    std::unique_ptr<tr::DeviceTrace> t=std::make_unique<tr::DeviceTrace>();
    Candidate scene;
    Filter filter{};
    Selection selected{};
    Frame f=frame;
    explicit Case(bool u):ub(u),scene(u?
        Candidate{236,225,237,2112,2112,2376,4224,2376,Layout::separateVelocity}:
        Candidate{182,191,187,1412,1409,1585,2824,1588,Layout::sixTargets}){
        t->key=1;t->active=true;t->chain=2;
        t->deviceSerial=f.device;t->chainSerial=f.chain;
    }
    void start(){
        auto hint=scene;
        hint.color+=100; // previous color is never the authority
        REQUIRE(filter.begin(f,hint)==Result::ok);
        t->frame=f.at+1;
    }
    tr::Surface surf(Id id,unsigned format)const{
        return {id+10000,id,scene.atlasWidth,scene.atlasHeight,format};
    }
    void bind(unsigned mask=3,Id queue=q){
        auto* row=t->db.queues.slot(queue,true);
        REQUIRE(row);
        row->key=queue;
        auto add=[&](Id serial,unsigned format,unsigned slot,unsigned mrt){
            tr::Hit h{surf(serial,format),scene.depth,scene.width,scene.height,slot,mrt,mask,0,scene.x};
            REQUIRE(row->hits.record(h));
        };
        add(scene.depth,20,8,ub?5:6);
        add(scene.color,ub?26:10,0,ub?5:6);
        add(scene.motion,11,ub?1:4,ub?2:6);
        if(ub)add(scene.motion,11,0,1);
    }
    Ticket emit(Id list,Id id,unsigned to,bool safe=true){
        bool z=id==scene.depth;
        return filter.observe(f,list,surf(id,z?19:id==scene.motion?11:ub?26:10),z?0x10:4,to,safe);
    }
    void releases(unsigned depths=3,bool motion=true,bool rgb=true,bool safe=true){
        // UB recorded color prior to motion but submitted the latter first.
        if(rgb){
            if(ub){
                REQUIRE(emit(2,scene.color,8));
                REQUIRE(emit(4,scene.color,8));
                REQUIRE(emit(4,scene.color,0x40));
                REQUIRE(emit(4,scene.color,0x40));
                for(int n=0;n<5;++n)REQUIRE(emit(4,scene.color,0xc0));
            }else REQUIRE(emit(4,scene.color,0xc0));
        }
        for(unsigned n=0;n<depths;++n)REQUIRE(emit(1,scene.depth,0x60,safe));
        if(motion)REQUIRE(emit(3,scene.motion,ub?8:0x40));
    }
    void submit(Id queue=q){
        for(unsigned i=1;i<=4;++i)filter.submitted(f,i,i==3?queue:q);
    }
    Result finish(){return filter.finish(*t,selected);}
    Receipt copy(Ticket ticket)const{return {ticket,q,f.generation,f.source,310,45,3,true,false};}
};

void success(bool ub){
    Case c(ub);
    for(unsigned n=0;n<3;++n){
        c.start();c.bind();
        c.releases();
        // A non-scene target with the same shape/format may share a list.
        REQUIRE(c.filter.observe(c.f,3,c.surf(9001,11),4,0x40,true));
        if(!ub)REQUIRE(c.emit(4,c.scene.depth,0xe0));
        c.submit();
        REQUIRE(c.finish()==Result::ok);
        char line[512]{},shortLine[6]{};
        c.filter.timeline(line,sizeof(line));c.filter.timeline(shortLine,sizeof(shortLine));
        REQUIRE(shortLine[5]==0&&std::strstr(line,"RCVR_PASSES f=")&&std::strstr(line,"status=0"));
        REQUIRE(std::strstr(line,"z19:10>60@1 z19:10>60@1 z19:10>60@1"));
        REQUIRE(std::strstr(line,ub?"c26:4>8@2 v11:4>8@3 c26:4>8@4 c26:4>40@4 c26:4>40@4":"v11:4>40@3 c10:4>c0@4"));
        auto& p=c.selected;
        REQUIRE(p.reset==(n!=1)&&p.rgb.list==4&&p.mv.list==3&&p.z.list==1);
        if(ub)REQUIRE(p.rgb.index==3);
        auto z=c.copy(p.z),v=c.copy(p.mv),r=c.copy(p.rgb);
        auto check=[&](Receipt m){return confirm(p,c.f,310,45,z,m,r);};
        REQUIRE(check(v)==Result::ok);
        auto m=v;m.eyes=1;REQUIRE(check(m)==Result::missingEye);
        m=v;m.complete=false;REQUIRE(check(m)==Result::notReady);
        m=v;m.replayed=true;REQUIRE(check(m)==Result::replay);
        m=v;m.poseSequence+=256;REQUIRE(check(m)==Result::stale);
        m=v;--m.source;REQUIRE(check(m)==Result::stale);
        m=v;--m.generation;REQUIRE(check(m)==Result::stale);
        m=v;++m.sceneFrame;REQUIRE(check(m)==Result::stale);
        m=v;--m.ticket.frame.at;REQUIRE(check(m)==Result::stale);
        m=v;--m.ticket.index;REQUIRE(check(m)==Result::stale);
        m=v;--m.queue;REQUIRE(check(m)==Result::foreignQueue);
        --z.ticket.index;REQUIRE(check(v)==Result::stale);
        REQUIRE(c.finish()==Result::inactive&&!c.selected.z);
        c.t->db.boundary();++c.scene.color;
        c.f.source+=(n==1?2:1);++c.f.at;
    }
    --c.f.at;
    REQUIRE(c.filter.begin(c.f,c.scene)==Result::stale);
}
// RCVR_PASSES contains all the ordered releases for the selected three
// surfaces, including those omitted by the original readout sampling caps.
// The state signatures and list order are real. Handles and IDs are local.
void audit(const char* log){
    std::ifstream in(log);
    REQUIRE(in);
    unsigned tested=0;
    std::string line;
    while(std::getline(in,line)){
        auto pos=line.find("RCVR_PASSES ");
        if(pos==std::string::npos)continue;
        unsigned at=0,status=0,layout=0,submitted=0,count=0;
        REQUIRE(std::sscanf(line.c_str()+pos,"RCVR_PASSES f=%u status=%u layout=%u events=%u/%u",
            &at,&status,&layout,&submitted,&count)==5);
        REQUIRE((layout==1||layout==2)&&submitted==count&&(status==0||status==9));
        Case c(layout==2);
        c.f.at=at;c.start();c.bind();
        std::istringstream parts(line.substr(pos));
        std::string token;
        Id list=0;
        for(unsigned n=0;n<5;++n)REQUIRE(parts>>token);
        while(parts>>token){
            char kind=0,extra=0;
            unsigned fmt=0,from=0,to=0;
            unsigned long long epoch=0;
            REQUIRE(std::sscanf(token.c_str(),"%c%u:%x>%x@%llu%c",&kind,&fmt,&from,&to,&epoch,&extra)==5);
            REQUIRE(epoch&&(kind=='z'||kind=='v'||kind=='c'));
            if(list&&list!=epoch)c.filter.submitted(c.f,list,q);
            list=epoch;
            const auto serial=kind=='z'?c.scene.depth:kind=='v'?c.scene.motion:c.scene.color;
            REQUIRE(c.filter.observe(c.f,list,c.surf(serial,fmt),from,to,true));
        }
        REQUIRE(list);
        c.filter.submitted(c.f,list,q);
        auto result=c.finish();
        if(result!=Result::ok)std::fprintf(stderr,"Rejected (%u) %s\n",unsigned(result),line.c_str()+pos);
        REQUIRE(result==Result::ok&&validSelection(c.selected));
        ++tested;
    }
    REQUIRE(tested>0);
    std::printf("PASS %u ordered timelines replayed in %s\n",tested,log);
}
void negative(bool ub){
    auto reject=[&](Result expected,auto action){
        Case c(ub);c.start();c.bind();
        action(c);
        REQUIRE(c.finish()==expected&&!c.selected.z&&!c.selected.mv&&!c.selected.rgb);
    };
    reject(Result::wrongPass,[](Case& c){c.releases(4);c.submit();});
    reject(Result::missingDepth,[](Case& c){c.releases(2);c.submit();});
    reject(Result::missingMotion,[](Case& c){c.releases(3,false);c.submit();});
    reject(Result::missingColor,[](Case& c){c.releases(3,true,false);c.submit();});
    reject(Result::unsafe,[](Case& c){c.releases(3,true,true,false);c.submit();});
    reject(Result::unsafe,[](Case& c){c.releases();c.submit();c.filter.invalidate();});
    reject(Result::foreignQueue,[](Case& c){c.releases();c.submit(q+1);});
    reject(Result::unsubmitted,[](Case& c){c.releases();});
    reject(Result::unmatched,[](Case& c){c.releases();c.submit();c.bind(3,q+1);});
    reject(Result::unmatched,[](Case& c){c.releases();c.submit();c.t->db.boundary();c.bind(1);});
    reject(Result::unmatched,[](Case& c){c.releases();c.submit();++c.t->db.stats.stale;});
    reject(Result::missingColor,[](Case& c){c.releases();c.submit();c.t->db.boundary();++c.scene.color;c.bind();});
    reject(Result::wrongPass,[](Case& c){c.releases();REQUIRE(c.emit(4,c.scene.color,8));c.submit();});
    reject(Result::wrongPass,[](Case& c){c.releases();REQUIRE(c.emit(4,c.scene.motion,8));c.submit();});
    reject(Result::stale,[](Case& c){c.releases();c.submit();--c.t->frame;});
    reject(Result::stale,[](Case& c){c.releases();c.submit();++c.t->chainSerial;});
    reject(Result::stale,[](Case& c){c.releases();++c.f.at;c.submit();});
    reject(Result::replay,[](Case& c){c.releases();c.submit();c.filter.submitted(c.f,3,q);});
    reject(Result::overflow,[](Case& c){for(unsigned n=0;n<129;++n)(void)c.emit(1,c.scene.depth,0x60);});
    if(ub)reject(Result::wrongPass,[](Case& c){
        c.releases(3,true,false);REQUIRE(c.emit(4,c.scene.color,0x40));c.submit();
    });
}
void auditMutations(){
    // UB audit2 f=36. The two 4->40 observations share a recording epoch.
    // The following later lists were recorded out of execution order.
    struct Event { unsigned list;char role;unsigned to; };
    constexpr Event sequence[]={
        {1,'z',0x60},{1,'z',0x60},{1,'z',0x60},
        {4,'c',8},{5,'v',8},{7,'c',8},
        {10,'c',0x40},{10,'c',0x40},
        {13,'c',0xc0},{11,'c',0xc0},{11,'c',0xc0},{11,'c',0xc0},{11,'c',0xc0}
    };
    enum Mutation{none,drop,repeat,change,split};
    constexpr unsigned size=sizeof(sequence)/sizeof(*sequence);
    auto run=[&](Mutation mode,unsigned at){
        Case c(true);c.start();c.bind();
        unsigned list=0;
        for(unsigned i=0;i<size;++i){
            auto e=sequence[i];
            if(i==at&&mode==drop)continue;
            if(i==at&&mode==change)e.to^=1;
            if(i==at&&mode==split)e.list=900;
            if(list&&list!=e.list)c.filter.submitted(c.f,list,q);
            list=e.list;
            const auto serial=e.role=='z'?c.scene.depth:e.role=='c'?c.scene.color:c.scene.motion;
            REQUIRE(c.emit(list,serial,e.to));
            if(i==at&&mode==repeat)REQUIRE(c.emit(list,serial,e.to));
        }
        c.filter.submitted(c.f,list,q);
        auto result=c.finish();
        auto& s=c.selected;
        if(mode==none){
            REQUIRE(result==Result::ok&&s.z.index==3&&s.mv.index==5&&s.rgb.index==7&&s.rgb.list==10);
        }else REQUIRE(result!=Result::ok&&!s.z&&!s.mv&&!s.rgb);
    };
    run(none,0);
    for(unsigned i=0;i<size;++i)for(auto mode:{drop,repeat,change})run(mode,i);
    run(split,7);
    std::puts("PASS UB exact 13 exits, 40 missing, repeated, changed or split cases rejected");
}

// Read the actual padded rows from the pinned CPU captures. Nonempty data
// cannot prove the velocity codec or the absence of a HUD.
unsigned coverage(const std::string& base,const Candidate& s,bool depth,bool motion){
    const unsigned pitch=s.atlasWidth==2824?(depth?11776:22784):(motion?33792:16896);
    const unsigned stride=depth?4:motion||s.layout==Layout::sixTargets?8:4;
    std::ifstream in(base+".raw",std::ios::binary|std::ios::ate);
    REQUIRE(in&&in.tellg()==std::streamoff(pitch)*s.atlasHeight);
    unsigned valid[2]{},different=0;
    std::vector<char> line(pitch);
    for(unsigned y=0;y<s.height;y+=8){
        in.seekg(std::streamoff(pitch)*y);
        REQUIRE(in.read(line.data(),pitch));
        for(unsigned x=0;x<s.width;x+=8){
            const auto* l=line.data()+x*stride;
            const auto* r=l+s.x*stride;
            if(std::memcmp(l,r,stride))++different;
            for(unsigned i=0;i<2;++i){
                auto p=i?r:l;
                if(depth){
                    float z;std::memcpy(&z,p,4);
                    REQUIRE(std::isfinite(z)&&z>=0&&z<=1);
                    if(z>0)++valid[i];
                }else{
                    unsigned value;std::memcpy(&value,p,4);
                    if(value)++valid[i];
                }
            }
        }
    }
    std::printf("  %s samples=%u/%u stereoDiff=%u\n",base.c_str(),valid[0],valid[1],different);
    return different?unsigned(valid[0]>0)+2*unsigned(valid[1]>0):0;
}

// Use the observed resource IDs, formats and transitions. Each line is a
// synthetic list here since legacy logs did not contain command-list IDs.
// The old logs capped the number of passes. Extra passes are tested above.
void replay(const char* log,bool ub,const char* dir){
    Case c(ub);
    std::ifstream in(log);
    REQUIRE(in);
    struct Row {std::string what,plane;unsigned sample,at,to;Id serial;Ticket ticket{};bool saved{};};
    std::vector<Row> records;
    std::string line;
    while(std::getline(in,line)){
        auto pos=line.find("RCVR_READ ");
        if(pos==std::string::npos)continue;
        char what[12]{},plane[14]{};
        unsigned sample,at,to,hr;unsigned long long serial;
        if(std::sscanf(line.c_str()+pos,"RCVR_READ %11s plane=%13s sample=%u frame=%u serial=%llu to=%x hr=%x",
            what,plane,&sample,&at,&serial,&to,&hr)!=7)continue;
        REQUIRE(!hr&&sample<2&&at==36+sample);
        records.push_back({what,plane,sample,at,to,serial});
    }
    for(unsigned i=0;i<2;++i){
        auto find=[&](const std::string& plane)->Row*{
            for(auto& r:records)if(r.sample==i&&r.plane==plane&&r.what=="record")return &r;
            return nullptr;
        };
        auto z=find("zlast"),rgb=find(ub?"rgblate":"rgb"),mv=find(ub?"mvbase":"mv");
        REQUIRE(z&&rgb);
        c.scene.depth=z->serial;c.scene.color=rgb->serial;
        c.scene.motion=mv?mv->serial:1372;
        c.start();c.bind();
        Id list=0;
        for(auto& r:records)if(r.sample==i){
            if(r.what=="record")r.ticket=c.emit(++list,r.serial,r.to);
            else{
                auto* rec=find(r.plane);
                REQUIRE(rec&&rec->ticket&&rec->serial==r.serial&&rec->to==r.to);
                if(r.what=="signal")c.filter.submitted(c.f,rec->ticket.list,q);
                if(r.what=="save")rec->saved=true;
            }
        }
        auto status=c.finish();
        if(!dir){
            REQUIRE(!mv&&status==Result::missingMotion);
            std::printf("PASS negative capture %s sample=%u missing motion rejected\n",log,i);
        }else{
            REQUIRE(mv&&mv->saved&&z->saved&&rgb->saved);
            if(ub){
                REQUIRE(status==Result::wrongPass&&!c.selected.rgb);
                REQUIRE(z->to==0x60&&mv->to==8&&rgb->to==0x40);
            }else{
                REQUIRE(status==Result::ok);
                REQUIRE(c.selected.z.same(z->ticket)&&c.selected.rgb.same(rgb->ticket)&&c.selected.mv.same(mv->ticket));
            }
            std::printf("PASS capture %s sample=%u z=%llu mv=%llu rgb=%llu (%s)\n",log,i,z->serial,mv->serial,rgb->serial,
                        ub?"capped timeline rejected, pixel check only":"synthetic queue");
            std::string base=std::string(dir)+(ub?"/ub-":"/rc-");
            for(auto* r:{z,mv,rgb})REQUIRE(coverage(base+r->plane+std::to_string(i),c.scene,r==z,r==mv)==3);
        }
        ++c.f.at;++c.f.source;c.t->db.boundary();
    }
}
}
int main(int argc,char** argv){
    for(bool ub:{false,true}){success(ub);negative(ub);}
    auditMutations();
    std::puts("PASS C++17 pass selection, order, coverage, repeated and missing events, signatures, source continuity");
    if(argc>=3&&!std::strcmp(argv[1],"--timeline")){
        for(int i=2;i<argc;++i)audit(argv[i]);
    }else if(argc==6){
        replay(argv[1],false,argv[2]);
        replay(argv[3],true,argv[4]);
        replay(argv[5],true,nullptr);
    }else REQUIRE(argc==1);
}
