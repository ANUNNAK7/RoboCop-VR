#pragma once
#include "../nvidia/job.hpp"
#include <dxgi1_4.h>
#include <memory>
#include <new>
#include <string>

namespace rcvr::fg::engine {

enum class Provider { amd, nvidia };

struct Options {
    Provider provider{Provider::amd};
    amd::Config config{};
    LUID adapter{};
    ID3D12Device* device{};
    ID3D11Device5* receiver{};
    // Supply a trusted, already loaded module OR its API. We retain the
    // module containing the functions until both contexts are destroyed.
    HMODULE module{};
    amd::Api amdApi{};
    const nvidia::ApiV1* nvidiaApi{};
    nvidia::Config nvidiaConfig{}; // Identity, version, paths and HDR.
};

struct Diagnostics {
    Provider provider{};
    amd::Status amdStatus{amd::Status::notReady};
    ffxReturnCode_t amdError{};
    int amdEye{-1};
    nvidia::Result ngx{};
    HRESULT error{S_OK};
};

// All methods, including teardown, run on the receiver's immediate-context
// thread. Exactly one job and one D3D11 lease can exist at a time.
class Runtime {
    template<typename T> using Ref = Microsoft::WRL::ComPtr<T>;
    struct Module {
        HMODULE pin{};
        ~Module() { if (pin) FreeLibrary(pin); }
        template<typename F>
        static HMODULE image(F fn) {
            HMODULE handle{};
            if (fn) GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCSTR>(fn),&handle);
            return handle;
        }
        template<typename F, typename... Rest>
        bool retain(HMODULE requested,F first,Rest... other) {
            auto owner = image(first);
            if (!owner || (requested && requested != owner) || !((image(other) == owner) && ...)) return false;
            if (owner == GetModuleHandleW(nullptr)) return true;
            return GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                reinterpret_cast<LPCSTR>(first),&pin) && pin == owner;
        }
    };
    struct Core {
        Module module;
        Diagnostics log{};
        Ref<ID3D12Device> device;
        Ref<ID3D11Device5> receiver;
        Ref<ID3D12CommandQueue> queue;
        Ref<ID3D12CommandAllocator> alloc;
        Ref<ID3D12GraphicsCommandList> cmd;
        Ref<ID3D12Fence> fence;
        Ref<ID3D12Resource> inputs[3];
        Stage stage;
        PublishedPair bridge;
        amd::StereoFI amdSdk;
        nvidia::ApiV1 api{};
        nvidia::StereoFg* owner{};
        nvidia::StereoJob job;
        std::string guid,version;
        std::wstring data,folder;
        Stamp stamp{};
        uint64_t signal{};
        bool initialized{}, stopping{}, active{}, reading{}, warmup{}, dropped{};
        bool needsSignal{}, returned{}, poisoned{};
        bool isNv() const { return log.provider == Provider::nvidia; }
        static bool same(LUID a,LUID b) { return a.HighPart == b.HighPart && a.LowPart == b.LowPart; }
        HRESULT fail(HRESULT why) {
            if (SUCCEEDED(log.error)) log.error = why;
            stopping = true;
            return why;
        }
        void saveAMD(amd::Status status) {
            log.amdStatus = status;
            log.amdError = amdSdk.lastError();
            log.amdEye = amdSdk.failedEye();
        }
        HRESULT initialize(const Options& o) {
            log.provider = o.provider;
            if (!o.device || !o.receiver || (!isNv() && o.provider != Provider::amd)
                || !same(o.device->GetAdapterLuid(),o.adapter)) return E_INVALIDARG;
            device = o.device;
            receiver = o.receiver;
            Ref<IDXGIDevice> dx;
            Ref<IDXGIAdapter> adapter;
            DXGI_ADAPTER_DESC desc{};
            if (FAILED(receiver.As(&dx)) || FAILED(dx->GetAdapter(&adapter))
                || FAILED(adapter->GetDesc(&desc)) || !same(desc.AdapterLuid,o.adapter)) return E_INVALIDARG;

            amd::Api amdApi{};
            if (isNv()) {
                auto* supplied = o.nvidiaApi;
                if (!supplied && o.module) {
                    nvidia::GetApiV1 query{};
                    auto proc = GetProcAddress(o.module,"rcvrDlssgGetApiV1");
                    static_assert(sizeof(query) == sizeof(proc));
                    std::memcpy(&query,&proc,sizeof(proc));
                    if (query) supplied = query();
                }
                if (!nvidia::compatible(supplied)) return E_NOINTERFACE;
                api = *supplied;
                if (!module.retain(o.module,api.open,api.record,api.acceptCompleted,api.reset,api.closeAfterGpuIdle))
                    return E_NOINTERFACE;
                const auto& c = o.nvidiaConfig;
                if ((c.device && c.device != o.device) || !c.projectGuid || !c.hostVersion ||
                    !c.dataDirectory || !c.trustedFeatureFolder) return E_INVALIDARG;
                guid = c.projectGuid;
                version = c.hostVersion;
                data = c.dataDirectory;
                folder = c.trustedFeatureFolder;
            } else {
                amdApi = o.amdApi.complete() ? o.amdApi : amd::Api::fromTrustedModule(o.module);
                if (!amdApi.complete() || !module.retain(o.module,amdApi.create,amdApi.destroy,
                    amdApi.query,amdApi.configure,amdApi.dispatch)) return E_NOINTERFACE;
            }
            auto hr = stage.init(device.Get(),o.config);
            if (FAILED(hr)) return hr;
            hr = bridge.init(device.Get(),receiver.Get(),o.config);
            if (FAILED(hr)) return hr;
            D3D12_COMMAND_QUEUE_DESC qd{};
            qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
            hr = device->CreateCommandQueue(&qd,IID_PPV_ARGS(&queue));
            if (FAILED(hr)) return hr;
            hr = device->CreateFence(0,D3D12_FENCE_FLAG_NONE,IID_PPV_ARGS(&fence));
            if (FAILED(hr)) return hr;
            hr = device->CreateCommandAllocator(qd.Type,IID_PPV_ARGS(&alloc));
            if (FAILED(hr)) return hr;
            hr = device->CreateCommandList(0,qd.Type,alloc.Get(),nullptr,IID_PPV_ARGS(&cmd));
            if (FAILED(hr)) return hr;
            if (isNv()) {
                nvidia::Config cfg{device.Get(),guid.c_str(),version.c_str(),data.c_str(),folder.c_str(),
                    o.config.display.width,o.config.display.height,o.config.render.width,o.config.render.height,
                    o.config.colorFormat,o.nvidiaConfig.hdr,o.config.reversedZ};
                api.open(&cfg,cmd.Get(),&owner,&log.ngx);
                if (log.ngx.status != nvidia::Status::ok || !owner) return E_FAIL;
                hr = job.init(device.Get(),queue.Get(),fence.Get(),&api,owner,&bridge);
                if (FAILED(hr)) return hr;
            } else {
                saveAMD(amdSdk.initialize(amdApi,device.Get(),o.config));
                if (log.amdStatus == amd::Status::destroyFailed) poisoned = true;
                if (log.amdStatus != amd::Status::ok) return E_FAIL;
                initialized = true;
            }
            hr = cmd->Close();
            if (FAILED(hr)) return hr;
            if (isNv()) {
                ID3D12CommandList* lists[]{cmd.Get()};
                queue->ExecuteCommandLists(1,lists);
                signal = 1;
                hr = queue->Signal(fence.Get(),signal);
                if (FAILED(hr)) { needsSignal = true; return hr; }
            }
            initialized = true;
            return S_OK;
        }
        bool ready() const {
            if (!initialized || stopping || active || reading || signal >= UINT64_MAX-1) return false;
            return fence->GetCompletedValue() == signal && (isNv() ? job.reusable() : bridge.reusable());
        }
        void releaseInputs() { for (auto& i : inputs) i.Reset(); }
        HRESULT unsubmitted(HRESULT hr) {
            // The producer has never executed this dedicated list. Drop
            // recorded references before retiring the SDK's own objects.
            cmd.Reset();
            if (!isNv()) amdSdk.discardUnsubmitted();
            releaseInputs();
            return fail(hr == E_PENDING ? E_FAIL : hr);
        }
        HRESULT submit(const Atlas& a,ID3D12Fence* upstream,uint64_t value) {
            if (stopping) return FAILED(log.error) ? log.error : E_ABORT;
            if (fence->GetCompletedValue() == UINT64_MAX) return fail(DXGI_ERROR_DEVICE_REMOVED);
            if (!ready()) return E_PENDING;
            if (!upstream && value) return E_INVALIDARG;
            if (upstream) {
                Ref<ID3D12Device> d;
                if (value == UINT64_MAX || FAILED(upstream->GetDevice(IID_PPV_ARGS(&d))) || d.Get() != device.Get())
                    return E_INVALIDARG;
                const auto done = upstream->GetCompletedValue();
                if (done == UINT64_MAX) return fail(DXGI_ERROR_DEVICE_REMOVED);
                if (done < value) return E_PENDING; // Never wait on an untrusted future GPU signal.
            }
            // Only host-owned textures are eligible. Rebuild the metadata
            // from the actual allocation, not caller-provided width/format.
            Atlas verified = a;
            amd::Texture* set[]{&verified.color,&verified.depth,&verified.velocity};
            for (auto* tex : set) {
                if (tex->device != device.Get()) return E_INVALIDARG;
                *tex = amd::Texture::owned(tex->resource,device.Get(),tex->state);
                if (!tex->resource) return E_INVALIDARG;
            }
            auto hr = alloc->Reset();
            if (FAILED(hr)) return fail(hr);
            hr = cmd->Reset(alloc.Get(),nullptr);
            if (FAILED(hr)) return fail(hr);
            for (unsigned i = 0; i != 3; ++i) inputs[i] = set[i]->resource;
            returned = false;
            const uint64_t next = signal+1;
            amd::Pair pair{};
            hr = stage.record(verified,{cmd.Get(),device.Get()},signal,next,pair);
            if (hr == E_INVALIDARG) {
                auto closed = cmd->Close();
                releaseInputs();
                return FAILED(closed) ? fail(closed) : hr;
            }
            if (hr != S_OK) return unsubmitted(hr);
            stamp = a.stamps[0];
            if (isNv()) {
                hr = job.record(pair,verified,next);
                log.ngx = job.ticket();
                if (hr != S_OK) return unsubmitted(hr);
                warmup = log.ngx.status == nvidia::Status::warmup;
            } else {
                saveAMD(amdSdk.record(pair,signal,next));
                warmup = log.amdStatus == amd::Status::recordedWarmup;
                if (!warmup) {
                    if (log.amdStatus != amd::Status::recordedPair) return unsubmitted(E_FAIL);
                    hr = bridge.record(stamp,pair);
                    if (hr != S_OK) return unsubmitted(hr);
                }
            }
            hr = cmd->Close();
            if (FAILED(hr)) return unsubmitted(hr);
            ID3D12CommandList* lists[]{cmd.Get()};
            queue->ExecuteCommandLists(1,lists);
            signal = next;
            if (isNv()) hr = job.submitted();
            else {
                if (!warmup) hr = bridge.submitted(queue.Get());
                if (SUCCEEDED(hr)) hr = queue->Signal(fence.Get(),signal);
            }
            // Even when a publication signal fails the command list is
            // already in flight. Shutdown must first establish queue idle.
            if (FAILED(hr)) { needsSignal = true; return fail(hr); }
            active = true;
            dropped = false;
            return S_OK;
        }
        HRESULT poll(Stamp expected,ID3D11Texture2D*& texture,bool wanted) {
            texture = nullptr;
            if (stopping || !active || reading || !stamp.matches(expected)) return E_INVALIDARG;
            dropped |= !wanted;
            const auto done = fence->GetCompletedValue();
            if (done == UINT64_MAX) return fail(DXGI_ERROR_DEVICE_REMOVED);
            if (done < signal) return E_PENDING;
            releaseInputs();
            HRESULT hr = S_FALSE;
            if (isNv()) hr = job.poll(stamp,texture,!dropped);
            else if (!warmup) {
                if (dropped || !amdSdk.ready(stamp.source,done)) {
                    hr = bridge.discard();
                    if (hr == S_OK) hr = S_FALSE;
                } else {
                    texture = bridge.acquire(stamp,true);
                    hr = texture ? S_OK : E_PENDING;
                }
            }
            if (hr == E_PENDING) {
                auto reason = receiver->GetDeviceRemovedReason();
                return FAILED(reason) ? fail(reason) : hr;
            }
            if (FAILED(hr)) return fail(hr);
            active = false;
            reading = hr == S_OK;
            returned = !reading && !warmup;
            return hr;
        }
        HRESULT finish() {
            if (!reading) return E_INVALIDARG;
            auto hr = isNv() ? job.finish() : bridge.finish();
            reading = false;
            if (FAILED(hr)) { poisoned = true; return fail(hr); }
            returned = true;
            return S_OK;
        }
        HRESULT stop() {
            stopping = true;
            if (reading) return E_PENDING;
            if (poisoned) return E_FAIL;
            if (needsSignal) {
                auto hr = queue->Signal(fence.Get(),signal);
                if (FAILED(hr)) return hr;
                needsSignal = false;
            }
            if (signal) {
                auto done = fence->GetCompletedValue();
                if (done == UINT64_MAX) return DXGI_ERROR_DEVICE_REMOVED;
                if (done < signal) return E_PENDING;
            }
            // A pair that D3D11 never acquired requires only the D3D12 fence.
            // An acquired or discarded one must also complete its return signal.
            if (returned && !bridge.reusable()) {
                const auto reason = receiver->GetDeviceRemovedReason();
                return FAILED(reason) ? reason : E_PENDING;
            }
            cmd.Reset();
            alloc.Reset();
            releaseInputs();
            if (owner) {
                nvidia::Result result{};
                api.closeAfterGpuIdle(owner,&result);
                owner = nullptr;
                if (result.status != nvidia::Status::ok) {
                    log.ngx = result;
                    poisoned = true;
                    return fail(E_FAIL);
                }
            } else if (initialized && !isNv()) {
                auto result = amdSdk.shutdown(signal);
                if (result != amd::Status::ok) {
                    saveAMD(result);
                    poisoned = true;
                    return fail(E_FAIL);
                }
            }
            initialized = false;
            return S_OK;
        }
    };
    std::unique_ptr<Core> core_;
    Diagnostics last_{};
