#include "ezdesk/capture/desktop_duplication_capture.hpp"
#include "ezdesk/capture/display.hpp"
#include "ezdesk/media/codec_catalog.hpp"
#include "ezdesk/media/d3d11_color_converter.hpp"
#include "ezdesk/media/d3d11_video_renderer.hpp"
#include "ezdesk/media/h264_codec.hpp"
#include "ezdesk/media/video_encoder.hpp"

#include <Windows.h>
#include <d3d11.h>
#include <wrl/client.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace
{

class ComApartment final
{
public:
    ComApartment() noexcept
        : result_(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
    {
    }

    ~ComApartment()
    {
        if (SUCCEEDED(result_))
        {
            CoUninitialize();
        }
    }

    [[nodiscard]] bool ready() const noexcept
    {
        return SUCCEEDED(result_);
    }

private:
    HRESULT result_;
};

class ProbeWindow final
{
public:
    ~ProbeWindow()
    {
        if (window_ != nullptr)
        {
            DestroyWindow(window_);
        }
        if (atom_ != 0)
        {
            UnregisterClassW(class_name, instance_);
        }
    }

    [[nodiscard]] bool create(const std::uint32_t width, const std::uint32_t height) noexcept
    {
        instance_ = GetModuleHandleW(nullptr);
        WNDCLASSW window_class{};
        window_class.lpfnWndProc = DefWindowProcW;
        window_class.hInstance = instance_;
        window_class.lpszClassName = class_name;
        atom_ = RegisterClassW(&window_class);
        if (atom_ == 0)
        {
            return false;
        }

        // 探针使用隐藏窗口验证真实 Flip SwapChain；正式 Controller 会提供可见宿主 HWND。
        window_ = CreateWindowExW(
            0,
            class_name,
            L"EzDesk Media Probe",
            WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            static_cast<int>(width),
            static_cast<int>(height),
            nullptr,
            nullptr,
            instance_,
            nullptr);
        return window_ != nullptr;
    }

    [[nodiscard]] HWND handle() const noexcept
    {
        return window_;
    }

private:
    static constexpr wchar_t class_name[] = L"EzDeskMediaProbeWindow";
    HINSTANCE instance_{};
    ATOM atom_{};
    HWND window_{};
};

bool parse_display_index(const int argument_count, char** const arguments, std::uint32_t& display_index) noexcept
{
    if (argument_count == 1)
    {
        return true;
    }
    if (argument_count != 3 || std::string_view{arguments[1]} != "--display")
    {
        return false;
    }

    const std::string_view value{arguments[2]};
    const auto result = std::from_chars(value.data(), value.data() + value.size(), display_index);
    return result.ec == std::errc{} && result.ptr == value.data() + value.size();
}

bool is_environment_limit(const ezdesk::capture::CaptureStatus status) noexcept
{
    return status == ezdesk::capture::CaptureStatus::not_supported ||
           status == ezdesk::capture::CaptureStatus::access_denied ||
           status == ezdesk::capture::CaptureStatus::device_busy;
}

bool read_nv12_checksums(
    ID3D11Texture2D* const texture,
    const std::uint32_t subresource_index,
    std::uint64_t& luma_checksum,
    std::uint64_t& chroma_checksum) noexcept
{
    using Microsoft::WRL::ComPtr;

    D3D11_TEXTURE2D_DESC description{};
    texture->GetDesc(&description);
    if (description.Format != DXGI_FORMAT_NV12 || description.Width == 0 || description.Height == 0)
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
    staging_description.MipLevels = 1;
    staging_description.ArraySize = 1;
    staging_description.Usage = D3D11_USAGE_STAGING;
    staging_description.BindFlags = 0;
    staging_description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    staging_description.MiscFlags = 0;

    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&staging_description, nullptr, staging.ReleaseAndGetAddressOf())))
    {
        return false;
    }

    context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, texture, subresource_index, nullptr);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
    {
        return false;
    }

    constexpr std::uint64_t fnv_offset = 14695981039346656037ULL;
    constexpr std::uint64_t fnv_prime = 1099511628211ULL;
    luma_checksum = fnv_offset;
    chroma_checksum = fnv_offset;

    const auto* const data = static_cast<const std::uint8_t*>(mapped.pData);
    for (std::uint32_t row = 0; row < description.Height; ++row)
    {
        const auto* const row_data = data + static_cast<std::size_t>(mapped.RowPitch) * row;
        for (std::uint32_t column = 0; column < description.Width; ++column)
        {
            luma_checksum ^= row_data[column];
            luma_checksum *= fnv_prime;
        }
    }

    const auto* const chroma = data + static_cast<std::size_t>(mapped.RowPitch) * description.Height;
    for (std::uint32_t row = 0; row < description.Height / 2; ++row)
    {
        const auto* const row_data = chroma + static_cast<std::size_t>(mapped.RowPitch) * row;
        for (std::uint32_t column = 0; column < description.Width; ++column)
        {
            chroma_checksum ^= row_data[column];
            chroma_checksum *= fnv_prime;
        }
    }

    context->Unmap(staging.Get(), 0);
    return true;
}

