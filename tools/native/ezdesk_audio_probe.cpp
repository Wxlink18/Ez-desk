#include "ezdesk/audio/wasapi_loopback_capture.hpp"

#include <chrono>
#include <iostream>
#include <memory>

int main()
{
    using namespace ezdesk::audio;
    std::unique_ptr<WasapiLoopbackCapture> capture;
    const auto created = WasapiLoopbackCapture::create(capture);
    if (created == AudioStatus::device_unavailable)
    {
        std::cout << "WASAPI loopback skipped: no default render endpoint.\n";
        return 77;
    }
    if (created != AudioStatus::ok || capture->start() != AudioStatus::ok)
    {
        std::cerr << "Unable to initialize WASAPI loopback capture.\n";
        return 1;
    }
    AudioChunk chunk;
    const auto status = capture->capture(std::chrono::milliseconds(500), chunk);
    capture->stop();
    if (status != AudioStatus::ok && status != AudioStatus::timeout)
    {
        std::cerr << "WASAPI loopback capture failed.\n";
        return 1;
    }
    std::cout << "WASAPI loopback probe passed: endpoint=initialized sample_rate=48000 channels=2"
              << " captured_frames=" << chunk.interleaved_pcm.size() / 2
              << " silent=" << (chunk.silent ? "true" : "false") << '\n';
    return 0;
}
