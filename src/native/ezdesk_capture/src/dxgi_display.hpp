#pragma once

#include "ezdesk/capture/capture_status.hpp"
#include "ezdesk/capture/display.hpp"

#include <dxgi1_2.h>
#include <wrl/client.h>

#include <vector>

namespace ezdesk::capture::detail
{

struct NativeDisplay final
{
    DisplayInfo info;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
    Microsoft::WRL::ComPtr<IDXGIOutput1> output;
};

[[nodiscard]] CaptureStatus enumerate_native_displays(std::vector<NativeDisplay>& displays) noexcept;
[[nodiscard]] CaptureStatus status_from_dxgi_error(long result) noexcept;

} // namespace ezdesk::capture::detail

