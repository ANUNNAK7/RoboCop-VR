#pragma once
#include "../engine/runtime.hpp"
#include <bcrypt.h>
#include <wintrust.h>
#include <softpub.h>
#include <cwchar>
#include <cstring>

namespace rcvr::nvidia {

// For the standalone host only. This loads our NGX-linked DLSS-G adapter,
// never a Streamline stub, a game's plug-in or an alternative/mock ApiV1.
// One instance per process. Keep it alive until Runtime::shutdown() == S_OK.
class VerifiedDlssg {
    // The local MSVC build pin is a build-time input, never a command-line,
    // config or sidecar value. build.ps1 emits a new pin for each rebuild.
#ifdef RCVR_DLSSG_BRIDGE_SHA256
    static constexpr char bridgePin[] = RCVR_DLSSG_BRIDGE_SHA256;
#else
    static constexpr char bridgePin[] = "0E68F15D0CC057059FB0B16EDFB12E60DB4FEE0BD3E3D9ECBA91501C0F71577C";
#endif
    static constexpr char featurePin[] = "8D59D49B36410DD6B62FEF2503A5871D347415BD85D943FA0848563A95DD50C7";
    static_assert(sizeof(bridgePin) == 65 && sizeof(featurePin) == 65);
    static constexpr wchar_t bridgeName[] = L"rcvr-dlssg.dll";
    static constexpr wchar_t featureName[] = L"nvngx_dlssg.dll";
    static HRESULT lastError() {
        const auto error = GetLastError();
        return error ? HRESULT_FROM_WIN32(error) : E_FAIL;
    }
    struct Path {
        HANDLE file{INVALID_HANDLE_VALUE};
        wchar_t value[MAX_PATH]{};
        Path() = default;
        Path(const Path&) = delete;
        Path& operator=(const Path&) = delete;
        ~Path() { if (file != INVALID_HANDLE_VALUE) CloseHandle(file); }
        HRESULT lock(const wchar_t* supplied,const wchar_t* leaf = nullptr) {
            if (!supplied || file != INVALID_HANDLE_VALUE) return E_INVALIDARG;
            const auto len = std::wcslen(supplied);
            if (len < 4 || len >= MAX_PATH || supplied[1] != L':' || supplied[2] != L'\\' ||
                std::wcschr(supplied+2,L':') || std::wcschr(supplied,L'/') ||
                (leaf && std::wcscmp(std::wcsrchr(supplied,L'\\')+1,leaf))) return E_INVALIDARG;
            wchar_t root[]{supplied[0],L':',L'\\',0};
            if (GetDriveTypeW(root) != DRIVE_FIXED) return E_INVALIDARG;
            // Reject junctions, traversal, aliases and alternate data streams.
            std::wmemcpy(value,supplied,len+1);
            for (auto* p = value+3;;) {
                auto* end = std::wcschr(p,L'\\');
                if (end) *end = 0;
                if (!*p || !std::wcscmp(p,L".") || !std::wcscmp(p,L"..")) return E_INVALIDARG;
                const auto attr = GetFileAttributesW(value);
                if (attr == INVALID_FILE_ATTRIBUTES) return lastError();
                if ((attr & FILE_ATTRIBUTE_REPARSE_POINT) ||
                    bool(attr & FILE_ATTRIBUTE_DIRECTORY) != (end || !leaf)) return E_INVALIDARG;
                if (!end) break;
                *end = L'\\';
                p = end+1;
            }
            file = CreateFileW(value,leaf ? GENERIC_READ : FILE_READ_ATTRIBUTES,
                leaf ? FILE_SHARE_READ : FILE_SHARE_READ | FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,
                FILE_FLAG_OPEN_REPARSE_POINT | (leaf ? 0 : FILE_FLAG_BACKUP_SEMANTICS),nullptr);
            if (file == INVALID_HANDLE_VALUE) return lastError();
            wchar_t resolved[MAX_PATH+4]{};
            const auto size = GetFinalPathNameByHandleW(file,resolved,MAX_PATH+4,FILE_NAME_NORMALIZED);
            return size == len+4 && !std::wcsncmp(resolved,L"\\\\?\\",4) &&
                !std::wcscmp(resolved+4,value) ? S_OK : E_INVALIDARG;
        }
        HRESULT check(const char* expected,bool feature) {
            LARGE_INTEGER bytes{};
            if (!GetFileSizeEx(file,&bytes)) return lastError();
            if ((feature && bytes.QuadPart != 7506544) || bytes.QuadPart < 1 ||
                bytes.QuadPart > 16*1024*1024) return TRUST_E_BAD_DIGEST;
            struct Hash {
                BCRYPT_ALG_HANDLE alg{};
                BCRYPT_HASH_HANDLE hash{};
                ~Hash() {
                    if (hash) BCryptDestroyHash(hash);
                    if (alg) BCryptCloseAlgorithmProvider(alg,0);
                }
            } sha;
            if (BCryptOpenAlgorithmProvider(&sha.alg,BCRYPT_SHA256_ALGORITHM,nullptr,0) < 0 ||
                BCryptCreateHash(sha.alg,&sha.hash,nullptr,0,nullptr,0,0) < 0) return E_FAIL;
            UCHAR data[32768],digest[32];
            while (bytes.QuadPart > 0) {
                DWORD n{};
                if (!ReadFile(file,data,sizeof data,&n,nullptr)) return lastError();
                if (!n || BCryptHashData(sha.hash,data,n,0) < 0) return E_FAIL;
                bytes.QuadPart -= n;
            }
            if (BCryptFinishHash(sha.hash,digest,sizeof digest,0) < 0) return E_FAIL;
            constexpr char hex[] = "0123456789ABCDEF";
            for (unsigned i = 0; i != 32; ++i)
                if (hex[digest[i] >> 4] != expected[2*i] || hex[digest[i]&15] != expected[2*i+1])
                    return TRUST_E_BAD_DIGEST;
            if (!feature) return S_OK;
            // The exact release digest pins the NVIDIA publisher and build.
            // Also require a Windows-trusted Authenticode signature offline.
            if (!SetFilePointerEx(file,{},nullptr,FILE_BEGIN)) return lastError();
            WINTRUST_FILE_INFO item{};
            item.cbStruct = sizeof(item); item.pcwszFilePath = value; item.hFile = file;
            WINTRUST_DATA trust{};
            trust.cbStruct = sizeof(trust); trust.dwUIChoice = WTD_UI_NONE;
            trust.fdwRevocationChecks = WTD_REVOKE_NONE;
            trust.dwUnionChoice = WTD_CHOICE_FILE; trust.pFile = &item;
            trust.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
            trust.dwStateAction = WTD_STATEACTION_VERIFY;
            GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
            const auto background = static_cast<HWND>(INVALID_HANDLE_VALUE);
            const LONG result = WinVerifyTrust(background,&action,&trust);
            trust.dwStateAction = WTD_STATEACTION_CLOSE;
            WinVerifyTrust(background,&action,&trust);
            return result == ERROR_SUCCESS ? S_OK : TRUST_E_SUBJECT_NOT_TRUSTED;
        }
        bool matches(HMODULE module) const {
            wchar_t path[MAX_PATH]{};
            const auto n = module ? GetModuleFileNameW(module,path,MAX_PATH) : 0;
            return n && n < MAX_PATH && !std::wcscmp(value,path);
        }
    };
    struct Session {
        Path bridge,feature,folder,data;
        HMODULE module{};
        const ApiV1* verifiedApi{};
        char guid[37]{},version[96]{};
        ~Session() { if (module) FreeLibrary(module); }
        template<class T> bool own(T p) const {
            HMODULE source{};
            return p && GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,reinterpret_cast<LPCSTR>(p),&source)
                && source == module;
        }
        HRESULT load(const wchar_t* adapter,const wchar_t* vendor) {
            auto hr = bridge.lock(adapter,bridgeName);
            if (FAILED(hr)) return hr;
            if (FAILED(hr = feature.lock(vendor,featureName))) return hr;
            wchar_t dir[MAX_PATH]{};
            std::wmemcpy(dir,feature.value,MAX_PATH);
            *std::wcsrchr(dir,L'\\') = 0;
            if (FAILED(hr = folder.lock(dir))) return hr;
            if (FAILED(hr = bridge.check(bridgePin,false))) return hr;
            if (FAILED(hr = feature.check(featurePin,true))) return hr;
            if (GetModuleHandleW(bridgeName) || GetModuleHandleW(featureName))
                return HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
            module = LoadLibraryExW(bridge.value,nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (!module) return lastError();
            if (!bridge.matches(module)) return E_ACCESSDENIED;
            auto proc = GetProcAddress(module,"rcvrDlssgGetApiV1");
            if (!own(proc)) return E_NOINTERFACE;
            GetApiV1 query{};
            static_assert(sizeof(proc) == sizeof(query));
            std::memcpy(&query,&proc,sizeof(proc));
            const auto* api = query();
            if (!own(api) || !compatible(api) || !own(api->open) || !own(api->record) ||
                !own(api->acceptCompleted) || !own(api->reset) || !own(api->closeAfterGpuIdle))
                return E_NOINTERFACE;
            verifiedApi = api;
            return S_OK;
        }
    };
    std::unique_ptr<Session> live_;
public:
    VerifiedDlssg() = default;
    VerifiedDlssg(const VerifiedDlssg&) = delete;
    VerifiedDlssg& operator=(const VerifiedDlssg&) = delete;
    HRESULT load(const wchar_t* absoluteBridgeDll,const wchar_t* absoluteVendorDll) {
        if (live_) return DXGI_ERROR_INVALID_CALL;
        std::unique_ptr<Session> s(new (std::nothrow) Session{});
        if (!s) return E_OUTOFMEMORY;
        const auto hr = s->load(absoluteBridgeDll,absoluteVendorDll);
        if (hr == S_OK) live_ = std::move(s);
        return hr;
    }
    HRESULT configure(fg::engine::Options& out,const char* hostGuid,const char* hostVersion,
                      const wchar_t* absoluteDataDir,bool hdr,bool borrowApi = false) {
        if (!live_) return E_UNEXPECTED;
        auto& s = *live_;
        const auto& api = out.amdApi;
        if (out.module || out.nvidiaApi || api.create || api.destroy || api.query || api.configure || api.dispatch ||
            !hostGuid || std::strlen(hostGuid) != 36 || !hostVersion || !*hostVersion ||
            std::strlen(hostVersion) >= sizeof(s.version) || !absoluteDataDir ||
            !std::wcscmp(absoluteDataDir,s.folder.value)) return E_INVALIDARG;
        // StereoFg::open also validates the GUID before the first NGX call.
        auto hr = s.data.lock(absoluteDataDir);
        if (FAILED(hr)) return hr;
        std::memcpy(s.guid,hostGuid,sizeof(s.guid));
        std::memcpy(s.version,hostVersion,std::strlen(hostVersion)+1);
        out.provider = fg::engine::Provider::nvidia;
        // The replay harness accepts only a borrowed, already verified table.
        // Runtime independently pins the module owning all five functions.
        if (borrowApi) out.nvidiaApi = s.verifiedApi;
        else out.module = s.module;
        out.nvidiaConfig = {out.device,s.guid,s.version,s.data.value,s.folder.value};
        out.nvidiaConfig.hdr = hdr;
        return S_OK;
    }
    // NGX itself resolves the feature when Runtime::init runs. An SDK,
    // driver or OTA substitution is not evidence that the pinned file ran.
    // Require S_OK *after* successful init, else drain and stay on real eyes.
    HRESULT bound() const {
        if (!live_) return E_UNEXPECTED;
        HMODULE loaded{};
        if (!GetModuleHandleExW(0,featureName,&loaded)) return lastError();
        const bool same = live_->feature.matches(loaded);
        FreeLibrary(loaded);
        return same ? S_OK : E_ACCESSDENIED;
    }
};
} // namespace rcvr::nvidia
