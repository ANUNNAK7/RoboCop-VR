#pragma once
#include <windows.h>
#include <d3d11.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>
#include <stdio.h>

extern "C" HRESULT WINAPI CreateDirect3D11DeviceFromDXGIDevice(IDXGIDevice*, IInspectable**);

namespace rcvr {
namespace wgc {
// WinRT ABI prefixes used by this adapter. MinGW ships IInspectable and WRL,
// but no Windows.Graphics.Capture projection. See docs/NATIVE-COMPAT.md.
using Microsoft::WRL::ComPtr;
struct Size { INT32 width, height; };
static_assert(sizeof(Size) == 8);
struct Closable : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Close() = 0;
};
struct ItemInterop : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE CreateForWindow(HWND, REFIID, void**) = 0;
};
struct Item : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_DisplayName(HSTRING*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_Size(Size*) = 0;
};
struct Session : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE StartCapture() = 0;
};
struct Session2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_IsCursorCaptureEnabled(BOOLEAN*) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_IsCursorCaptureEnabled(BOOLEAN) = 0;
};
inline constexpr GUID session2Id{0x2c39ae40,0x7d2e,0x5044,{0x80,0x4e,0x8b,0x67,0x99,0xd4,0xcf,0x9e}};
struct Frame : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_Surface(IInspectable**) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_SystemRelativeTime(INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE get_ContentSize(Size*) = 0;
};
struct SurfaceAccess : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetInterface(REFIID, void**) = 0;
};
struct Pool : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE Recreate(IInspectable*, INT32, INT32, Size) = 0;
    virtual HRESULT STDMETHODCALLTYPE TryGetNextFrame(Frame**) = 0;
    virtual HRESULT STDMETHODCALLTYPE add_FrameArrived(IUnknown*, INT64*) = 0;
    virtual HRESULT STDMETHODCALLTYPE remove_FrameArrived(INT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE CreateCaptureSession(Item*, Session**) = 0;
};
struct PoolStatics2 : IInspectable {
    virtual HRESULT STDMETHODCALLTYPE CreateFreeThreaded(IInspectable*, INT32, INT32, Size, Pool**) = 0;
};

inline constexpr GUID interopId{0x3628e81b,0x3cac,0x4c60,{0xb7,0xf4,0x23,0xce,0x0e,0x0c,0x33,0x56}};
inline constexpr GUID itemId{0x79c3f95b,0x31f7,0x4ec2,{0xa4,0x64,0x63,0x2e,0xf5,0xd3,0x07,0x60}};
inline constexpr GUID poolId{0x589b103f,0x6bbc,0x5df5,{0xa9,0x91,0x02,0xe2,0x8b,0x3b,0x66,0xd5}};
inline constexpr GUID deviceId{0xa37624ab,0x8d5f,0x4650,{0x9d,0x3e,0x9e,0xae,0x3d,0x9b,0xc6,0x70}};
inline constexpr GUID accessId{0xa9b3d012,0x3df2,0x4ee3,{0xb8,0xd1,0x86,0x95,0xf4,0x57,0xd3,0xc1}};
inline constexpr GUID closeId{0x30d5a829,0x7fa4,0x4026,{0x83,0xbb,0xd7,0x5b,0xae,0x4e,0xa9,0x9e}};

template<class T> void** out(ComPtr<T>& ptr) noexcept {
    return reinterpret_cast<void**>(ptr.ReleaseAndGetAddressOf());
}
template<class T, size_t N>
HRESULT factory(const wchar_t (&name)[N], REFIID iid, ComPtr<T>& ptr) noexcept {
    HSTRING_HEADER header{};
    HSTRING text{};
    HRESULT hr = WindowsCreateStringReference(name, N - 1, &header, &text);
    return FAILED(hr) ? hr : RoGetActivationFactory(text, iid, out(ptr));
}
template<class T> void close(ComPtr<T>& ptr) noexcept {
    if (!ptr.Get()) return;
    ComPtr<Closable> closer;
    if (SUCCEEDED(ptr->QueryInterface(closeId, out(closer)))) closer->Close();
    ptr.Reset();
}
inline DWORD owner(HWND hwnd) noexcept {
    DWORD pid = 0;
    if (hwnd) GetWindowThreadProcessId(hwnd, &pid);
    return pid;
}

