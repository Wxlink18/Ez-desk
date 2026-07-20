#include "ezdesk/capture/desktop_duplication_capture.hpp"
#include "ezdesk/capture/display.hpp"

#include <Windows.h>
#include <Psapi.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string_view>
#include <vector>

namespace
{

struct Options final
{
    std::uint32_t display_index{};
    std::uint32_t seconds{10};
    std::uint32_t timeout_ms{100};
};

struct ProcessSnapshot final
{
    std::uint64_t working_set_bytes{};
    std::uint32_t handle_count{};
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

    DWORD handle_count = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &handle_count) != FALSE)
    {
        snapshot.handle_count = handle_count;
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
    const auto index = static_cast<std::size_t>((values.size() - 1) * 95 / 100);
    return values[index];
}

} // namespace

int main(const int argument_count, char** const arguments)
{
    Options options{};
    if (!parse_options(argument_count, arguments, options))
    {
        std::cerr << "Usage: ezdesk_capture_benchmark [--display N] [--seconds N] [--timeout-ms N]\n";
        return EXIT_FAILURE;
    }

    std::vector<ezdesk::capture::DisplayInfo> displays;
    const auto enumerate_status = ezdesk::capture::enumerate_displays(displays);
    if (!ezdesk::capture::succeeded(enumerate_status) || options.display_index >= displays.size())
    {
        std::cerr << "The selected display is unavailable.\n";
        return EXIT_FAILURE;
    }

    const auto& display = displays[options.display_index];
    std::cout << "Capture benchmark: " << display.device_name << ", " << display.width << 'x' << display.height
              << ", adapter=" << display.adapter_name << ", duration=" << options.seconds << "s\n";

    std::unique_ptr<ezdesk::capture::DesktopDuplicationCapture> capture;
    auto status = ezdesk::capture::DesktopDuplicationCapture::create(options.display_index, capture);
    if (!ezdesk::capture::succeeded(status))
    {
        std::cerr << "Capture creation failed with status " << static_cast<unsigned>(status) << ".\n";
        return EXIT_FAILURE;
    }

    const auto process_before = snapshot_process();
    auto steady_state_start = process_before;
    bool steady_state_started = false;
    const auto started_at = std::chrono::steady_clock::now();
    const auto deadline = started_at + std::chrono::seconds(options.seconds);

    std::uint64_t frames = 0;
    std::uint64_t timeouts = 0;
    std::uint64_t recoveries = 0;
    std::uint64_t dirty_rects = 0;
    std::uint64_t move_rects = 0;
    std::vector<double> acquire_times_ms;
    std::vector<double> present_to_acquire_ms;

    while (std::chrono::steady_clock::now() < deadline)
    {
        ezdesk::capture::CapturedFrame frame;
        const auto acquire_started_at = std::chrono::steady_clock::now();
        status = capture->acquire_next_frame(options.timeout_ms, frame);
        const auto acquire_finished_at = std::chrono::steady_clock::now();
        acquire_times_ms.push_back(
            std::chrono::duration<double, std::milli>(acquire_finished_at - acquire_started_at).count());

        if (status == ezdesk::capture::CaptureStatus::timeout)
        {
            ++timeouts;
            continue;
        }
        if (status == ezdesk::capture::CaptureStatus::access_lost)
        {
            capture.reset();
            status = ezdesk::capture::DesktopDuplicationCapture::create(options.display_index, capture);
            if (!ezdesk::capture::succeeded(status))
            {
                std::cerr << "Capture recovery failed with status " << static_cast<unsigned>(status) << ".\n";
                return EXIT_FAILURE;
            }
            ++recoveries;
            continue;
        }
        if (!ezdesk::capture::succeeded(status))
        {
            std::cerr << "Frame acquisition failed with status " << static_cast<unsigned>(status) << ".\n";
            return EXIT_FAILURE;
        }

        ++frames;
        dirty_rects += frame.metadata().dirty_rect_count;
        move_rects += frame.metadata().move_rect_count;
        if (frame.metadata().present_qpc > 0 && frame.metadata().qpc_frequency > 0)
        {
            present_to_acquire_ms.push_back(
                static_cast<double>(frame.metadata().acquired_qpc - frame.metadata().present_qpc) * 1000.0 /
                static_cast<double>(frame.metadata().qpc_frequency));
        }
        if (!steady_state_started && frames >= 10)
        {
            // 前几帧会触发驱动和 DXGI 的惰性分配；从第 10 帧后开始观察长期资源增量。
            steady_state_start = snapshot_process();
            steady_state_started = true;
        }
    }

    const auto steady_state_end = snapshot_process();
    capture.reset();
    const auto finished_at = std::chrono::steady_clock::now();
    const auto process_after = snapshot_process();
    const auto elapsed_seconds = std::chrono::duration<double>(finished_at - started_at).count();
    const auto average_ms = acquire_times_ms.empty()
                                ? 0.0
                                : std::chrono::duration<double, std::milli>(finished_at - started_at).count() /
                                      static_cast<double>(acquire_times_ms.size());
    const auto working_set_delta = static_cast<std::int64_t>(steady_state_end.working_set_bytes) -
                                   static_cast<std::int64_t>(steady_state_start.working_set_bytes);
    const auto handle_delta = static_cast<std::int64_t>(steady_state_end.handle_count) -
                              static_cast<std::int64_t>(steady_state_start.handle_count);
    const auto cleanup_working_set_delta = static_cast<std::int64_t>(process_after.working_set_bytes) -
                                           static_cast<std::int64_t>(process_before.working_set_bytes);

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "frames=" << frames << ", timeouts=" << timeouts << ", recoveries=" << recoveries
              << ", observed_fps=" << (frames / elapsed_seconds) << ", acquire_avg_ms=" << average_ms
              << ", acquire_p95_ms=" << percentile95(acquire_times_ms) << '\n';
    std::cout << "present_to_acquire_p95_ms=" << percentile95(present_to_acquire_ms) << '\n';
    std::cout << "dirty_rects=" << dirty_rects << ", move_rects=" << move_rects
              << ", working_set_delta_bytes=" << working_set_delta << ", handle_delta=" << handle_delta << '\n';
    std::cout << "post_cleanup_working_set_delta_bytes=" << cleanup_working_set_delta << '\n';
    std::cout << "EZDESK_CAPTURE_BENCHMARK {\"frames\":" << frames << ",\"timeouts\":" << timeouts
              << ",\"recoveries\":" << recoveries << ",\"workingSetDeltaBytes\":" << working_set_delta
              << ",\"handleDelta\":" << handle_delta
              << ",\"presentToAcquireP95Ms\":" << percentile95(present_to_acquire_ms) << "}\n";

    return frames > 0 ? EXIT_SUCCESS : 2;
}