void print_codecs(const char* const label, const std::vector<ezdesk::media::CodecDescriptor>& codecs)
{
    std::cout << label << " (" << codecs.size() << "):\n";
    for (const auto& codec : codecs)
    {
        std::cout << "  - " << codec.name << ", hardware=" << (codec.hardware ? "yes" : "no")
                  << ", async=" << (codec.asynchronous ? "yes" : "no") << ", clsid=" << codec.class_id << '\n';
    }
}

} // namespace

int main(const int argument_count, char** const arguments)
{
    std::uint32_t display_index = 0;
    if (!parse_display_index(argument_count, arguments, display_index))
    {
        std::cerr << "Usage: ezdesk_media_probe [--display N]\n";
        return EXIT_FAILURE;
    }

    ComApartment apartment;
    if (!apartment.ready())
    {
        std::cerr << "COM initialization failed.\n";
        return EXIT_FAILURE;
    }

    std::vector<ezdesk::media::CodecDescriptor> encoders;
    std::vector<ezdesk::media::CodecDescriptor> decoders;
    const auto encoder_status = ezdesk::media::enumerate_codecs(ezdesk::media::CodecKind::h264_encoder, encoders);
    const auto decoder_status = ezdesk::media::enumerate_codecs(ezdesk::media::CodecKind::h264_decoder, decoders);
    print_codecs("H.264 encoders", encoders);
    print_codecs("H.264 decoders", decoders);
    if (!ezdesk::media::succeeded(encoder_status) || !ezdesk::media::succeeded(decoder_status))
    {
        std::cout << "SKIP: required Media Foundation H.264 codecs are unavailable (encoder="
                  << ezdesk::media::media_status_name(encoder_status)
                  << ", decoder=" << ezdesk::media::media_status_name(decoder_status) << ").\n";
        return 77;
    }

    std::vector<ezdesk::capture::DisplayInfo> displays;
    const auto enumerate_status = ezdesk::capture::enumerate_displays(displays);
    if (!ezdesk::capture::succeeded(enumerate_status) || display_index >= displays.size())
    {
        std::cout << "SKIP: selected desktop output is unavailable.\n";
        return 77;
    }

    std::unique_ptr<ezdesk::capture::DesktopDuplicationCapture> capture;
    const auto create_status = ezdesk::capture::DesktopDuplicationCapture::create(display_index, capture);
    if (is_environment_limit(create_status))
    {
        std::cout << "SKIP: desktop duplication is unavailable in this session.\n";
        return 77;
    }
    if (!ezdesk::capture::succeeded(create_status) || !capture)
    {
        std::cerr << "Capture creation failed with status " << static_cast<unsigned>(create_status) << ".\n";
        return EXIT_FAILURE;
    }

    for (int attempt = 0; attempt < 20; ++attempt)
    {
        ezdesk::capture::CapturedFrame captured_frame;
        const auto capture_status = capture->acquire_next_frame(250, captured_frame);
        if (capture_status == ezdesk::capture::CaptureStatus::timeout)
        {
            continue;
        }
        if (!ezdesk::capture::succeeded(capture_status))
        {
            std::cerr << "Frame acquisition failed with status " << static_cast<unsigned>(capture_status) << ".\n";
            return EXIT_FAILURE;
        }

        std::unique_ptr<ezdesk::media::D3D11ColorConverter> converter;
        auto media_status = ezdesk::media::D3D11ColorConverter::create(captured_frame.texture(), converter, 3);
        if (media_status == ezdesk::media::MediaStatus::not_supported ||
            media_status == ezdesk::media::MediaStatus::format_not_supported)
        {
            std::cout << "SKIP: the active GPU cannot convert BGRA to NV12 through D3D11 Video Processor.\n";
            return 77;
        }
        if (!ezdesk::media::succeeded(media_status) || !converter)
        {
            std::cerr << "Color converter creation failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }

        const ezdesk::media::VideoFrameTiming timing{
            .sequence = captured_frame.metadata().sequence,
            .timestamp_100ns = 0,
            .duration_100ns = 166'667,
        };
        std::vector<ezdesk::media::Nv12Frame> pool_leases;
        pool_leases.reserve(converter->pool_size());
        for (std::size_t index = 0; index < converter->pool_size(); ++index)
        {
            ezdesk::media::Nv12Frame converted_frame;
            media_status = converter->convert(captured_frame.texture(), timing, converted_frame);
            if (!ezdesk::media::succeeded(media_status) || !converted_frame)
            {
                std::cerr << "BGRA to NV12 conversion failed: " << ezdesk::media::media_status_name(media_status)
                          << ".\n";
                return EXIT_FAILURE;
            }
            pool_leases.push_back(std::move(converted_frame));
        }

        ezdesk::media::Nv12Frame overflow_frame;
        if (converter->convert(captured_frame.texture(), timing, overflow_frame) !=
            ezdesk::media::MediaStatus::would_block)
        {
            std::cerr << "Texture-pool backpressure was not enforced.\n";
            return EXIT_FAILURE;
        }

        std::uint64_t luma_checksum = 0;
        std::uint64_t chroma_checksum = 0;
        if (!read_nv12_checksums(pool_leases.front().texture(), 0, luma_checksum, chroma_checksum) ||
            luma_checksum == 0 || chroma_checksum == 0)
        {
            std::cerr << "Converted NV12 texture could not be read back.\n";
            return EXIT_FAILURE;
        }

        pool_leases.pop_back();
        if (converter->available_texture_count() != 1)
        {
            std::cerr << "Released texture slot did not return to the pool.\n";
            return EXIT_FAILURE;
        }
        media_status = converter->convert(captured_frame.texture(), timing, overflow_frame);
        if (!ezdesk::media::succeeded(media_status) || !overflow_frame)
        {
            std::cerr << "A returned texture slot could not be reused.\n";
            return EXIT_FAILURE;
        }
        // 释放刚验证过复用的槽位，再生成时间戳递增的第二帧，验证 PLI 请求的是“下一帧”。
        overflow_frame = {};
        auto feedback_timing = timing;
        ++feedback_timing.sequence;
        feedback_timing.timestamp_100ns += feedback_timing.duration_100ns;
        ezdesk::media::Nv12Frame feedback_frame;
        media_status = converter->convert(captured_frame.texture(), feedback_timing, feedback_frame);
        if (!ezdesk::media::succeeded(media_status) || !feedback_frame)
        {
            std::cerr << "Feedback test frame conversion failed.\n";
            return EXIT_FAILURE;
        }

        const ezdesk::media::H264CodecConfig codec_config{
            .width = captured_frame.metadata().width,
            .height = captured_frame.metadata().height,
            .frame_rate_numerator = 60,
            .frame_rate_denominator = 1,
            .bit_rate = 8'000'000,
        };
        std::vector<ezdesk::media::EncodedFrame> encoded_frames;
        std::vector<ezdesk::media::EncodedFrame> encoded_batch;
        std::unique_ptr<ezdesk::media::VideoEncoder> encoder;
        media_status = ezdesk::media::VideoEncoder::create(
            pool_leases.front().texture(),
            codec_config,
            encoder);
        if (media_status == ezdesk::media::MediaStatus::codec_not_found)
        {
            std::cout << "SKIP: no usable H.264 encoder is available.\n";
            return 77;
        }
        if (!ezdesk::media::succeeded(media_status) || !encoder)
        {
            std::cerr << "H.264 encoder creation failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        media_status = encoder->encode(pool_leases.front(), encoded_batch);
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "H.264 encoding failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        encoded_frames.insert(
            encoded_frames.end(),
            std::make_move_iterator(encoded_batch.begin()),
            std::make_move_iterator(encoded_batch.end()));

        constexpr std::uint32_t feedback_bit_rate = 4'000'000;
        media_status = encoder->update_bit_rate(feedback_bit_rate);
        if (!ezdesk::media::succeeded(media_status) || encoder->bit_rate() != feedback_bit_rate)
        {
            std::cerr << "H.264 runtime bitrate update failed: "
                      << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        media_status = encoder->request_key_frame();
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "H.264 key-frame request failed: " << ezdesk::media::media_status_name(media_status)
                      << ".\n";
            return EXIT_FAILURE;
        }
        media_status = encoder->encode(feedback_frame, encoded_batch);
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "H.264 feedback-frame encoding failed: "
                      << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        encoded_frames.insert(
            encoded_frames.end(),
            std::make_move_iterator(encoded_batch.begin()),
            std::make_move_iterator(encoded_batch.end()));
        media_status = encoder->drain(encoded_batch);
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "H.264 encoder drain failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        encoded_frames.insert(
            encoded_frames.end(),
            std::make_move_iterator(encoded_batch.begin()),
            std::make_move_iterator(encoded_batch.end()));
        const bool feedback_key_frame = std::ranges::any_of(
            encoded_frames,
            [&](const ezdesk::media::EncodedFrame& frame) {
                return frame.timestamp_100ns == feedback_timing.timestamp_100ns && frame.key_frame;
            });
        if (!feedback_key_frame)
        {
            std::cerr << "The frame following a key-frame request was not marked as a clean point.\n";
            return EXIT_FAILURE;
        }
        const std::string encoder_backend{encoder->backend_name()};
        const auto hardware_encoder_used = encoder->using_hardware();
        const auto zero_copy_input = encoder->zero_copy_input();
        encoder.reset();

        ezdesk::media::VideoEncoderOptions forced_fallback_options{};
        forced_fallback_options.hardware.event_timeout_ms = 0;
        std::unique_ptr<ezdesk::media::VideoEncoder> forced_fallback_encoder;
        media_status = ezdesk::media::VideoEncoder::create(
            pool_leases.front().texture(),
            codec_config,
            forced_fallback_encoder,
            forced_fallback_options);
        if (!ezdesk::media::succeeded(media_status) || !forced_fallback_encoder ||
            forced_fallback_encoder->using_hardware() || forced_fallback_encoder->fallback_count() != 1 ||
            forced_fallback_encoder->last_hardware_status() != ezdesk::media::MediaStatus::invalid_argument)
        {
            std::cerr << "Reference-encoder fallback policy validation failed.\n";
            return EXIT_FAILURE;
        }
        forced_fallback_encoder.reset();
        if (encoded_frames.empty())
        {
            std::cerr << "H.264 encoder produced no access unit.\n";
            return EXIT_FAILURE;
        }

        Microsoft::WRL::ComPtr<ID3D11Device> media_device;
        pool_leases.front().texture()->GetDevice(media_device.ReleaseAndGetAddressOf());
        std::unique_ptr<ezdesk::media::H264Decoder> decoder;
        media_status = ezdesk::media::H264Decoder::create(media_device.Get(), codec_config, decoder);
        if (media_status == ezdesk::media::MediaStatus::codec_not_found)
        {
            std::cout << "SKIP: the Microsoft H.264 decoder is unavailable.\n";
            return 77;
        }
        if (!ezdesk::media::succeeded(media_status) || !decoder)
        {
            std::cerr << "H.264 decoder creation failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }

        std::vector<ezdesk::media::DecodedFrame> decoded_frames;
        std::vector<ezdesk::media::DecodedFrame> decoded_batch;
        std::size_t encoded_bytes = 0;
        for (const auto& encoded_frame : encoded_frames)
        {
            encoded_bytes += encoded_frame.bytes.size();
            media_status = decoder->decode(encoded_frame, decoded_batch);
            if (!ezdesk::media::succeeded(media_status))
            {
                std::cerr << "H.264 decoding failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
                return EXIT_FAILURE;
            }
            decoded_frames.insert(
                decoded_frames.end(),
                std::make_move_iterator(decoded_batch.begin()),
                std::make_move_iterator(decoded_batch.end()));
        }
        media_status = decoder->drain(decoded_batch);
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "H.264 decoder drain failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        decoded_frames.insert(
            decoded_frames.end(),
            std::make_move_iterator(decoded_batch.begin()),
            std::make_move_iterator(decoded_batch.end()));
        if (decoded_frames.empty())
        {
            std::cerr << "H.264 decoder produced no video frame.\n";
            return EXIT_FAILURE;
        }

        std::uint64_t decoded_luma_checksum = 0;
        std::uint64_t decoded_chroma_checksum = 0;
        if (!read_nv12_checksums(
                decoded_frames.front().texture(),
                decoded_frames.front().subresource_index(),
                decoded_luma_checksum,
                decoded_chroma_checksum) ||
            decoded_luma_checksum == 0 || decoded_chroma_checksum == 0)
        {
            std::cerr << "Decoded NV12 texture could not be read back.\n";
            return EXIT_FAILURE;
        }

        ProbeWindow probe_window;
        if (!probe_window.create(1280, 720))
        {
            std::cerr << "Hidden render window creation failed.\n";
            return EXIT_FAILURE;
        }
        std::unique_ptr<ezdesk::media::D3D11VideoRenderer> renderer;
        media_status = ezdesk::media::D3D11VideoRenderer::create(
            media_device.Get(),
            probe_window.handle(),
            1280,
            720,
            renderer);
        if (!ezdesk::media::succeeded(media_status) || !renderer)
        {
            std::cerr << "D3D11 renderer creation failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        media_status = renderer->render(decoded_frames.front());
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "D3D11 SwapChain render failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        media_status = renderer->resize(960, 540);
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "D3D11 SwapChain resize failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        media_status = renderer->render(decoded_frames.front());
        if (!ezdesk::media::succeeded(media_status) || renderer->rendered_frame_count() != 2)
        {
            std::cerr << "D3D11 SwapChain post-resize render failed.\n";
            return EXIT_FAILURE;
        }

        const auto& display = displays[display_index];
        std::cout << "Media probe passed: " << display.device_name << ", " << display.width << 'x' << display.height
                  << ", adapter=" << display.adapter_name << ", NV12 pool=" << converter->pool_size()
                  << ", luma_checksum=" << luma_checksum << ", chroma_checksum=" << chroma_checksum << ".\n";
        std::cout << "Codec loopback passed: encoder=" << encoder_backend
                  << ", hardware_encoder=" << (hardware_encoder_used ? "yes" : "no")
                  << ", zero_copy_input=" << (zero_copy_input ? "yes" : "no")
                  << ", feedback_bitrate=" << feedback_bit_rate
                  << ", feedback_keyframe=" << (feedback_key_frame ? "yes" : "no")
                  << ", decoder=" << decoder->backend_name()
                  << ", decoder_d3d11=" << (decoder->d3d11_accelerated() ? "yes" : "no")
                  << ", encoded_frames=" << encoded_frames.size() << ", encoded_bytes=" << encoded_bytes
                  << ", decoded_frames=" << decoded_frames.size()
                  << ", decoded_luma_checksum=" << decoded_luma_checksum
                  << ", decoded_chroma_checksum=" << decoded_chroma_checksum
                  << ", swapchain_frames=" << renderer->rendered_frame_count() << ".\n";
        std::cout << "EZDESK_MEDIA_PROBE {\"width\":" << display.width << ",\"height\":" << display.height
                  << ",\"encoders\":" << encoders.size() << ",\"decoders\":" << decoders.size()
                  << ",\"poolSize\":" << converter->pool_size() << ",\"encodedFrames\":"
                  << encoded_frames.size() << ",\"encodedBytes\":" << encoded_bytes
                  << ",\"decodedFrames\":" << decoded_frames.size() << ",\"decoderD3D11\":"
                  << (decoder->d3d11_accelerated() ? "true" : "false") << ",\"hardwareEncoder\":"
                  << (hardware_encoder_used ? "true" : "false") << ",\"zeroCopyInput\":"
                  << (zero_copy_input ? "true" : "false") << ",\"feedbackBitrate\":"
                  << feedback_bit_rate << ",\"feedbackKeyFrame\":"
                  << (feedback_key_frame ? "true" : "false") << ",\"swapChainFrames\":"
                  << renderer->rendered_frame_count() << "}\n";
        return EXIT_SUCCESS;
    }

    std::cout << "SKIP: no desktop update arrived during the probe window.\n";
    return 77;
}
