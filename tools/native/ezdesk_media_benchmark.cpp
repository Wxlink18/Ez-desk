#include "ezdesk/capture/desktop_duplication_capture.hpp"
#include "ezdesk/capture/display.hpp"
#include "ezdesk/media/d3d11_color_converter.hpp"
#include "ezdesk/media/video_encoder.hpp"

#include <Windows.h>
#include <Psapi.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace
{

struct Options final
{
    std::uint32_t display_index{};
    std::uint32_t seconds{10};
    std::uint32_t timeout_ms{100};
    std::uint32_t bit_rate{8'000'000};
};

struct ProcessSnapshot final
{
    std::uint64_t working_set_bytes{};
    std::uint32_t handle_count{};
};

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

class BenchmarkStimulusWindow final
{
public:
    ~BenchmarkStimulusWindow()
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

    [[nodiscard]] bool create(const std::int32_t left, const std::int32_t top) noexcept
    {
        instance_ = GetModuleHandleW(nullptr);
        WNDCLASSW window_class{};
        window_class.lpfnWndProc = window_proc;
        window_class.hInstance = instance_;
        window_class.lpszClassName = class_name;
        atom_ = RegisterClassW(&window_class);
        if (atom_ == 0)
        {
            return false;
        }

        window_ = CreateWindowExW(
            WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            class_name,
            L"",
            WS_POPUP,
            left + 16,
            top + 16,
            96,
            96,
            nullptr,
            nullptr,
            instance_,
            nullptr);
        if (window_ == nullptr)
        {
            return false;
        }
        ShowWindow(window_, SW_SHOWNOACTIVATE);
        UpdateWindow(window_);
        return true;
    }

    void advance() noexcept
    {
        ++frame_index_;
        SetWindowLongPtrW(window_, GWLP_USERDATA, static_cast<LONG_PTR>(frame_index_));
        InvalidateRect(window_, nullptr, FALSE);
        UpdateWindow(window_);
    }

private:
    static LRESULT CALLBACK window_proc(
        const HWND window,
        const UINT message,
        const WPARAM word_parameter,
        const LPARAM long_parameter) noexcept
    {
        if (message == WM_PAINT)
        {
            PAINTSTRUCT paint{};
            const auto context = BeginPaint(window, &paint);
            const auto frame = static_cast<std::uint32_t>(GetWindowLongPtrW(window, GWLP_USERDATA));
            const auto color = RGB((frame * 17) % 255, (frame * 31) % 255, (frame * 47) % 255);
            const auto brush = CreateSolidBrush(color);
            FillRect(context, &paint.rcPaint, brush);
            DeleteObject(brush);
            EndPaint(window, &paint);
            return 0;
        }
        return DefWindowProcW(window, message, word_parameter, long_parameter);
    }

    static constexpr wchar_t class_name[] = L"EzDeskMediaBenchmarkStimulus";
    HINSTANCE instance_{};
    ATOM atom_{};
    HWND window_{};
    std::uint32_t frame_index_{};
};

bool parse_unsigned(const std::string_view value, std::uint32_t& destination) noexcept
{
    const auto result = std::from_chars(value.data(), value.data() + value.size(), destination);
    return result.ec == std::errc{} && result.ptr == value.data() + value.size();
}

bool parse_options(const int argument_count, char** const arguments, Options& options)
{
    for (int index = 1; index < argument_count; index += 2)
    {
        if (index + 1 >= argument_count)
        {
            return false;
        }
        const std::string_view name{arguments[index]};
        const std::string_view value{arguments[index + 1]};
        if (name == "--display")
        {
            if (!parse_unsigned(value, options.display_index))
            {
                return false;
            }
        }
        else if (name == "--seconds")
        {
            if (!parse_unsigned(value, options.seconds) || options.seconds == 0)
            {
                return false;
            }
        }
        else if (name == "--timeout-ms")
        {
            if (!parse_unsigned(value, options.timeout_ms) || options.timeout_ms == 0)
            {
                return false;
            }
        }
        else if (name == "--bit-rate")
        {
            if (!parse_unsigned(value, options.bit_rate) || options.bit_rate == 0)
            {
                return false;
            }
        }
        else
        {
            return false;
        }
    }
    return true;
}

ProcessSnapshot snapshot_process() noexcept
{
    ProcessSnapshot snapshot{};
    PROCESS_MEMORY_COUNTERS_EX counters{};
    counters.cb = sizeof(counters);
    if (GetProcessMemoryInfo(
            GetCurrentProcess(),
            reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
            sizeof(counters)) != FALSE)
    {
        snapshot.working_set_bytes = counters.WorkingSetSize;
    }
    DWORD handles = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &handles) != FALSE)
    {
        snapshot.handle_count = handles;
    }
    return snapshot;
}

