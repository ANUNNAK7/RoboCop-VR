#pragma once
#include "dlssg.hpp"

// Bound to D3D12 for production and to inert metadata for the CPU tests.
namespace rcvr::nvidia::detail {
bool compatibleRuntime(const Config&);
bool validList(ID3D12Device*, ID3D12GraphicsCommandList*);
bool describe(ID3D12Device*, ID3D12Resource*, D3D12_RESOURCE_DESC&);
} // namespace rcvr::nvidia::detail