// WGC can finish an internal wait callback AFTER its last Close(). On
// affected Windows builds the last RoUninitialize may already have unmapped
// GraphicsCapture.dll by then. Keep only the system implementation mapped
// for the host process lifetime, not a session or COM apartment. No search
// path, extra library load, global setting, sleeps or per-frame work.
// https://github.com/robmikh/Win32CaptureSample/issues/99
inline HRESULT keepRuntimeMapped() noexcept {
    wchar_t path[MAX_PATH]{};
    constexpr wchar_t suffix[]=L"\\GraphicsCapture.dll";
    const UINT n=GetSystemDirectoryW(path,MAX_PATH);
    if (!n) return HRESULT_FROM_WIN32(GetLastError());
    if (n>MAX_PATH-sizeof(suffix)/sizeof(*suffix))
        return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    CopyMemory(path+n,suffix,sizeof(suffix));
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN,path,&module))
        return HRESULT_FROM_WIN32(GetLastError());
    return S_OK;
}
} // namespace wgc

// Single-thread ownership. The caller verifies the exact shipping executable
// before start(). No monitor fallback, picker, capture files or CPU readback.
class Capture {
public:
    Capture() = default;
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;
    ~Capture() { stop(); }

    bool start(HWND hwnd, ID3D11Device* device) noexcept {
        stop();
        error_[0] = 0;
        if (!device || !hwnd || hwnd == GetDesktopWindow() || hwnd == GetShellWindow() ||
            GetAncestor(hwnd, GA_ROOT) != hwnd || !(pid_ = wgc::owner(hwnd)))
            return check(E_INVALIDARG, "Invalid capture source");
        HRESULT hr = RoInitialize(RO_INIT_MULTITHREADED);
        if (hr == RPC_E_CHANGED_MODE) hr = RoInitialize(RO_INIT_SINGLETHREADED);
        if (!check(hr, "RoInitialize")) return false;
        initialized_ = true;
        hwnd_ = hwnd;
        if (open(device)) return true;
        stop();
        return false;
    }

    // Borrowed until the next poll(), stop() or start(). Release any derived
    // views before then. No frame ready or a resize gives nullptr and no error.
    ID3D11Texture2D* poll() noexcept {
        if (!session_.Get()) return nullptr;
        texture_.Reset();
        wgc::close(frame_);
        if (!next()) stop();
        return texture_.Get();
    }

    const char* error() const noexcept { return error_; }

    // Drop the desktop pointer from stereo only. A pointer captured in
    // the packed frame would appear in just one eye. This option affects
    // only this WGC session, never the desktop or other apps.
    void cursor(bool enabled) noexcept {
        if(!session_.Get()||cursorEnabled_==enabled)return;
        cursorEnabled_=enabled;
        wgc::ComPtr<wgc::Session2> options;
        if(SUCCEEDED(session_->QueryInterface(wgc::session2Id,
            reinterpret_cast<void**>(options.GetAddressOf()))))
            options->put_IsCursorCaptureEnabled(enabled?TRUE:FALSE);
    }

