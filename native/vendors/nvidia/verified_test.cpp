#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifdef RCVR_TEST_REJECT_PIN
#define RCVR_DLSSG_BRIDGE_SHA256 "0000000000000000000000000000000000000000000000000000000000000000"
#endif
#include "verified.hpp"
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::printf("check failed on line %d\n",__LINE__); return 1; } } while (false)
int wmain(int argc,wchar_t** argv) {
    using namespace rcvr;
    CHECK(argc == 4);
    auto* bridge = argv[1];
    auto* vendor = argv[2];
    auto* data = argv[3];
    auto empty = [] { return !GetModuleHandleW(L"nvngx_dlssg.dll") && !GetModuleHandleW(L"rcvr-dlssg.dll"); };
    CHECK(empty());
    {
        nvidia::VerifiedDlssg loader;
        CHECK(loader.bound() == E_UNEXPECTED);
        CHECK(loader.load(L"rcvr-dlssg.dll",vendor) == E_INVALIDARG);
        CHECK(loader.load(bridge,L"..\\release\\nvngx_dlssg.dll") == E_INVALIDARG);
        CHECK(loader.load(bridge,bridge) == E_INVALIDARG);
        CHECK(loader.load(vendor,bridge) == E_INVALIDARG);
        CHECK(loader.load(bridge,L"\\\\not-local\\test\\nvngx_dlssg.dll") == E_INVALIDARG);
        std::wstring alias(vendor);
        alias.insert(alias.rfind(L'\\')+1,L".\\");
        CHECK(loader.load(bridge,alias.c_str()) == E_INVALIDARG);
        CHECK(empty());
        const auto hr = loader.load(bridge,vendor);
        std::printf("adapter inspection %08lx\n",static_cast<unsigned long>(hr));
#ifdef RCVR_TEST_REJECT_PIN
        (void)data;
        CHECK(hr == TRUST_E_BAD_DIGEST && empty());
        std::puts("PASS: incorrect bridge digest rejected before loading");
#else
        CHECK(hr == S_OK && GetModuleHandleW(L"rcvr-dlssg.dll"));
        CHECK(loader.load(bridge,vendor) == DXGI_ERROR_INVALID_CALL);
        nvidia::VerifiedDlssg other;
        CHECK(other.load(bridge,vendor) == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS));
        CHECK(!GetModuleHandleW(L"nvngx_dlssg.dll") && FAILED(loader.bound()));

        fg::engine::Options o{};
        // Isolated CPU fixture ID. No adapter/device and no NGX entry point.
        constexpr auto fixture = "b9d1c00c-08c7-4a56-a7bd-776edfbdb02c";
        nvidia::ApiV1 fake{};
        o.nvidiaApi = &fake;
        CHECK(loader.configure(o,fixture,"CPU",data,false) == E_INVALIDARG);
        o.nvidiaApi = nullptr;
        CHECK(loader.configure(o,fixture,"CPU",L"relative",false) == E_INVALIDARG);
        CHECK(loader.configure(o,fixture,"CPU",data,true) == S_OK);
        CHECK(o.provider == fg::engine::Provider::nvidia && !o.nvidiaApi && o.module &&
            o.module == GetModuleHandleW(L"rcvr-dlssg.dll") && o.nvidiaConfig.hdr);
        CHECK(!std::wcscmp(o.nvidiaConfig.dataDirectory,data) &&
            std::wstring(o.nvidiaConfig.trustedFeatureFolder)+L"\\nvngx_dlssg.dll" == vendor);
        CHECK(!GetModuleHandleW(L"nvngx_dlssg.dll") && FAILED(loader.bound()));
        std::puts("PASS: both SHA-256 pins, offline Authenticode, real bridge ABI, host options, mock refusal");
#endif
    }
    CHECK(empty());
    return 0;
}
