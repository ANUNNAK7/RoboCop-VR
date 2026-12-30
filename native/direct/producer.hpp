#pragma once
#include "protocol.hpp"
#include "marker.hpp"
#include "family_tags.hpp"
#include <dxgi1_4.h>
#include <d3d12.h>
#include <wrl/client.h>
#include <memory>
#include "eye_composite.hpp"

namespace rcvr::direct {
// One writer, on the swap chain's direct queue. No calls to the game or XR.
// The consumer owns the mapping. Retain the view only while it is alive.
class Producer {
    template<class T> using Ref=Microsoft::WRL::ComPtr<T>;
    // Each strip stays in an ordinary private readback buffer. Only the
    // decoded integer crosses processes. No D3D heap backs the CPU mapping.
    struct FamilyReadback {
        HANDLE mapping=nullptr;
        FamilyTags* tags=nullptr;
        Ref<ID3D12Resource> buffers[ringSize];
        void* data[ringSize]{};
        D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
        D3D12_BOX box{};
        UINT sourceHeight=0;
        FamilyTagCursor cursor;
        UINT64 finishChecks=0,earlyRows=0;
        ~FamilyReadback(){
            const D3D12_RANGE noWrites{0,0};
            for(UINT i=0;i<ringSize;++i)if(data[i])buffers[i]->Unmap(0,&noWrites);
            if(tags)UnmapViewOfFile(tags);
            if(mapping)CloseHandle(mapping);
        }
        bool init(ID3D12Device* device,UINT width,UINT height,DXGI_FORMAT format,
                  LONG64 token,LONG64 generation){
            if(width<320||width>16384||height<200||height>16384)return false;
            const auto strip=host::marker::strip(width,height);
            sourceHeight=height;
            box={strip.left,strip.y,0,strip.right,strip.y+1,1};
            constexpr UINT alignment=D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
            const UINT pitch=(width*4+alignment-1)&~(alignment-1);
            footprint={0,{format,width,1,1,pitch}};
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type=D3D12_HEAP_TYPE_READBACK;
            heap.CreationNodeMask=heap.VisibleNodeMask=1;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension=D3D12_RESOURCE_DIMENSION_BUFFER;
            desc.Width=pitch;desc.Height=desc.DepthOrArraySize=desc.MipLevels=1;
            desc.SampleDesc.Count=1;
            desc.Layout=D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
            const D3D12_RANGE range{strip.left*4,strip.right*4};
            for(UINT i=0;i<ringSize;++i){
                if(FAILED(device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,
                    D3D12_RESOURCE_STATE_COPY_DEST,nullptr,IID_PPV_ARGS(buffers[i].GetAddressOf()))))
                    return false;
                if(FAILED(buffers[i]->Map(0,&range,&data[i]))||!data[i])return false;
            }
            const auto key=name(token,generation,familyTagsIndex);
            mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,
                sizeof(FamilyTags),key.c_str());
            if(!mapping||GetLastError()==ERROR_ALREADY_EXISTS)return false;
            tags=static_cast<FamilyTags*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(FamilyTags)));
            if(!tags)return false;
            store(tags->generation,generation);
            return true;
        }
        void record(ID3D12GraphicsCommandList* list,ID3D12Resource* src,UINT slot) const noexcept {
            D3D12_TEXTURE_COPY_LOCATION from{},to{};
            from.pResource=src;
            from.Type=D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
            to.pResource=buffers[slot].Get();
            to.Type=D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
            to.PlacedFootprint=footprint;
            list->CopyTextureRegion(&to,box.left,0,0,&from,&box);
        }
        // Sample once before recycling a slot and once after DXGI Present.
        // No waiting, polling loop or mapping inside frame delivery.
        unsigned harvest(UINT64 completed,LONG64 submitted) noexcept {
            const auto& f=footprint.Footprint;
            const UINT green=f.Format==DXGI_FORMAT_R10G10B10A2_UNORM?12:8;
            const bool bgra=f.Format==DXGI_FORMAT_B8G8R8A8_UNORM;
            return cursor.harvest(*tags,completed,submitted,[&](unsigned index) noexcept {
                const auto row=static_cast<const uint32_t*>(data[index]);
                const auto selected=host::marker::selectFamilyRow(row,f.Width,sourceHeight,green);
                const auto pose=host::marker::readPose(selected,bgra);
                store(tags->pose[index],poseTag(cursor.decoded+1,pose));
                return selected.code;
            });
        }
    };
    struct Pair {
        ID3D12Resource* left;
        ID3D12Resource* right;
        ID3D12CommandQueue* writer;
        UINT width,height;
        bool desktop=false,shaderInput=false;
    };
    struct Ring {
        std::unique_ptr<EyeComposite> composite;
        D3D12_RESOURCE_DESC overlay{};
        Ref<ID3D12Device> device;
        Ref<ID3D12Fence> ready,read,rendered;
        std::unique_ptr<FamilyReadback> tags;
        struct Slot {
            Ref<ID3D12Resource> image,left,right;
            Ref<ID3D12CommandQueue> writer;
            Ref<ID3D12CommandAllocator> allocator;
            Ref<ID3D12GraphicsCommandList> list;
        } slots[ringSize];
        HANDLE shared[ringSize+2]{};
        ID3D12CommandQueue* owner=nullptr; // identity only, owned by presenter
        LONG64 generation=0,seq=0;
        UINT width=0,height=0;
        DXGI_FORMAT format=DXGI_FORMAT_UNKNOWN;
        bool submittedWithoutSignal=false,retiring=false;
        UINT64 endSignal=0;
        // Only the monitor can repeat a frame. Its private command lists
        // never signal the shared publication fence or consume a VR slot.
        // Both copy and overwrite of the cached HUD are on owner, in order.
        struct CopyBatch {
            Ref<ID3D12CommandAllocator> allocator;
            Ref<ID3D12GraphicsCommandList> list;
        } copies[3];
        Ref<ID3D12Fence> copied;
        UINT64 copySeq=0;
        ULONGLONG desktopTime=0;
        UINT desktopSlot=ringSize;
        bool copyBroken=false;
        bool copiesDone() const noexcept {
            return !copySeq||copied->GetCompletedValue()>=copySeq;
        }
        bool repeatDesktop(ID3D12CommandQueue* queue,ID3D12Resource* buffer) noexcept {
            if(copyBroken||submittedWithoutSignal||retiring||!composite||owner!=queue||
               !buffer||desktopSlot>=ringSize||GetTickCount64()-desktopTime>=90)return false;
            const auto back=buffer->GetDesc();
            if(back.Width!=overlay.Width||back.Height!=overlay.Height||back.Format!=overlay.Format||
               back.SampleDesc.Count!=1)return false;
            if(!copied){
                if(FAILED(device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(copied.GetAddressOf())))){
                    copyBroken=true;return false;
                }
            }
            const UINT64 done=copied->GetCompletedValue();
            if(done==UINT64_MAX||copySeq-done>=3)return false;
            auto& batch=copies[copySeq%3];
            // Failure disables only this optional path. Never try to reuse
            // an open list or an allocator whose fence was not signalled.
            copyBroken=true;
            if(!batch.list){
                if(FAILED(device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                       IID_PPV_ARGS(batch.allocator.GetAddressOf())))||
                   FAILED(device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,batch.allocator.Get(),
                       nullptr,IID_PPV_ARGS(batch.list.GetAddressOf()))))return false;
            }else if(FAILED(batch.allocator->Reset())||
                     FAILED(batch.list->Reset(batch.allocator.Get(),nullptr)))return false;
            const auto hr=composite->repeatDesktop(batch.list.Get(),desktopSlot,buffer);
            if(FAILED(batch.list->Close()))return false;
            copyBroken=false;
            if(hr!=S_OK)return false;
            ID3D12CommandList* jobs[]={batch.list.Get()};
            queue->ExecuteCommandLists(1,jobs);
            submittedWithoutSignal=true;
            if(FAILED(queue->Signal(copied.Get(),copySeq+1))){copyBroken=true;return false;}
            submittedWithoutSignal=false;
            ++copySeq;
            return true;
        }
        // Only during client shutdown. The writer has already waited for
        // ready(seq). Queue a final signal after that wait. Keep the UE
        // references pinned until both queues have passed the composite.
        bool endEyesReady() noexcept {
            desktopSlot=ringSize;
            if(submittedWithoutSignal||!copiesDone())return false;
            if(!seq)return true;
            auto* writer=slots[(seq-1)%ringSize].writer.Get();
            if(writer&&writer!=owner&&!endSignal){
                if(!rendered||FAILED(writer->Signal(rendered.Get(),UINT64(seq)+1)))return false;
                endSignal=UINT64(seq)+1;
            }
            return allQueuesIdle(UINT64(seq),ready->GetCompletedValue(),endSignal,
                endSignal?rendered->GetCompletedValue():0);
        }
        ~Ring(){ for(auto h:shared)if(h)CloseHandle(h); }

        HRESULT init(ID3D12CommandQueue* queue,const D3D12_RESOURCE_DESC& src,
                     LONG64 token,LONG64 id){
            owner=queue;generation=id;
            width=UINT(src.Width);height=src.Height;format=src.Format;
            if(queue->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT)return E_INVALIDARG;
            HRESULT hr=queue->GetDevice(IID_PPV_ARGS(device.GetAddressOf()));
            if(FAILED(hr))return hr;
            D3D12_RESOURCE_DESC desc{};
            desc.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width=width;desc.Height=height;
            desc.DepthOrArraySize=desc.MipLevels=1;
            desc.Format=format;
            desc.SampleDesc.Count=1;
            desc.Layout=D3D12_TEXTURE_LAYOUT_UNKNOWN;
            // D3D11 requires both SRV (implicit) and RTV bind capabilities.
            // Without RTV, OpenSharedResource1 fails with E_INVALIDARG.
            desc.Flags=D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
            D3D12_HEAP_PROPERTIES heap{};
            heap.Type=D3D12_HEAP_TYPE_DEFAULT;
            heap.CreationNodeMask=heap.VisibleNodeMask=1;
            for(auto& slot:slots){
                hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&desc,
                    D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(slot.image.GetAddressOf()));
                if(FAILED(hr))return hr;
                hr=device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                    IID_PPV_ARGS(slot.allocator.GetAddressOf()));
                if(FAILED(hr))return hr;
                hr=device->CreateCommandList(0,D3D12_COMMAND_LIST_TYPE_DIRECT,slot.allocator.Get(),
                    nullptr,IID_PPV_ARGS(slot.list.GetAddressOf()));
                if(FAILED(hr))return hr;
                if(FAILED(hr=slot.list->Close()))return hr;
            }
            hr=device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(ready.GetAddressOf()));
            if(FAILED(hr))return hr;
            hr=device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(read.GetAddressOf()));
            if(FAILED(hr))return hr;
            ID3D12DeviceChild* objects[ringSize+2]{};
            for(int i=0;i<ringSize;++i)objects[i]=slots[i].image.Get();
            objects[ringSize]=ready.Get();objects[ringSize+1]=read.Get();
            for(int i=0;i<ringSize+2;++i){
                hr=device->CreateSharedHandle(objects[i],nullptr,GENERIC_ALL,
                    name(token,id,i).c_str(),&shared[i]);
                if(FAILED(hr))return hr;
            }
            return S_OK;
        }
        bool done() const noexcept {
            if(submittedWithoutSignal)return FAILED(device->GetDeviceRemovedReason());
            if(!copiesDone())return false;
            return seq==0||((!endSignal||rendered->GetCompletedValue()>=endSignal)&&
                ready->GetCompletedValue()>=UINT64(seq));
        }
        void drain() const noexcept {
            if(done()||submittedWithoutSignal)return;
            HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
            if(!event)return;
            if(SUCCEEDED(ready->SetEventOnCompletion(UINT64(seq),event)))
                WaitForSingleObject(event,1500);
            if(!copiesDone()&&SUCCEEDED(copied->SetEventOnCompletion(copySeq,event)))
                WaitForSingleObject(event,1500);
            CloseHandle(event);
        }
        HRESULT submit(ID3D12CommandQueue* queue,ID3D12Resource* buffer,const Pair* eyes) noexcept {
            if(submittedWithoutSignal)return E_FAIL;
            const UINT64 written=ready->GetCompletedValue(),consumed=read->GetCompletedValue();
            if(written==UINT64_MAX||consumed==UINT64_MAX)return DXGI_ERROR_DEVICE_REMOVED;
            if(tags)tags->harvest(written,seq);
            // Don't recycle the allocator or texture until both GPUs/queues
            // have finished. The game must never wait for the other process.
            if(seq>=ringSize&&(written<UINT64(seq-ringSize+1)||consumed<UINT64(seq-ringSize+1)))return S_FALSE;
            auto& slot=slots[seq%ringSize];
            HRESULT hr=slot.allocator->Reset();
            if(FAILED(hr))return hr;
            auto* list=slot.list.Get();
            if(FAILED(hr=list->Reset(slot.allocator.Get(),nullptr)))return hr;
            auto* writer=eyes?eyes->writer:nullptr;
            const bool cross=writer&&writer!=queue;
            if(cross&&slot.writer.Get()!=writer){
                Ref<ID3D12Device> other;
                if(writer->GetDesc().Type!=D3D12_COMMAND_LIST_TYPE_DIRECT||
                   FAILED(writer->GetDevice(IID_PPV_ARGS(other.GetAddressOf())))||other.Get()!=device.Get())
                    return DXGI_ERROR_INVALID_CALL;
                if(!rendered){
                    hr=device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(rendered.GetAddressOf()));
                    if(FAILED(hr))return hr;
                }
            }
            slot.writer=writer;
            if(eyes){
                // The GPU (and not merely Present) must be finished with the
                // previous draw before releasing the slot's UE references.
                slot.left=eyes->left;slot.right=eyes->right;
                hr=composite->record(list,UINT(seq%ringSize),slot.image.Get(),buffer,eyes->left,eyes->right,eyes->desktop&&(overlay.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET));
                if(FAILED(hr))return hr;
            }else{
            D3D12_RESOURCE_BARRIER barriers[2]{};
            barriers[0].Transition={buffer,D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_PRESENT,D3D12_RESOURCE_STATE_COPY_SOURCE};
            barriers[1].Transition={slot.image.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                D3D12_RESOURCE_STATE_COMMON,D3D12_RESOURCE_STATE_COPY_DEST};
            list->ResourceBarrier(2,barriers);
            list->CopyResource(slot.image.Get(),buffer);
            if(tags)tags->record(list,buffer,UINT(seq%ringSize));
            for(auto& b:barriers)std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
            list->ResourceBarrier(2,barriers);
            }
            if(FAILED(hr=list->Close()))return hr;
            ID3D12CommandList* batch[]={list};
            // UE can submit its scene captures on a different DIRECT
            // queue from DXGI. Enqueue each signal first. This orders reads
            // after both captures, and next-frame use after the composite.
            // Neither queue waits for the XR consumer or the CPU.
            if(cross){
                if(FAILED(hr=writer->Signal(rendered.Get(),UINT64(seq)+1)))return hr;
                if(FAILED(hr=queue->Wait(rendered.Get(),UINT64(seq)+1)))return hr;
            }
            queue->ExecuteCommandLists(1,batch);
            submittedWithoutSignal=true;
            hr=queue->Signal(ready.Get(),UINT64(seq)+1);
            if(FAILED(hr))return hr;
            submittedWithoutSignal=false;
            ++seq;
            if(cross&&FAILED(hr=writer->Wait(ready.Get(),UINT64(seq))))return hr;
            const bool spectator=eyes&&eyes->desktop&&composite->supportsSpectator()&&
                (overlay.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
            desktopSlot=spectator?UINT((seq-1)%ringSize):UINT(ringSize);
            desktopTime=spectator?GetTickCount64():0;
            return S_OK;
        }
    };

    Link* link=nullptr;
    LONG64 token=0;
    ULONGLONG retry=0;
    bool retired=false;
    DWORD pid=0;
    std::unique_ptr<Ring> ring;

    void disconnect() noexcept {
        if(link){
            if(ring&&token&&token==load(link->token)&&ring->generation==load(link->generation)){
                store(link->generation,0);
                store(link->rows,0);
            }
            UnmapViewOfFile(link);
            link=nullptr;
        }
        token=0;pid=0;
        // A host can vanish during Present. Keep the retiring GPU objects
        // around until our last write completes, without waiting here.
        if(ring&&ring->done())ring.reset();
    }

    bool connect(DWORD gamePid,HWND window){
        const auto now=GetTickCount64();
        if(!link){
            if(now<retry)return false;
            if(ring){
                if(!ring->done())return false;
                ring.reset();
            }
            retry=now+500;
            HANDLE map=OpenFileMappingW(FILE_MAP_WRITE,FALSE,channel(gamePid).c_str());
            if(!map)return false;
            link=static_cast<Link*>(MapViewOfFile(map,FILE_MAP_WRITE,0,0,sizeof(Link)));
            CloseHandle(map);
            if(!link)return false;
            pid=gamePid;
            token=load(link->token);
        }
        const auto age=LONG64(now)-load(link->pulse);
        if(gamePid!=pid||!token||load(link->token)!=token||age>2000||age<-2000){
            disconnect();
            retry=now+500;
            return false;
        }
        return !window||!link->hwnd||link->hwnd==reinterpret_cast<LONG64>(window);
    }

    HRESULT publish(ID3D12CommandQueue* queue,ID3D12Resource* buffer,const Pair* eyes=nullptr){
        const auto back=buffer->GetDesc();
        auto src=back;
        if(src.Dimension!=D3D12_RESOURCE_DIMENSION_TEXTURE2D||src.DepthOrArraySize!=1||
           src.MipLevels!=1||src.SampleDesc.Count!=1||!src.Width||!src.Height||
           (src.Format!=DXGI_FORMAT_R8G8B8A8_UNORM&&src.Format!=DXGI_FORMAT_B8G8R8A8_UNORM&&
            src.Format!=DXGI_FORMAT_R10G10B10A2_UNORM))
            return DXGI_ERROR_UNSUPPORTED;
        if(eyes){
            if(!eyes->left||!eyes->right||eyes->left==eyes->right||
               eyes->width<512||eyes->height<512||eyes->width>4096||eyes->height>4096)
                return E_INVALIDARG;
            src.Width=eyes->width*2;src.Height=eyes->height;
            src.Format=DXGI_FORMAT_R10G10B10A2_UNORM;
        }
        if(ring&&(ring->retiring||bool(ring->composite)!=bool(eyes)||
                  (eyes&&(back.Width!=ring->overlay.Width||back.Height!=ring->overlay.Height||
                          back.Format!=ring->overlay.Format))||queue!=ring->owner||src.Width!=ring->width||src.Height!=ring->height||
                  src.Format!=ring->format)){
            // GPU completion can span multiple Presents. A quick switch
            // back to the original mode must not resume publishing into
            // a generation that the consumer can no longer open.
            if(!ring->retiring){
                ring->retiring=true;
                store(link->generation,0);
                store(link->rows,0);
            }
            if(!ring->done())return S_FALSE;
            ring.reset();
        }
        if(!ring){
            LARGE_INTEGER stamp{};
            QueryPerformanceCounter(&stamp);
            auto next=std::make_unique<Ring>();
            HRESULT hr=next->init(queue,src,token,stamp.QuadPart?stamp.QuadPart:1);
            if(FAILED(hr))return hr;
            if(!eyes&&(load(link->eyeRequest)&(requestFamilyTags|requestEyes))==requestFamilyTags){
                try{
                    auto tags=std::make_unique<FamilyReadback>();
                    if(tags->init(next->device.Get(),next->width,next->height,next->format,token,next->generation))
                        next->tags=std::move(tags);
                }catch(...){ /* Optional. The host can always stage the texture itself. */ }
            }
            if(eyes){
                next->composite=std::make_unique<EyeComposite>();
                next->overlay=back;
                hr=next->composite->init(next->device.Get(),back,next->width,next->height,eyes->shaderInput);
                if(FAILED(hr)&&eyes->shaderInput){
                    // A private renderable repeat cache is optional.
                    next->composite=std::make_unique<EyeComposite>();
                    hr=next->composite->init(next->device.Get(),back,next->width,next->height);
                }
                if(FAILED(hr))return hr;
            }
            ring=std::move(next);
            if(load(link->token)!=token)return E_ABORT;
            store(link->generation,0);
            link->width=ring->width;link->height=ring->height;link->format=ring->format;
            link->luid=ring->device->GetAdapterLuid();
            store(link->published,0);
            store(link->rows,0);
            store(link->eyeGeneration,eyes?ring->generation:0);
            store(link->generation,ring->generation);
        }
        HRESULT hr=ring->submit(queue,buffer,eyes);
        if(hr==S_OK&&load(link->token)==token)store(link->published,ring->seq);
        if(hr==S_FALSE&&(eyes||ring->tags)&&load(link->token)==token)InterlockedIncrement64(&link->deferred);
        return hr;
    }
