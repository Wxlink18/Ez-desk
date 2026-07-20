#include "ezdesk/capture/display.hpp"

#include "dxgi_display.hpp"

#include <Windows.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace ezdesk::capture::detail
{
namespace
{

std::string to_utf8(const std::wstring_view value)
{
    if (value.empty())
    {
        return {};
    }

    const auto length = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        nullptr,
        0,
        nullptr,
        nullptr);
    if (length <= 0)
    {
        return {};
    }

    std::string result(static_cast<std::size_t>(length), '\0');
    const auto written = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        value.data(),
        static_cast<int>(value.size()),
        result.data(),
        length,
        nullptr,
        nullptr);
    if (written != length)
    {
        return {};
    }

    return result;
}

std::wstring_view null_terminated_view(const wchar_t* const value, const std::size_t capacity) noexcept
{
    std::size_t length = 0;
    while (length < capacity && value[length] != L'\0')
    {
        ++length;
    }

    return {value, length};
}

DisplayRotation to_display_rotation(const DXGI_MODE_ROTATION rotation) noexcept
{
    switch (rotation)
    {
    case DXGI_MODE_ROTATION_IDENTITY:
        return DisplayRotation::identity;
    case DXGI_MODE_ROTATION_ROTATE90:
        return DisplayRotation::rotate90;
    case DXGI_MODE_ROTATION_ROTATE180:
        return DisplayRotation::rotate180;
    case DXGI_MODE_ROTATION_ROTATE270:
        return DisplayRotation::rotate270;
    default:
        return DisplayRotation::unspecified;
    }
}

std::uint64_t pack_luid(const LUID luid) noexcept
{
    const auto high = static_cast<std::uint64_t>(static_cast<std::uint32_t>(luid.HighPart));
    return (high << 32U) | luid.LowPart;
}

} // namespace

CaptureStatus status_from_dxgi_error(const long result) noexcept
{
    const auto error = static_cast<HRESULT>(result);
    if (error == DXGI_ERROR_WAIT_TIMEOUT)
    {
        return CaptureStatus::timeout;
    }
    if (error == DXGI_ERROR_ACCESS_LOST)
    {
        return CaptureStatus::access_lost;
    }
    if (error == DXGI_ERROR_NOT_CURRENTLY_AVAILABLE)
    {
        return CaptureStatus::device_busy;
    }
    if (error == DXGI_ERROR_UNSUPPORTED)
    {
        return CaptureStatus::not_supported;
    }
    if (error == E_ACCESSDENIED)
    {
        return CaptureStatus::access_denied;
    }
    if (error == E_INVALIDARG)
    {
        return CaptureStatus::invalid_argument;
    }

    return CaptureStatus::gpu_failure;
}

CaptureStatus enumerate_native_displays(std::vector<NativeDisplay>& displays) noexcept
{
    displays.clear();

    try
    {
        Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
        const auto factory_result = CreateDXGIFactory1(IID_PPV_ARGS(factory.ReleaseAndGetAddressOf()));
        if (FAILED(factory_result))
        {
            return status_from_dxgi_error(factory_result);
        }

        for (UINT adapter_index = 0;; ++adapter_index)
        {
            Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
            const auto adapter_result = factory->EnumAdapters1(adapter_index, adapter.ReleaseAndGetAddressOf());
            if (adapter_result == DXGI_ERROR_NOT_FOUND)
            {
                break;
            }
            if (FAILED(adapter_result))
            {
                return status_from_dxgi_error(adapter_result);
            }

            DXGI_ADAPTER_DESC1 adapter_description{};
            if (FAILED(adapter->GetDesc1(&adapter_description)))
            {
                continue;
            }

            for (UINT output_index = 0;; ++output_index)
            {
                Microsoft::WRL::ComPtr<IDXGIOutput> output;
                const auto output_result = adapter->EnumOutputs(output_index, output.ReleaseAndGetAddressOf());
                if (output_result == DXGI_ERROR_NOT_FOUND)
                {
                    break;
                }
                if (FAILED(output_result))
                {
                    return status_from_dxgi_error(output_result);
                }

                DXGI_OUTPUT_DESC output_description{};
                if (FAILED(output->GetDesc(&output_description)) || output_description.AttachedToDesktop == FALSE)
                {
                    continue;
                }

                Microsoft::WRL::ComPtr<IDXGIOutput1> output1;
                if (FAILED(output.As(&output1)))
                {
                    continue;
                }

                const auto left = output_description.DesktopCoordinates.left;
                const auto top = output_description.DesktopCoordinates.top;
                const auto right = output_description.DesktopCoordinates.right;
                const auto bottom = output_description.DesktopCoordinates.bottom;

                NativeDisplay display{};
                display.info.display_index = static_cast<std::uint32_t>(displays.size());
                display.info.adapter_luid = pack_luid(adapter_description.AdapterLuid);
                display.info.output_index = output_index;
                display.info.device_name = to_utf8(null_terminated_view(output_description.DeviceName, 32));
                display.info.adapter_name = to_utf8(null_terminated_view(adapter_description.Description, 128));
                display.info.desktop_left = left;
                display.info.desktop_top = top;
                display.info.desktop_right = right;
                display.info.desktop_bottom = bottom;
                display.info.width = static_cast<std::uint32_t>(right - left);
                display.info.height = static_cast<std::uint32_t>(bottom - top);
                display.info.rotation = to_display_rotation(output_description.Rotation);
                display.info.attached_to_desktop = true;
                display.adapter = adapter;
                display.output = output1;
                displays.push_back(std::move(display));
            }
        }

        return CaptureStatus::ok;
    }
    catch (...)
    {
        displays.clear();
        return CaptureStatus::internal_error;
    }
}

} // namespace ezdesk::capture::detail

namespace ezdesk::capture
{

CaptureStatus enumerate_displays(std::vector<DisplayInfo>& displays) noexcept
{
    std::vector<detail::NativeDisplay> native_displays;
    const auto status = detail::enumerate_native_displays(native_displays);
    if (!succeeded(status))
    {
        displays.clear();
        return status;
    }

    try
    {
        displays.clear();
        displays.reserve(native_displays.size());
        for (auto& display : native_displays)
        {
            displays.push_back(std::move(display.info));
        }
        return CaptureStatus::ok;
    }
    catch (...)
    {
        displays.clear();
        return CaptureStatus::internal_error;
    }
}

} // namespace ezdesk::capture

