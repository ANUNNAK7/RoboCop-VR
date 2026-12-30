#pragma once
#include "../presenter.hpp"
#include "api.hpp"

namespace rcvr::nvidia {

// One in-flight Stage, one PublishedPair and one externally owned NGX session.
// Serialized on the owner thread. Retire this job, Stage and session together
// after GPU idle if a list fails or is abandoned. No CPU wait in the XR loop.
class StereoJob {
    template<typename T> using Ref = Microsoft::WRL::ComPtr<T>;
    enum class Phase { empty, idle, recorded, submitted, checked, reading, failed };
    Phase phase_{Phase::empty};
    Ref<ID3D12Device> device_;
    Ref<ID3D12CommandQueue> queue_;
    Ref<ID3D12Fence> fence_;
    Ref<ID3D12Resource> flags_[2], readback_, reject_;
    ApiV1 api_{};
    StereoFg* owner_{};
    fg::PublishedPair* bridge_{};
    fg::Stamp stamp_{};
    std::uint64_t signal_{};
    Result ticket_{};
    bool accepted_{}, wanted_{};
    static constexpr auto uav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    static constexpr auto src = D3D12_RESOURCE_STATE_COPY_SOURCE;
    static constexpr auto dst = D3D12_RESOURCE_STATE_COPY_DEST;

    HRESULT buffer(Ref<ID3D12Resource>& out, D3D12_HEAP_TYPE type, UINT bytes,
                   D3D12_RESOURCE_STATES state) {
        D3D12_HEAP_PROPERTIES heap{};
        heap.Type = type;
        heap.CreationNodeMask = heap.VisibleNodeMask = 1;
        D3D12_RESOURCE_DESC desc{};
        desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        desc.Width = bytes;
        desc.Height = desc.DepthOrArraySize = desc.MipLevels = 1;
        desc.SampleDesc.Count = 1;
        if (state == uav) desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        return device_->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_NONE,&desc,state,nullptr,
            IID_PPV_ARGS(out.GetAddressOf()));
    }
    void transfer(ID3D12GraphicsCommandList* cmd, bool prepare) {
        D3D12_RESOURCE_BARRIER barriers[2]{};
        for (unsigned i = 0; i != 2; ++i)
            barriers[i].Transition = {flags_[i].Get(),0,uav,prepare ? dst : src};
        cmd->ResourceBarrier(2,barriers);
        for (unsigned i = 0; i != 2; ++i) {
            if (prepare) cmd->CopyBufferRegion(flags_[i].Get(),0,reject_.Get(),0,4);
            else cmd->CopyBufferRegion(readback_.Get(),4*i,flags_[i].Get(),0,4);
        }
        for (auto& b : barriers) std::swap(b.Transition.StateBefore,b.Transition.StateAfter);
        cmd->ResourceBarrier(2,barriers);
    }
    HRESULT fail(HRESULT hr) {
        phase_ = Phase::failed;
        return hr;
    }
    static bool owned(ID3D12Device* d, ID3D12DeviceChild* r) {
        Ref<ID3D12Device> device;
        return r && SUCCEEDED(r->GetDevice(IID_PPV_ARGS(&device))) && device.Get() == d;
    }
public:
    StereoJob() = default;
    StereoJob(const StereoJob&) = delete;
    StereoJob& operator=(const StereoJob&) = delete;

    // Queue and fence are shared with the Stage producer. This job signals
    // that fence after both the flag copies and the optional publication.
    HRESULT init(ID3D12Device* d, ID3D12CommandQueue* queue, ID3D12Fence* fence,
                 const ApiV1* api, StereoFg* owner, fg::PublishedPair* bridge) {
        if (phase_ != Phase::empty || !d || !owned(d,queue) || !owned(d,fence)
            || queue->GetDesc().Type != D3D12_COMMAND_LIST_TYPE_DIRECT || !compatible(api)
            || !owner || !bridge) return E_INVALIDARG;
        device_ = d;
        queue_ = queue;
        fence_ = fence;
        owner_ = owner;
        bridge_ = bridge;
        api_ = *api;
        for (auto& flag : flags_) {
            auto hr = buffer(flag,D3D12_HEAP_TYPE_DEFAULT,4,uav);
            if (FAILED(hr)) return fail(hr);
        }
        auto hr = buffer(readback_,D3D12_HEAP_TYPE_READBACK,8,dst);
        if (FAILED(hr)) return fail(hr);
        hr = buffer(reject_,D3D12_HEAP_TYPE_UPLOAD,4,D3D12_RESOURCE_STATE_GENERIC_READ);
        if (FAILED(hr)) return fail(hr);
        D3D12_RANGE empty{0,0};
        void* data = nullptr;
        hr = reject_->Map(0,&empty,&data);
        if (FAILED(hr)) return fail(hr);
        // The SDK writes the first byte. A missing write must reject the eye,
        // even if the previous job accepted both eyes.
        std::memset(data,0xff,4);
        reject_->Unmap(0,nullptr);
        phase_ = Phase::idle;
        return S_OK;
    }
    bool reusable() const { return phase_ == Phase::idle && bridge_->reusable(); }
    const Result& ticket() const { return ticket_; }