    void stop() noexcept {
        texture_.Reset();
        wgc::close(frame_);
        wgc::close(session_);
        cursorEnabled_=true;
        wgc::close(pool_);
        item_.Reset();
        device_.Reset();
        if (initialized_) RoUninitialize();
        initialized_ = false;
        hwnd_ = nullptr;
        pid_ = 0;
        size_ = {};
    }

private:
    static constexpr INT32 format = DXGI_FORMAT_B8G8R8A8_UNORM;
    static constexpr INT32 buffers = 2;
    bool initialized_ = false;
    bool cursorEnabled_ = true;
    HWND hwnd_ = nullptr;
    DWORD pid_ = 0;
    char error_[128]{};
    wgc::Size size_{};
    wgc::ComPtr<wgc::Item> item_;
    wgc::ComPtr<IInspectable> device_;
    wgc::ComPtr<wgc::Pool> pool_;
    wgc::ComPtr<wgc::Session> session_;
    wgc::ComPtr<wgc::Frame> frame_;
    wgc::ComPtr<ID3D11Texture2D> texture_;

    bool check(HRESULT hr, const char* what) noexcept {
        if (SUCCEEDED(hr)) return true;
        snprintf(error_, sizeof(error_), "%s (0x%08lX)", what, static_cast<unsigned long>(hr));
        return false;
    }
    bool sameWindow() noexcept {
        return wgc::owner(hwnd_) == pid_ || check(E_HANDLE, "Capture window closed");
    }

    bool open(ID3D11Device* device) noexcept {
        using namespace wgc;
        ComPtr<ItemInterop> source;
        ComPtr<PoolStatics2> pools;
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IInspectable> wrapped;
        if (!check(factory(L"Windows.Graphics.Capture.GraphicsCaptureItem", interopId, source), "CaptureItem factory") ||
            !check(keepRuntimeMapped(), "WGC runtime lifetime") ||
            !check(source->CreateForWindow(hwnd_, itemId, out(item_)), "CreateForWindow") || !sameWindow() ||
            !check(item_->get_Size(&size_), "Window size")) return false;
        if (size_.width <= 0 || size_.height <= 0)
            return check(E_INVALIDARG, "Empty window, restore before capture");
        return check(device->QueryInterface(__uuidof(IDXGIDevice), out(dxgi)), "IDXGIDevice") &&
            check(CreateDirect3D11DeviceFromDXGIDevice(dxgi.Get(), &wrapped), "Wrap D3D11 device") &&
            check(wrapped->QueryInterface(deviceId, out(device_)), "IDirect3DDevice") &&
            check(factory(L"Windows.Graphics.Capture.Direct3D11CaptureFramePool", poolId, pools), "FramePool factory") &&
            check(pools->CreateFreeThreaded(device_.Get(), format, buffers, size_, &pool_), "CreateFreeThreaded") &&
            check(pool_->CreateCaptureSession(item_.Get(), &session_), "CreateCaptureSession") &&
            check(session_->StartCapture(), "StartCapture");
    }

    bool next() noexcept {
        using namespace wgc;
        if (!sameWindow()) return false;
        // Bound latency and work even if capture runs faster than the headset.
        for (int i = 0; i < buffers; ++i) {
            ComPtr<wgc::Frame> candidate;
            if (!check(pool_->TryGetNextFrame(&candidate), "TryGetNextFrame")) return false;
            if (!candidate.Get()) break;
            close(frame_);
            frame_.Swap(candidate);
        }
        if (!frame_.Get()) return true;

        Size size{};
        if (!check(frame_->get_ContentSize(&size), "ContentSize")) return false;
        if (size.width != size_.width || size.height != size_.height) {
            close(frame_);
            if (size.width <= 0 || size.height <= 0) return true;
            if (!check(pool_->Recreate(device_.Get(), format, buffers, size), "FramePool resize")) return false;
            size_ = size;
            return true;
        }
        ComPtr<IInspectable> surface;
        ComPtr<SurfaceAccess> access;
        return check(frame_->get_Surface(&surface), "Frame surface") &&
            check(surface->QueryInterface(accessId, out(access)), "DXGI surface") &&
            check(access->GetInterface(__uuidof(ID3D11Texture2D), out(texture_)), "D3D11 texture");
    }
};
} // namespace rcvr
