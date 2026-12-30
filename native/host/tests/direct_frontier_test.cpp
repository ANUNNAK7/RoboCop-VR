// CPU-only replay of Direct Family selection. No graphics device, game or XR.
#define RCVR_TEST_SPECTATOR
#include "../direct.hpp"

#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"FAIL frontier %d\n",__LINE__);return 1;} } while(false)

int main(){
    using namespace host;
    using namespace direct_detail;
    constexpr int ring=Direct::slots;
    constexpr LONG64 period=13888889;
    CHECK(briefGap(period,2*period,3*period));
    CHECK(!briefGap(period,period,2*period)&&!briefGap(period,3*period,3*period));
    CHECK(!briefGap(period,2*period,3*period+3000001)&&!briefGap(period,2*period,-1));
    CHECK(!briefGap(INT64_MAX,2*period,3*period)&&!briefGap(0,2*period,3*period));
    FamilyQueue queue;
    const auto t=Clock::now();
    queue.sample(1,3,3,3,t);
    queue.sample(1,3,3,5,t+std::chrono::seconds(1));
    queue.sample(1,3,5,6,t+std::chrono::seconds(2));
    queue.sample(1,3,4,3,t+std::chrono::seconds(3));
    queue.sample(2,0,1,1,t+std::chrono::seconds(4));
    CHECK(queue.polls==4&&queue.idle==1&&queue.pending==1&&queue.complete==2);
    CHECK(queue.inFlight==3&&queue.peakFlight==2&&queue.backlog==3&&queue.peakBacklog==2);
    CHECK(queue.ticks==2&&queue.seconds==2&&queue.publications==3&&queue.signals==2);
    unsigned long long cases=0,staged=0,speculative=0;
    for(LONG64 base:{0LL,1LL,5LL,255LL,256LL,257LL,0x7ffffff0LL,INT64_MAX-2048}){
        for(LONG64 read=base;read<base+256;++read){
            for(int q=-1;q<=ring;++q)for(int seen=0;seen<=ring;++seen)
            for(int gpu=-1;gpu<=ring+1;++gpu)for(int posted=-1;posted<=ring+1;++posted)
            for(bool qa:{false,true}){
                ++cases;
                const auto n=frontier(read,read+q,read+seen,read+gpu,read+posted,qa);
                const bool valid=read>0&&q<=0&&!seen&&posted>0&&posted<=ring;
                CHECK(bool(n)==(valid&&(gpu==1||(qa&&gpu==0))));
                if(!n)continue;
                ++staged;
                CHECK(n==read+1&&n<=read+posted&&n>read+q);
                CHECK(n<=read+gpu||(qa&&!gpu));
                CHECK(firstMarker(read,read+q,n,true)==n);
                CHECK(!frontier(read,n,read,read+gpu,read+posted,true));
                CHECK(!orderedByCopy(n-ring,n)&&!orderedByCopy(n,n+ring));
                if(!gpu)++speculative;
            }
        }
    }
    // Producer tags may land while the receiver checks its predecessor.
    // A generation change, stale ring word or invalid pose stays rejected.
    rcvr::direct::FamilyTags tags{};
    Direct receiver;
    receiver.generation=3;
    receiver.tags=&tags;
    using namespace rcvr::direct;
    store(tags.generation,3);
    for(LONG64 n=1;n<8193;++n){
        auto& current=tags.word[(n-1)%ring];
        CHECK(receiver.familyCode(n)<0);
        if(n>1)CHECK(receiver.familyCode(n-1)==((n-1)&255));
        store(current,familyTag(n,int(n&255)));
        CHECK(receiver.familyCode(n)==(n&255));
        CHECK(receiver.familyCode(n+ring)<0);
        store(tags.generation,4);CHECK(receiver.familyCode(n)<0);
        store(tags.generation,3);
    }
    // Both sides of the code wrap and slot reuse. The only legal recovery
    // is an exact newer tag that just appeared inside the completed bound.
    for(int next=0;next<256;++next)for(bool enabled:{false,true})for(bool gap:{false,true}){
        const LONG64 seq=8194+next;
        const int expected=gap?-1:next,after=gap?next:-1;
        receiver.catchUp=enabled;
        receiver.read=seq-2;
        for(int variation=0;variation<5;++variation){
            store(tags.generation,variation==1?4:3);
            store(tags.word[(seq-1)%ring],familyTag(seq+(variation==2?ring:0),
                    variation==3?((next+1)&255):next));
            LONG64 n=seq-1;
            int tag=(next+255)&255;
            receiver.selectFamily(n,tag,seq,variation==4?next:-1,expected,after);
            const bool recover=enabled&&variation==0;
            CHECK(n==(recover?seq:seq-1)&&tag==(recover?next:((next+255)&255)));
        }
        store(tags.generation,3);
        store(tags.word[(seq-2)%ring],familyTag(seq-1,next));
        LONG64 n=seq;
        int tag=(next+1)&255;
        receiver.selectFamily(n,tag,seq,tag,expected,after);
        CHECK(n==((enabled||!gap)?seq-1:seq)&&tag==((enabled||!gap)?next:((next+1)&255)));
        receiver.read=seq-1;
        n=seq;tag=(next+1)&255;
        receiver.selectFamily(n,tag,seq,tag,expected,after);
        CHECK(n==seq&&tag==((next+1)&255));
    }
    CHECK(receiver.familyQueue.recovered==512&&receiver.familyQueue.gapKept==256);
    receiver.tags=nullptr;
    // A just-completed image may race the CPU tag. Defer at most once
    // per sequence, only with a hot, single, unqueued publication.
    unsigned deferrals=0;
    for(unsigned flags=0;flags<16;++flags)for(int base:{0,1,6,255,256})
    for(int q=-1;q<=ring;++q)for(int delta=0;delta<=ring;++delta){
        const LONG64 seq=base+delta;
        receiver.tags=flags&1?&tags:nullptr;
        receiver.tagHot=flags&2;
        receiver.showing=flags&4;
        receiver.deferSingle=flags&8;
        receiver.deferredRow=0;
        receiver.read=base;
        receiver.observed=seq;
        receiver.queued=base+q;
        const bool ok=flags==15&&base>0&&delta==1&&q<=0;
        CHECK(receiver.trialDefer(seq)==ok);
        CHECK(receiver.stillDeferred()==ok);
        CHECK(!receiver.trialDefer(seq));
        if(!ok)continue;
        ++deferrals;
        receiver.observed=seq+1;
        CHECK(!receiver.stillDeferred());
        receiver.observed=seq;
        receiver.read=seq;
        CHECK(!receiver.stillDeferred());
        receiver.read=base;receiver.queued=seq;
        CHECK(!receiver.stillDeferred());
    }
    receiver.tags=nullptr;
    receiver.reset();
    CHECK(!receiver.deferredRow&&deferrals==8&&receiver.deferTried==deferrals);
    std::printf("PASS CPU frontier cases=%llu rows=%llu speculative=%llu tags=8192\n",
        cases,staged,speculative);
}
