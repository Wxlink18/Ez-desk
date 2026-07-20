#include "ezdesk/audio/wasapi_loopback_capture.hpp"

#define NOMINMAX
#include <Windows.h>
#include <audioclient.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

namespace ezdesk::audio
{
namespace
{

using Microsoft::WRL::ComPtr;

constexpr std::uint32_t sample_rate = 48'000;
constexpr std::uint16_t channel_count = 2;
constexpr std::size_t maximum_buffered_frames = sample_rate;

WAVEFORMATEXTENSIBLE requested_format() noexcept
{
    WAVEFORMATEXTENSIBLE format{};
    format.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format.Format.nChannels = channel_count;
    format.Format.nSamplesPerSec = sample_rate;
    format.Format.wBitsPerSample = 32;
    format.Format.nBlockAlign = channel_count * sizeof(float);
    format.Format.nAvgBytesPerSec = sample_rate * format.Format.nBlockAlign;
    format.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    format.Samples.wValidBitsPerSample = 32;
    format.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    format.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return format;
}

} // namespace

struct WasapiLoopbackCapture::Impl final
{
    bool uninitialize_com{};
    bool started{};
    HANDLE event{};
    ComPtr<IAudioClient> audio_client;
    ComPtr<IAudioCaptureClient> capture_client;

    ~Impl()
    {
        if (audio_client && started) audio_client->Stop();
        if (event) CloseHandle(event);
        // WASAPI 对象是线程相关的；调用方必须在 create 所在线程销毁采集器。
        if (uninitialize_com) CoUninitialize();
    }
};

WasapiLoopbackCapture::WasapiLoopbackCapture(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
WasapiLoopbackCapture::~WasapiLoopbackCapture() = default;
WasapiLoopbackCapture::WasapiLoopbackCapture(WasapiLoopbackCapture&&) noexcept = default;
WasapiLoopbackCapture& WasapiLoopbackCapture::operator=(WasapiLoopbackCapture&&) noexcept = default;

AudioStatus WasapiLoopbackCapture::create(std::unique_ptr<WasapiLoopbackCapture>& capture) noexcept
{
    capture.reset();
    auto impl = std::make_unique<Impl>();
    const auto com_result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(com_result)) impl->uninitialize_com = true;
    else if (com_result != RPC_E_CHANGED_MODE) return AudioStatus::platform_failure;

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(
            __uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))))
        return AudioStatus::device_unavailable;
    ComPtr<IMMDevice> device;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device)))
        return AudioStatus::device_unavailable;
    if (FAILED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &impl->audio_client)))
        return AudioStatus::device_unavailable;

    auto format = requested_format();
    constexpr DWORD flags = AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
        AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    if (FAILED(impl->audio_client->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            flags,
            10'000'000,
            0,
            &format.Format,
            nullptr))) return AudioStatus::device_unavailable;

    impl->event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!impl->event || FAILED(impl->audio_client->SetEventHandle(impl->event)) ||
        FAILED(impl->audio_client->GetService(IID_PPV_ARGS(&impl->capture_client))))
        return AudioStatus::platform_failure;
    capture.reset(new WasapiLoopbackCapture(std::move(impl)));
    return AudioStatus::ok;
}

AudioStatus WasapiLoopbackCapture::start() noexcept
{
    if (!impl_ || impl_->started) return AudioStatus::invalid_state;
    if (FAILED(impl_->audio_client->Start())) return AudioStatus::platform_failure;
    impl_->started = true;
    return AudioStatus::ok;
}

AudioStatus WasapiLoopbackCapture::capture(
    const std::chrono::milliseconds timeout,
    AudioChunk& chunk) noexcept
{
    chunk = {};
    if (!impl_ || !impl_->started || timeout.count() < 0 ||
        timeout.count() > std::numeric_limits<DWORD>::max()) return AudioStatus::invalid_argument;
    const auto wait = WaitForSingleObject(impl_->event, static_cast<DWORD>(timeout.count()));
    if (wait == WAIT_TIMEOUT) return AudioStatus::timeout;
    if (wait != WAIT_OBJECT_0) return AudioStatus::platform_failure;

    chunk.sample_rate = sample_rate;
    chunk.channels = channel_count;
    UINT32 packet_frames = 0;
    while (SUCCEEDED(impl_->capture_client->GetNextPacketSize(&packet_frames)) && packet_frames != 0)
    {
        BYTE* data = nullptr;
        DWORD flags = 0;
        UINT64 device_position = 0;
        UINT64 performance_counter = 0;
        UINT32 frames = 0;
        if (FAILED(impl_->capture_client->GetBuffer(
                &data, &frames, &flags, &device_position, &performance_counter)))
            return AudioStatus::platform_failure;
        const auto existing_frames = chunk.interleaved_pcm.size() / channel_count;
        if (frames > maximum_buffered_frames - std::min(existing_frames, maximum_buffered_frames))
        {
            impl_->capture_client->ReleaseBuffer(frames);
            return AudioStatus::platform_failure;
        }
        const auto old_size = chunk.interleaved_pcm.size();
        chunk.interleaved_pcm.resize(old_size + static_cast<std::size_t>(frames) * channel_count);
        if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data)
        {
            std::fill(chunk.interleaved_pcm.begin() + static_cast<std::ptrdiff_t>(old_size),
                      chunk.interleaved_pcm.end(), 0.0F);
            chunk.silent = true;
        }
        else
        {
            std::memcpy(chunk.interleaved_pcm.data() + old_size, data,
                        static_cast<std::size_t>(frames) * channel_count * sizeof(float));
        }
        if (chunk.device_position == 0)
        {
            chunk.device_position = device_position;
            chunk.performance_counter = performance_counter;
        }
        if (FAILED(impl_->capture_client->ReleaseBuffer(frames))) return AudioStatus::platform_failure;
    }
    return chunk.interleaved_pcm.empty() ? AudioStatus::timeout : AudioStatus::ok;
}

void WasapiLoopbackCapture::stop() noexcept
{
    if (!impl_ || !impl_->started) return;
    impl_->audio_client->Stop();
    impl_->audio_client->Reset();
    impl_->started = false;
}

} // namespace ezdesk::audio