double percentile95(std::vector<double> values)
{
    if (values.empty())
    {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    return values[static_cast<std::size_t>((values.size() - 1) * 95 / 100)];
}

} // namespace

int main(const int argument_count, char** const arguments)
{
    Options options{};
    if (!parse_options(argument_count, arguments, options))
    {
        std::cerr << "Usage: ezdesk_media_benchmark [--display N] [--seconds N] [--timeout-ms N] [--bit-rate N]\n";
        return EXIT_FAILURE;
    }

    ComApartment apartment;
    if (!apartment.ready())
    {
        std::cerr << "COM initialization failed.\n";
        return EXIT_FAILURE;
    }

    std::vector<ezdesk::capture::DisplayInfo> displays;
    auto capture_status = ezdesk::capture::enumerate_displays(displays);
    if (!ezdesk::capture::succeeded(capture_status) || options.display_index >= displays.size())
    {
        std::cerr << "The selected display is unavailable.\n";
        return EXIT_FAILURE;
    }
    const auto& display = displays[options.display_index];

    BenchmarkStimulusWindow stimulus;
    if (!stimulus.create(display.desktop_left, display.desktop_top))
    {
        std::cerr << "Benchmark stimulus window creation failed.\n";
        return EXIT_FAILURE;
    }

    std::unique_ptr<ezdesk::capture::DesktopDuplicationCapture> capture;
    capture_status = ezdesk::capture::DesktopDuplicationCapture::create(options.display_index, capture);
    if (!ezdesk::capture::succeeded(capture_status) || !capture)
    {
        std::cerr << "Capture creation failed with status " << static_cast<unsigned>(capture_status) << ".\n";
        return EXIT_FAILURE;
    }

    std::unique_ptr<ezdesk::media::D3D11ColorConverter> converter;
    std::unique_ptr<ezdesk::media::VideoEncoder> encoder;
    const ezdesk::media::H264CodecConfig codec_config{
        .width = display.width,
        .height = display.height,
        .frame_rate_numerator = 60,
        .frame_rate_denominator = 1,
        .bit_rate = options.bit_rate,
    };

    std::cout << "Media benchmark: " << display.device_name << ", " << display.width << 'x' << display.height
              << ", adapter=" << display.adapter_name << ", duration=" << options.seconds
              << "s, bit_rate=" << options.bit_rate << "\n";

    const auto process_before = snapshot_process();
    auto steady_state_start = process_before;
    bool steady_state_started = false;
    const auto started_at = std::chrono::steady_clock::now();
    const auto deadline = started_at + std::chrono::seconds(options.seconds);
    std::int64_t first_qpc = 0;

    std::uint64_t captured_frames = 0;
    std::uint64_t encoded_frames = 0;
    std::uint64_t encoded_bytes = 0;
    std::uint64_t timeouts = 0;
    std::uint64_t recoveries = 0;
    std::vector<double> acquire_times_ms;
    std::vector<double> convert_times_ms;
    std::vector<double> encode_times_ms;
    std::vector<double> present_to_encoded_ms;
    std::string backend_name;

    while (std::chrono::steady_clock::now() < deadline)
    {
        stimulus.advance();
        ezdesk::capture::CapturedFrame captured_frame;
        const auto acquire_started = std::chrono::steady_clock::now();
        capture_status = capture->acquire_next_frame(options.timeout_ms, captured_frame);
        const auto acquire_finished = std::chrono::steady_clock::now();
        acquire_times_ms.push_back(
            std::chrono::duration<double, std::milli>(acquire_finished - acquire_started).count());
        if (capture_status == ezdesk::capture::CaptureStatus::timeout)
        {
            ++timeouts;
            continue;
        }
        if (capture_status == ezdesk::capture::CaptureStatus::access_lost)
        {
            encoder.reset();
            converter.reset();
            capture.reset();
            capture_status = ezdesk::capture::DesktopDuplicationCapture::create(options.display_index, capture);
            if (!ezdesk::capture::succeeded(capture_status))
            {
                std::cerr << "Capture recovery failed.\n";
                return EXIT_FAILURE;
            }
            ++recoveries;
            continue;
        }
        if (!ezdesk::capture::succeeded(capture_status))
        {
            std::cerr << "Frame acquisition failed with status " << static_cast<unsigned>(capture_status) << ".\n";
            return EXIT_FAILURE;
        }

        const auto frame_metadata = captured_frame.metadata();

        if (!converter)
        {
            const auto create_status = ezdesk::media::D3D11ColorConverter::create(
                captured_frame.texture(),
                converter,
                3);
            if (!ezdesk::media::succeeded(create_status))
            {
                std::cerr << "Color converter creation failed: " << ezdesk::media::media_status_name(create_status)
                          << ".\n";
                return EXIT_FAILURE;
            }
        }

        if (first_qpc == 0)
        {
            first_qpc = frame_metadata.acquired_qpc;
        }
        const auto timestamp = static_cast<std::int64_t>(
            static_cast<long double>(frame_metadata.acquired_qpc - first_qpc) * 10'000'000.0L /
            static_cast<long double>(frame_metadata.qpc_frequency));
        const ezdesk::media::VideoFrameTiming timing{
            .sequence = frame_metadata.sequence,
            .timestamp_100ns = timestamp,
            .duration_100ns = 166'667,
        };

        ezdesk::media::Nv12Frame nv12_frame;
        const auto convert_started = std::chrono::steady_clock::now();
        auto media_status = converter->convert(captured_frame.texture(), timing, nv12_frame);
        const auto convert_finished = std::chrono::steady_clock::now();
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "BGRA to NV12 conversion failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }
        convert_times_ms.push_back(
            std::chrono::duration<double, std::milli>(convert_finished - convert_started).count());
        captured_frame = ezdesk::capture::CapturedFrame{};

        if (!encoder)
        {
            const ezdesk::media::VideoEncoderOptions encoder_options{
                .prefer_hardware = true,
                .allow_reference_fallback = false,
            };
            media_status = ezdesk::media::VideoEncoder::create(
                nv12_frame.texture(),
                codec_config,
                encoder,
                encoder_options);
            if (!ezdesk::media::succeeded(media_status) || !encoder)
            {
                std::cerr << "Adapter-matched hardware encoder is unavailable: "
                          << ezdesk::media::media_status_name(media_status) << ".\n";
                return 2;
            }
            backend_name = encoder->backend_name();
        }

        std::vector<ezdesk::media::EncodedFrame> encoded_batch;
        const auto encode_started = std::chrono::steady_clock::now();
        media_status = encoder->encode(nv12_frame, encoded_batch);
        const auto encode_finished = std::chrono::steady_clock::now();
        if (!ezdesk::media::succeeded(media_status))
        {
            std::cerr << "Hardware encoding failed: " << ezdesk::media::media_status_name(media_status) << ".\n";
            return EXIT_FAILURE;
        }

        ++captured_frames;
        encoded_frames += encoded_batch.size();
        for (const auto& encoded_frame : encoded_batch)
        {
            encoded_bytes += encoded_frame.bytes.size();
        }
        encode_times_ms.push_back(
            std::chrono::duration<double, std::milli>(encode_finished - encode_started).count());

        LARGE_INTEGER encoded_qpc{};
        if (frame_metadata.present_qpc > 0 && QueryPerformanceCounter(&encoded_qpc) != FALSE)
        {
            present_to_encoded_ms.push_back(
                static_cast<double>(encoded_qpc.QuadPart - frame_metadata.present_qpc) * 1000.0 /
                static_cast<double>(frame_metadata.qpc_frequency));
        }
        if (!steady_state_started && captured_frames >= 10)
        {
            steady_state_start = snapshot_process();
            steady_state_started = true;
        }
    }

    std::vector<ezdesk::media::EncodedFrame> drained;
    if (encoder)
    {
        const auto drain_status = encoder->drain(drained);
        if (!ezdesk::media::succeeded(drain_status))
        {
            std::cerr << "Hardware encoder drain failed: " << ezdesk::media::media_status_name(drain_status) << ".\n";
            return EXIT_FAILURE;
        }
        encoded_frames += drained.size();
        for (const auto& frame : drained)
        {
            encoded_bytes += frame.bytes.size();
        }
    }

    const auto steady_state_end = snapshot_process();
    encoder.reset();
    converter.reset();
    capture.reset();
    const auto process_after = snapshot_process();
    const auto finished_at = std::chrono::steady_clock::now();
    const auto elapsed_seconds = std::chrono::duration<double>(finished_at - started_at).count();
    const auto working_set_delta = static_cast<std::int64_t>(steady_state_end.working_set_bytes) -
                                   static_cast<std::int64_t>(steady_state_start.working_set_bytes);
    const auto handle_delta = static_cast<std::int64_t>(steady_state_end.handle_count) -
                              static_cast<std::int64_t>(steady_state_start.handle_count);
    const auto cleanup_working_set_delta = static_cast<std::int64_t>(process_after.working_set_bytes) -
                                           static_cast<std::int64_t>(process_before.working_set_bytes);

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "backend=" << backend_name << ", hardware=yes, zero_copy=yes\n";
    std::cout << "captured_frames=" << captured_frames << ", encoded_frames=" << encoded_frames
              << ", encoded_bytes=" << encoded_bytes << ", timeouts=" << timeouts << ", recoveries=" << recoveries
              << ", encoded_fps=" << (encoded_frames / elapsed_seconds) << '\n';
    std::cout << "acquire_p95_ms=" << percentile95(acquire_times_ms)
              << ", convert_p95_ms=" << percentile95(convert_times_ms)
              << ", encode_p95_ms=" << percentile95(encode_times_ms)
              << ", present_to_encoded_p95_ms=" << percentile95(present_to_encoded_ms) << '\n';
    std::cout << "working_set_delta_bytes=" << working_set_delta << ", handle_delta=" << handle_delta
              << ", post_cleanup_working_set_delta_bytes=" << cleanup_working_set_delta << '\n';
    std::cout << "EZDESK_MEDIA_BENCHMARK {\"capturedFrames\":" << captured_frames
              << ",\"encodedFrames\":" << encoded_frames << ",\"encodedBytes\":" << encoded_bytes
              << ",\"recoveries\":" << recoveries << ",\"convertP95Ms\":" << percentile95(convert_times_ms)
              << ",\"encodeP95Ms\":" << percentile95(encode_times_ms)
              << ",\"presentToEncodedP95Ms\":" << percentile95(present_to_encoded_ms)
              << ",\"workingSetDeltaBytes\":" << working_set_delta << ",\"handleDelta\":" << handle_delta
              << "}\n";
    return encoded_frames > 0 ? EXIT_SUCCESS : 2;
}
