#pragma once

#include "ezdesk/audio/audio_status.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <vector>

namespace ezdesk::audio
{

struct AudioChunk final
{
    std::uint64_t device_position{};
    std::uint64_t performance_counter{};
    std::uint32_t sample_rate{48'000};
    std::uint8_t channels{2};
    bool silent{};
    std::vector<float> interleaved_pcm;
};

class WasapiLoopbackCapture final
{
public:
    ~WasapiLoopbackCapture();
    WasapiLoopbackCapture(WasapiLoopbackCapture&&) noexcept;
    WasapiLoopbackCapture& operator=(WasapiLoopbackCapture&&) noexcept;
    WasapiLoopbackCapture(const WasapiLoopbackCapture&) = delete;
    WasapiLoopbackCapture& operator=(const WasapiLoopbackCapture&) = delete;

    [[nodiscard]] static AudioStatus create(std::unique_ptr<WasapiLoopbackCapture>& capture) noexcept;
    [[nodiscard]] AudioStatus start() noexcept;
    [[nodiscard]] AudioStatus capture(
        std::chrono::milliseconds timeout,
        AudioChunk& chunk) noexcept;
    void stop() noexcept;

private:
    struct Impl;
    explicit WasapiLoopbackCapture(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::audio
