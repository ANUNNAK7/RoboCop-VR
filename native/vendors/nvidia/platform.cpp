#include "platform.hpp"
#include <winver.h>
#include <cwchar>
#include <vector>
#include <string>

namespace rcvr::nvidia::detail {
namespace {
bool absoluteFolder(const wchar_t* name) {
    if (!name || !*name || name[1] != L':' || name[2] != L'\\') return false;
    const auto flags = GetFileAttributesW(name);
    return flags != INVALID_FILE_ATTRIBUTES && (flags & FILE_ATTRIBUTE_DIRECTORY);
}
bool belongsTo(ID3D12Device* device, ID3D12DeviceChild* object) {
    ID3D12Device* actual = nullptr;
    if (!object || FAILED(object->GetDevice(IID_PPV_ARGS(&actual))) || !actual) return false;
    const bool match = actual == device;
    actual->Release();
    return match;
}
}

bool compatibleRuntime(const Config& cfg) {
    // Conservative floor: SDK guide 310.7 documents independent VR views.
    // Version metadata is NOT a signature check. Only accept a trusted folder
    // from the owner, never search the current directory or load a game DLL.
    if (!absoluteFolder(cfg.trustedFeatureFolder) || !absoluteFolder(cfg.dataDirectory)) return false;
    std::wstring path(cfg.trustedFeatureFolder);
    if (path.back() != L'\\') path += L'\\';
    path += L"nvngx_dlssg.dll";
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    if (!size || size > 1024 * 1024) return false;
    std::vector<unsigned char> bytes(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, bytes.data())) return false;
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(bytes.data(), L"\\", reinterpret_cast<void**>(&info), &length)
        || length < sizeof(*info) || !info || info->dwSignature != VS_FFI_SIGNATURE
        || info->dwFileVersionMS < MAKELONG(7, 310)) return false;

    D3D12_FEATURE_DATA_FORMAT_SUPPORT format{cfg.colorFormat};
    return SUCCEEDED(cfg.device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &format, sizeof(format)))
        && (format.Support2 & D3D12_FORMAT_SUPPORT2_UAV_TYPED_STORE);
}

bool validList(ID3D12Device* device, ID3D12GraphicsCommandList* list) {
    return belongsTo(device, list) && list->GetType() == D3D12_COMMAND_LIST_TYPE_DIRECT;
}

bool describe(ID3D12Device* device, ID3D12Resource* resource, D3D12_RESOURCE_DESC& desc) {
    if (!belongsTo(device, resource)) return false;
    desc = resource->GetDesc();
    return true;
}
} // namespace rcvr::nvidia::detail