public:
    struct TagStats { UINT64 checks=0,early=0,total=0; };
    bool finishPresent(TagStats& stats) noexcept {
        // DXGI may have paced the application since the submit-time sample.
        // Publish the completed rows now instead of waiting for another UE
        // render. Never issue queue work or retain the swap chain here.
        if(!link||!token||!ring||!ring->tags||ring->retiring||ring->submittedWithoutSignal||
           ring->tags->cursor.decoded>=ring->seq||load(link->token)!=token||
           load(link->generation)!=ring->generation)return false;
        auto& tags=*ring->tags;
        tags.earlyRows+=tags.harvest(ring->ready->GetCompletedValue(),ring->seq);
        ++tags.finishChecks;
        if(tags.finishChecks!=128&&tags.finishChecks%512!=0)return false;
        stats={tags.finishChecks,tags.earlyRows,UINT64(tags.cursor.decoded)};
        return true;
    }
    LONG64 eyeProbe(LONG64& session) const noexcept {
        session=token;
        return link&&token&&load(link->token)==token?load(link->eyeRequest):0;
    }
    bool endEyesReady() noexcept {
        return !ring||ring->endEyesReady();
    }
    bool repeatDesktop(ID3D12CommandQueue* queue,ID3D12Resource* buffer) noexcept {
        if(!link||!token||!ring||load(link->token)!=token||
           load(link->generation)!=ring->generation)return false;
        const auto request=load(link->eyeRequest);
        if((request&(requestEyes|spectatorRequest|endEyes))!=(requestEyes|spectatorRequest)||
           2*UINT(request&65535)!=ring->width||UINT((request>>16)&65535)!=ring->height){
            ring->desktopSlot=ringSize;return false;
        }
        return ring->repeatDesktop(queue,buffer);
    }
    bool hasDesktop() const noexcept {
        return ring&&ring->composite&&ring->composite->supportsSpectator()&&
               (ring->overlay.Flags&D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
    }
    bool samplesBack() const noexcept {
        return ring&&ring->composite&&ring->composite->samplesBack();
    }
    void eyeStatus(LONG64 state) noexcept {
        if(link&&token&&load(link->token)==token)store(link->eyeState,state);
    }
    Producer()=default;
    Producer(const Producer&)=delete;
    Producer& operator=(const Producer&)=delete;
    ~Producer(){stop();}
    bool wants(HWND window,DWORD gamePid=GetCurrentProcessId()) noexcept {
        if(retired)return false;
        try {return connect(gamePid,window);}
        catch(...){disconnect();retry=GetTickCount64()+500;return false;}
    }
    HRESULT present(ID3D12CommandQueue* queue,ID3D12Resource* buffer,
                    DWORD gamePid=GetCurrentProcessId()) noexcept {
        if(!queue||!buffer)return E_INVALIDARG;
        if(!wants(nullptr,gamePid))return S_FALSE;
        HRESULT hr;
        try {hr=publish(queue,buffer);}
        catch(...){hr=E_OUTOFMEMORY;}
        if(FAILED(hr)){disconnect();retry=GetTickCount64()+500;}
        return hr;
    }
    HRESULT presentEyes(ID3D12CommandQueue* queue,ID3D12Resource* buffer,
                        ID3D12Resource* left,ID3D12Resource* right,UINT width,UINT height,
                        ID3D12CommandQueue* writer,bool shaderInput=false) noexcept {
        if(!queue||!buffer||!link)return E_INVALIDARG;
        Pair eyes{left,right,writer,width,height,(load(link->eyeRequest)&spectatorRequest)!=0,shaderInput};
        HRESULT hr;
        try {hr=publish(queue,buffer,&eyes);}
        catch(...){hr=E_OUTOFMEMORY;}
        if(FAILED(hr)){disconnect();retry=GetTickCount64()+500;}
        return hr;
    }
    void suspend() noexcept {
        disconnect();
        retry=GetTickCount64()+500;
    }
    void stop() noexcept {
        disconnect();
        retry=0;
        if(ring){
            ring->drain();
            if(ring->done())ring.reset();
            else {
                // A fence could not prove completion. Keep the references
                // until process exit and do not start a new ring on this GPU.
                retired=true;
                (void)ring.release();
            }
        }
    }
};
}
