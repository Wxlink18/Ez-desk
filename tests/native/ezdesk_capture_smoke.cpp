#include "ezdesk/capture/desktop_duplication_capture.hpp"
#include "ezdesk/capture/display.hpp"

#include <d3d11.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <vector>

namespace
{

using ezdesk::capture::CaptureStatus;

bool is_environment_limit(const CaptureStatus status) noexcept
{
    return status == CaptureStatus::not_supported || status == CaptureStatus::access_denied ||
           status == CaptureStatus::device_busy;
}

bool read_texture_checksum(ID3D11Texture2D* const texture, std::uint64_t& checksum) noexcept
{
    using Microsoft::WRL::ComPtr;

    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    if (description.Format != DXGI_FORMAT_B8G8R8A8_UNORM)
    {
        return false;
    }

    ComPtr<ID3D11Device> device;
    texture->GetDevice(device.ReleaseAndGetAddressOf());
    if (!device)
    {
        return false;
    }

    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(context.ReleaseAndGetAddressOf());

    auto staging_description = description;
    staging_description.Usage = D3D11_USAGE_STAGING;
    staging_description.BindFlags = 0;
    staging_description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    staging_description.MiscFlags = 0;

    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&staging_description, nullptr, staging.ReleaseAndGetAddressOf())))
    {
        return false;
    }

    context->CopyResource(staging.Get(), texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
    {
        return false;
    }

    // 仅测试路径执行 GPU→CPU 回读；正式媒体管线会直接消费 GPU Texture，避免这次拷贝。
    constexpr std::uint64_t fnv_offset = 14695981039346656037ULL;
    constexpr std::uint64_t fnv_prime = 1099511628211ULL;
    checksum = fnv_offset;
    const auto bytes_per_row = static_cast<std::size_t>(description.Width) * 4;
    for (std::uint32_t row = 0; row < description.Height; ++row)
    {
        const auto* const bytes = static_cast<const std::uint8_t*>(mapped.pData) +
                                  static_cast<std::size_t>(mapped.RowPitch) * row;
        for (std::size_t column = 0; column < bytes_per_row; ++column)
        {
            checksum ^= bytes[column];
            checksum *= fnv_prime;
        }
    }

    context->Unmap(staging.Get(), 0);
    return true;
}

} // namespace

int main()
{
    std::vector<ezdesk::capture::DisplayInfo> displays;
    const auto enumerate_status = ezdesk::capture::enumerate_displays(displays);
    if (!ezdesk::capture::succeeded(enumerate_status))
    {
        std::cerr << "Display enumeration failed with status " << static_cast<unsigned>(enumerate_status) << '\n';
        return EXIT_FAILURE;
    }
    if (displays.empty())
    {
        std::cout << "SKIP: no active desktop output is available.\n";
        return 77;
    }

    const auto& display = displays.front();
    std::cout << "Testing " << display.device_name << " on " << display.adapter_name << " (" << display.width << 'x'
              << display.height << ")\n";

    std::unique_ptr<ezdesk::capture::DesktopDuplicationCapture> capture;
    auto create_status = ezdesk::capture::DesktopDuplicationCapture::create(display.display_index, capture);
    if (is_environment_limit(create_status))
    {
        std::cout << "SKIP: desktop duplication is unavailable in this session (status "
                  << static_cast<unsigned>(create_status) << ").\n";
        return 77;
    }
    if (!ezdesk::capture::succeeded(create_status) || !capture)
    {
        std::cerr << "Capture creation failed with status " << static_cast<unsigned>(create_status) << '\n';
        return EXIT_FAILURE;
    }

    for (int attempt = 0; attempt < 20; ++attempt)
    {
        ezdesk::capture::CapturedFrame frame;
        const auto status = capture->acquire_next_frame(250, frame);
        if (status == CaptureStatus::timeout)
        {
            continue;
        }
        if (status == CaptureStatus::access_lost)
        {
            capture.reset();
            create_status = ezdesk::capture::DesktopDuplicationCapture::create(display.display_index, capture);
            if (!ezdesk::capture::succeeded(create_status))
            {
                std::cerr << "Capture recreation failed with status " << static_cast<unsigned>(create_status) << '\n';
                return EXIT_FAILURE;
            }
            continue;
        }
        if (!ezdesk::capture::succeeded(status))
        {
            std::cerr << "Frame acquisition failed with status " << static_cast<unsigned>(status) << '\n';
            return EXIT_FAILURE;
        }

        const auto& metadata = frame.metadata();
        if (!frame || frame.texture() == nullptr || metadata.width == 0 || metadata.height == 0 ||
            metadata.qpc_frequency <= 0 || metadata.sequence == 0)
        {
            std::cerr << "Captured frame metadata is invalid.\n";
            return EXIT_FAILURE;
        }

        std::uint64_t checksum = 0;
        if (!read_texture_checksum(frame.texture(), checksum) || checksum == 0)
        {
            std::cerr << "Captured texture could not be read back.\n";
            return EXIT_FAILURE;
        }

        // 帧内部持有共享采集状态；即使 Session 先销毁，帧析构仍能安全归还 DXGI 租约。
        capture.reset();
        if (frame.texture() == nullptr)
        {
            std::cerr << "Frame lease became invalid after session destruction.\n";
            return EXIT_FAILURE;
        }

        std::cout << "Desktop duplication smoke test passed: frame " << metadata.sequence << ", " << metadata.width
                  << 'x' << metadata.height << ", dirty=" << metadata.dirty_rect_count
                  << ", move=" << metadata.move_rect_count << ", checksum=" << checksum << ".\n";
        return EXIT_SUCCESS;
    }

    std::cout << "SKIP: no desktop update arrived during the test window.\n";
    return 77;
}