    // Check reusable() BEFORE Stage::record. Pass the same signal value as
    // Stage::record. A successful call must be followed by list submission.
    HRESULT record(const amd::Pair& p, const fg::Atlas& a, std::uint64_t signal) {
        if (!reusable()) return E_PENDING;
        auto* cmd = p.list.commands;
        const auto tag = a.stamps[0];
        if (!cmd || p.list.device != device_.Get() || !a.hudless || !a.verifiedMotion
            || !tag.matches(a.stamps[1]) || !tag.matches(a.stamps[2])
            || (stamp_.source && (stamp_.generation != tag.generation || stamp_.source >= tag.source))
            || signal == UINT64_MAX || signal <= signal_ || signal <= fence_->GetCompletedValue())
            return E_INVALIDARG;
        const Output flags[2]{{flags_[0].Get(),uav},{flags_[1].Get(),uav}};
        const auto in = fg::Stage::asNvidia(p,a,flags);
        if (!in.eyes[0].frame || !in.eyes[1].frame) return E_INVALIDARG;
        transfer(cmd,true);
        ticket_ = {};
        api_.record(owner_,&in,cmd,&ticket_);
        if (ticket_.frame != tag.source || (ticket_.status != Status::warmup && ticket_.status != Status::recorded))
            return fail(E_FAIL);
        transfer(cmd,false);
        if (ticket_.status == Status::recorded) {
            const auto hr = bridge_->record(tag,p);
            if (hr != S_OK) return fail(hr);
        }
        stamp_ = tag;
        signal_ = signal;
        accepted_ = false;
        wanted_ = true;
        phase_ = Phase::recorded;
        return S_OK;
    }
    // The owner has just executed the recorded list on this exact queue.
    HRESULT submitted() {
        if (phase_ != Phase::recorded) return E_INVALIDARG;
        if (ticket_.status == Status::recorded) {
            auto hr = bridge_->submitted(queue_.Get());
            if (FAILED(hr)) return fail(hr);
        }
        const auto hr = queue_->Signal(fence_.Get(),signal_);
        if (FAILED(hr)) return fail(hr);
        phase_ = Phase::submitted;
        return S_OK;
    }
    // E_PENDING: poll later. S_FALSE: warmup/veto/dropped, use real pair.
    // S_OK: caller owns one D3D11 read until finish(). No presenting either
    // eye of a rejected pair. The SDK consumes the completion exactly once.
    HRESULT poll(fg::Stamp expected, ID3D11Texture2D*& texture, bool wanted = true) {
        texture = nullptr;
        if (!stamp_.matches(expected)) return E_INVALIDARG;
        if (phase_ != Phase::submitted && phase_ != Phase::checked) return E_INVALIDARG;
        wanted_ = wanted_ && wanted; // A late pair stays dropped across asynchronous polls.
        if (phase_ == Phase::submitted) {
            auto done = fence_->GetCompletedValue();
            if (done == UINT64_MAX) return fail(DXGI_ERROR_DEVICE_REMOVED);
            if (done < signal_) return E_PENDING;
            D3D12_RANGE range{0,8}, empty{0,0};
            void* data = nullptr;
            const auto hr = readback_->Map(0,&range,&data);
            if (FAILED(hr)) return fail(hr);
            const auto* flags = static_cast<const unsigned char*>(data);
            const unsigned left = flags[0], right = flags[4];
            readback_->Unmap(0,&empty);
            accepted_ = api_.acceptCompleted(owner_,&ticket_,stamp_.source,left,right) != 0;
            if (ticket_.status == Status::warmup) {
                phase_ = Phase::idle;
                return S_FALSE;
            }
            phase_ = Phase::checked;
        }
        if (!accepted_ || !wanted_) {
            const auto hr = bridge_->discard();
            if (hr == E_PENDING) return hr;
            if (FAILED(hr)) return fail(hr);
            phase_ = Phase::idle;
            return S_FALSE;
        }
        texture = bridge_->acquire(stamp_,true);
        if (!texture) return E_PENDING;
        phase_ = Phase::reading;
        return S_OK;
    }
    HRESULT finish() {
        if (phase_ != Phase::reading) return E_INVALIDARG;
        const auto hr = bridge_->finish();
        if (FAILED(hr)) return fail(hr);
        phase_ = Phase::idle;
        return S_OK;
    }
};
} // namespace rcvr::nvidia