public:
    Runtime() = default;
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
    ~Runtime() {
        if (!core_) return;
        // A forgotten lease cannot outlive this owner. Only this last-resort
        // destructor path drains synchronously. Normal shutdown never waits.
        if (core_->reading) core_->finish();
        const auto until = GetTickCount64()+2000;
        HRESULT hr;
        while ((hr = shutdown()) == E_PENDING && GetTickCount64() < until) Sleep(1);
        // Unproven idle or a partially failed provider teardown: never unload
        // its module, re-destroy its handles or free resources still in use.
        if (hr != S_OK) (void)core_.release();
    }
    HRESULT init(const Options& options) {
        if (core_) return DXGI_ERROR_INVALID_CALL;
        core_.reset(new (std::nothrow) Core{});
        if (!core_) return E_OUTOFMEMORY;
        HRESULT hr;
        try { hr = core_->initialize(options); }
        catch (const std::bad_alloc&) { hr = E_OUTOFMEMORY; }
        if (FAILED(hr)) {
            core_->fail(hr);
            (void)shutdown();
        }
        return hr;
    }
    const Diagnostics& diagnostics() const { return core_ ? core_->log : last_; }
    bool ready() const { return core_ && core_->ready(); }
    HRESULT submit(const Atlas& atlas,ID3D12Fence* inputsReady = nullptr,uint64_t value = 0) {
        return core_ ? core_->submit(atlas,inputsReady,value) : E_UNEXPECTED;
    }
    HRESULT poll(Stamp expected,ID3D11Texture2D*& texture,bool wanted = true) {
        texture = nullptr;
        return core_ ? core_->poll(expected,texture,wanted) : E_UNEXPECTED;
    }
    HRESULT finish() { return core_ ? core_->finish() : E_UNEXPECTED; }
    HRESULT shutdown() {
        if (!core_) return S_OK;
        const auto hr = core_->stop();
        if (hr == S_OK) {
            last_ = core_->log;
            core_.reset();
        }
        return hr;
    }
};
} // namespace rcvr::fg::engine
