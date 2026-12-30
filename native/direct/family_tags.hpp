#pragma once
#include "protocol.hpp"

namespace rcvr::direct {
// One cursor per generation, serialized by the add-on's presenter lock.
// Both Present and finish_present may observe the same ready fence.
struct FamilyTagCursor {
    LONG64 decoded=0;

    template<class Read>
    unsigned harvest(FamilyTags& tags,UINT64 completed,LONG64 submitted,Read read) noexcept {
        // Never read data outside the last ring or beyond our own submission.
        // UINT64_MAX from a removed D3D12 device is not a completion.
        if(submitted<=decoded||submitted-decoded>ringSize||
           completed<=UINT64(decoded)||completed>UINT64(submitted))return 0;
        const unsigned count=unsigned(completed-UINT64(decoded));
        while(decoded<LONG64(completed)){
            const auto index=unsigned(decoded%ringSize);
            const int code=read(index);
            ++decoded;
            store(tags.word[index],familyTag(decoded,code));
        }
        return count;
    }
};
}
