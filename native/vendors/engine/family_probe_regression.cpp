// Execute the unchanged XR fixture with the project's Windows SDK too.
#include "../../host/common.hpp"
#ifdef _MSC_VER
#include <d3d12.h>
#undef small
#endif
#include "xr_host_test.cpp"
