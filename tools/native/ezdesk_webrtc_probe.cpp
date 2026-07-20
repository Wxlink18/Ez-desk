#include "ezdesk/transport/h264_rtp.hpp"
#include "ezdesk/transport/webrtc_session.hpp"
#ifdef EZDESK_HAS_AUDIO
#include "ezdesk/audio/opus_codec.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <numbers>
#include <string>
#include <thread>
#include <variant>
#include <vector>

namespace
{

enum class PeerId { sender, receiver };

struct Signal final
{
    PeerId source{};
    std::variant<ezdesk::transport::WebRtcDescription, ezdesk::transport::WebRtcCandidate> value;
};

} // namespace

int main(const int argc, char** argv)
{
    using namespace std::chrono_literals;
    using namespace ezdesk::transport;

    std::string turn_url;
    std::string turn_username;
    std::string turn_credential;
    bool relay_only = false;
    for (int index = 1; index < argc; ++index)
    {
        const std::string argument = argv[index];
        auto require_value = [&](std::string& destination) {
            if (++index >= argc) return false;
            destination = argv[index];
            return true;
        };
        if (argument == "--turn-url")
        {
            if (!require_value(turn_url)) return 2;
        }
        else if (argument == "--turn-username")
        {
            if (!require_value(turn_username)) return 2;
        }
        else if (argument == "--turn-credential")
        {
            if (!require_value(turn_credential)) return 2;
        }
        else if (argument == "--relay-only") relay_only = true;
        else
        {
            std::cerr << "Unknown argument: " << argument << '\n';
            return 2;
        }
    }
    const bool turn_requested = !turn_url.empty() || !turn_username.empty() || !turn_credential.empty();
    if (turn_requested && (turn_url.empty() || turn_username.empty() || turn_credential.empty()))
    {
        std::cerr << "TURN URL, username and credential must be supplied together.\n";
        return 2;
    }

    std::mutex signal_mutex;
    std::deque<Signal> signals;
    std::deque<RtpPacket> received_packets;
    std::deque<RtpPacket> received_audio_packets;
    std::deque<std::vector<std::uint8_t>> received_data_messages;
    std::vector<std::string> errors;
    std::vector<WebRtcState> sender_states;
    std::vector<WebRtcState> receiver_states;
    bool sender_data_open = false;
    bool receiver_data_open = false;
    auto callbacks_for = [&](const PeerId id) {
        WebRtcCallbacks callbacks;
        callbacks.on_local_description = [&, id](WebRtcDescription description) {
            std::scoped_lock lock(signal_mutex);
            signals.push_back({id, std::move(description)});
        };
        callbacks.on_local_candidate = [&, id](WebRtcCandidate candidate) {
            std::scoped_lock lock(signal_mutex);
            signals.push_back({id, std::move(candidate)});
        };
        callbacks.on_state_change = [&, id](const WebRtcState state) {
            std::scoped_lock lock(signal_mutex);
            (id == PeerId::sender ? sender_states : receiver_states).push_back(state);
        };
        callbacks.on_error = [&](std::string error) {
            std::scoped_lock lock(signal_mutex);
            errors.push_back(std::move(error));
        };
        callbacks.on_data_channel_open = [&, id]() {
            std::scoped_lock lock(signal_mutex);
            (id == PeerId::sender ? sender_data_open : receiver_data_open) = true;
        };
        if (id == PeerId::receiver)
        {
            callbacks.on_rtp = [&](RtpPacket packet) {
                std::scoped_lock lock(signal_mutex);
                if (packet.payload_type == 111) received_audio_packets.push_back(std::move(packet));
                else received_packets.push_back(std::move(packet));
            };
            callbacks.on_data_message = [&](std::vector<std::uint8_t> message) {
                std::scoped_lock lock(signal_mutex);
                received_data_messages.push_back(std::move(message));
            };
        }
        return callbacks;
    };

    WebRtcVideoConfig sender_config;
    sender_config.send_video = true;
    sender_config.create_data_channel = true;
#ifdef EZDESK_HAS_AUDIO
    sender_config.send_audio = true;
#endif
    sender_config.bind_address = "127.0.0.1";
    sender_config.port_range_begin = 31'000;
    sender_config.port_range_end = 31'999;
    sender_config.relay_only = relay_only;
    if (turn_requested)
        sender_config.ice_servers.push_back({turn_url, turn_username, turn_credential});
    WebRtcVideoConfig receiver_config = sender_config;
    receiver_config.send_video = false;
    receiver_config.create_data_channel = false;
#ifdef EZDESK_HAS_AUDIO
    receiver_config.send_audio = false;
    receiver_config.receive_audio = true;
#endif
    receiver_config.receive_video = true;
    receiver_config.port_range_begin = 32'000;
    receiver_config.port_range_end = 32'999;

    std::unique_ptr<WebRtcVideoSession> sender;
    std::unique_ptr<WebRtcVideoSession> receiver;
    if (WebRtcVideoSession::create(receiver_config, callbacks_for(PeerId::receiver), receiver) !=
            TransportStatus::ok ||
        WebRtcVideoSession::create(sender_config, callbacks_for(PeerId::sender), sender) !=
            TransportStatus::ok ||
        sender->start_offer() != TransportStatus::ok)
    {
        std::cerr << "Unable to create WebRTC peers or start the offer.\n";
        return 1;
    }

    bool receiver_has_offer = false;
    bool sender_has_answer = false;
    bool answer_started = false;
    bool secure_sdp = false;
    bool audio_sdp = false;
    std::vector<WebRtcCandidate> deferred_for_sender;
    std::vector<WebRtcCandidate> deferred_for_receiver;
    const auto connection_deadline = std::chrono::steady_clock::now() + 10s;
    while (std::chrono::steady_clock::now() < connection_deadline &&
           (!sender->connected() || !receiver->connected()))
    {
        std::deque<Signal> pending;
        {
            std::scoped_lock lock(signal_mutex);
            pending.swap(signals);
        }
        for (auto& signal : pending)
        {
            if (auto* description = std::get_if<WebRtcDescription>(&signal.value))
            {
                secure_sdp = secure_sdp ||
                    (description->sdp.find("UDP/TLS/RTP/SAVPF") != std::string::npos &&
                     description->sdp.find("a=fingerprint:") != std::string::npos);
                audio_sdp = audio_sdp || description->sdp.find("m=audio ") != std::string::npos;
                if (signal.source == PeerId::sender)
                {
                    if (receiver->set_remote_description(*description) != TransportStatus::ok) return 1;
                    receiver_has_offer = true;
                    for (const auto& candidate : deferred_for_receiver)
                        if (receiver->add_remote_candidate(candidate) != TransportStatus::ok) return 1;
                    deferred_for_receiver.clear();
                    if (!answer_started)
                    {
                        if (receiver->start_answer() != TransportStatus::ok) return 1;
                        answer_started = true;
                    }
                }
                else
                {
                    if (sender->set_remote_description(*description) != TransportStatus::ok) return 1;
                    sender_has_answer = true;
                    for (const auto& candidate : deferred_for_sender)
                        if (sender->add_remote_candidate(candidate) != TransportStatus::ok) return 1;
                    deferred_for_sender.clear();
                }
            }
            else if (auto* candidate = std::get_if<WebRtcCandidate>(&signal.value))
            {
                if (signal.source == PeerId::sender)
                {
                    if (receiver_has_offer)
                    {
                        if (receiver->add_remote_candidate(*candidate) != TransportStatus::ok) return 1;
                    }
                    else deferred_for_receiver.push_back(*candidate);
                }
                else
                {
                    if (sender_has_answer)
                    {
                        if (sender->add_remote_candidate(*candidate) != TransportStatus::ok) return 1;
                    }
                    else deferred_for_sender.push_back(*candidate);
                }
            }
        }
        std::this_thread::sleep_for(5ms);
    }

    if (!sender->connected() || !receiver->connected() || !secure_sdp)
    {
        std::cerr << "WebRTC ICE/DTLS connection did not become ready.\n";
        for (const auto& error : errors) std::cerr << "  " << error << '\n';
        return 1;
    }

    std::vector<std::uint8_t> source_data(50'000);
    for (std::size_t index = 0; index < source_data.size(); ++index)
        source_data[index] = static_cast<std::uint8_t>((index * 37u + 11u) & 0xFFu);
    const auto data_open_deadline = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < data_open_deadline)
    {
        bool both_open = false;
        {
            std::scoped_lock lock(signal_mutex);
            both_open = sender_data_open && receiver_data_open;
        }
        if (both_open) break;
        std::this_thread::sleep_for(2ms);
    }
    auto data_send_status = sender->send_data(source_data);
    const auto data_send_deadline = std::chrono::steady_clock::now() + 1s;
    while (data_send_status == TransportStatus::would_block &&
           std::chrono::steady_clock::now() < data_send_deadline)
    {
        std::this_thread::sleep_for(2ms);
        data_send_status = sender->send_data(source_data);
    }
    if (data_send_status != TransportStatus::ok) return 1;

#ifdef EZDESK_HAS_AUDIO
    // PeerConnection connected 可能早于远端 onTrack 回调；给双 Track handler 一个很短的安装窗口。
    std::this_thread::sleep_for(100ms);
    ezdesk::audio::OpusAudioConfig audio_config;
    std::unique_ptr<ezdesk::audio::OpusAudioEncoder> audio_encoder;
    std::unique_ptr<ezdesk::audio::OpusAudioDecoder> audio_decoder;
    if (ezdesk::audio::OpusAudioEncoder::create(audio_config, audio_encoder) != ezdesk::audio::AudioStatus::ok ||
        ezdesk::audio::OpusAudioDecoder::create(audio_config, audio_decoder) != ezdesk::audio::AudioStatus::ok)
        return 1;
    std::vector<float> audio_pcm(static_cast<std::size_t>(audio_config.frame_samples) * audio_config.channels);
    for (std::uint16_t sample = 0; sample < audio_config.frame_samples; ++sample)
    {
        const auto value = static_cast<float>(0.2 * std::sin(
            2.0 * std::numbers::pi * 440.0 * sample / audio_config.sample_rate));
        audio_pcm[static_cast<std::size_t>(sample) * 2] = value;
        audio_pcm[static_cast<std::size_t>(sample) * 2 + 1] = value;
    }
    ezdesk::audio::EncodedAudioFrame encoded_audio;
    if (audio_encoder->encode(audio_pcm, 48'000, encoded_audio) != ezdesk::audio::AudioStatus::ok) return 1;
    RtpPacket audio_packet{.payload_type = sender_config.audio_payload_type,
                           .marker = true,
                           .sequence_number = 77,
                           .timestamp = 48'000,
                           .ssrc = sender_config.audio_ssrc,
                           .payload = encoded_audio.payload};
    auto audio_send_status = sender->send_audio_rtp(audio_packet);
    const auto audio_send_deadline = std::chrono::steady_clock::now() + 1s;
    while (audio_send_status == TransportStatus::would_block &&
           std::chrono::steady_clock::now() < audio_send_deadline)
    {
        std::this_thread::sleep_for(2ms);
        audio_send_status = sender->send_audio_rtp(audio_packet);
    }
    if (audio_send_status != TransportStatus::ok) return 1;
#endif

    H264RtpConfig rtp_config;
    rtp_config.ssrc = sender_config.ssrc;
    rtp_config.payload_type = sender_config.payload_type;
    rtp_config.initial_sequence = 9000;
    std::vector<std::uint8_t> source{0, 0, 0, 1, 0x67, 0x64, 0, 0x1F,
                                     0, 0, 0, 1, 0x68, 0xEE, 0x3C, 0x80,
                                     0, 0, 0, 1, 0x65};
    for (std::uint32_t value = 0; value < 6000; ++value)
        source.push_back(static_cast<std::uint8_t>((value * 29u + 7u) & 0xFFu));
    H264RtpPacketizer packetizer(rtp_config);
    std::vector<RtpPacket> packets;
    if (packetizer.packetize(source, 270'000, packets) != TransportStatus::ok) return 1;
    for (const auto& packet : packets)
    {
        auto status = sender->send_rtp(packet);
        const auto send_deadline = std::chrono::steady_clock::now() + 1s;
        while (status == TransportStatus::would_block && std::chrono::steady_clock::now() < send_deadline)
        {
            std::this_thread::sleep_for(2ms);
            status = sender->send_rtp(packet);
        }
        if (status != TransportStatus::ok) return 1;
    }

    H264RtpReceiver depacketizer(rtp_config);
    std::vector<H264AccessUnit> completed;
    std::vector<std::uint16_t> nack;
    const auto media_deadline = std::chrono::steady_clock::now() + 5s;
    while (completed.empty() && std::chrono::steady_clock::now() < media_deadline)
    {
        std::deque<RtpPacket> incoming;
        {
            std::scoped_lock lock(signal_mutex);
            incoming.swap(received_packets);
        }
        for (auto& packet : incoming)
        {
            const auto status = depacketizer.push(
                std::move(packet), std::chrono::steady_clock::now(), completed, nack);
            if (status != TransportStatus::ok && status != TransportStatus::would_block) return 1;
        }
        std::this_thread::sleep_for(2ms);
    }

#ifdef EZDESK_HAS_AUDIO
    RtpPacket received_audio;
    while (std::chrono::steady_clock::now() < media_deadline)
    {
        {
            std::scoped_lock lock(signal_mutex);
            if (!received_audio_packets.empty())
            {
                received_audio = std::move(received_audio_packets.front());
                received_audio_packets.pop_front();
                break;
            }
        }
        std::this_thread::sleep_for(2ms);
    }
    ezdesk::audio::EncodedAudioFrame received_encoded_audio{
        48'000, audio_config.frame_samples, received_audio.payload};
    std::vector<float> decoded_audio;
    const bool audio_verified = received_audio.payload == encoded_audio.payload &&
        audio_decoder->decode(&received_encoded_audio, decoded_audio) == ezdesk::audio::AudioStatus::ok &&
        decoded_audio.size() == audio_pcm.size();
#else
    const bool audio_verified = true;
#endif

    std::vector<std::uint8_t> received_data;
    const auto data_receive_deadline = std::chrono::steady_clock::now() + 3s;
    while (std::chrono::steady_clock::now() < data_receive_deadline)
    {
        {
            std::scoped_lock lock(signal_mutex);
            if (!received_data_messages.empty())
            {
                received_data = std::move(received_data_messages.front());
                received_data_messages.pop_front();
                break;
            }
        }
        std::this_thread::sleep_for(2ms);
    }
    const auto sender_stats = sender->stats();
    const auto receiver_stats = receiver->stats();
    if (completed.size() != 1 || completed.front().annex_b != source || !audio_verified ||
        received_data != source_data ||
        sender_stats.remote_fingerprint.empty() || receiver_stats.remote_fingerprint.empty() ||
        sender_stats.local_candidate_type != (relay_only ? "relay" : "host") ||
        receiver_stats.local_candidate_type != (relay_only ? "relay" : "host"))
    {
        std::cerr << "Encrypted WebRTC media validation failed.\n";
        std::cerr << "  video_access_units=" << completed.size()
                  << " audio_verified=" << (audio_verified ? "true" : "false")
                  << " sender_candidate=" << sender_stats.local_candidate_type
                  << " receiver_candidate=" << receiver_stats.local_candidate_type
                  << " sender_fingerprint=" << (sender_stats.remote_fingerprint.empty() ? "missing" : "present")
                  << " receiver_fingerprint=" << (receiver_stats.remote_fingerprint.empty() ? "missing" : "present")
                  << " receiver_tracks=" << receiver_stats.receiving_tracks
                  << " audio_sdp=" << (audio_sdp ? "present" : "missing")
                  << " data_bytes=" << received_data.size()
                  << '\n';
#ifdef EZDESK_HAS_AUDIO
        std::cerr << "  expected_audio_bytes=" << encoded_audio.payload.size()
                  << " received_audio_bytes=" << received_audio.payload.size()
                  << " decoded_audio_samples=" << decoded_audio.size() << '\n';
#endif
        return 1;
    }

    std::cout << "WebRTC DTLS-SRTP " << (relay_only ? "TURN relay" : "loopback") << " passed:\n"
              << " rtp_packets=" << packets.size() << '\n'
              << " access_unit_bytes=" << completed.front().annex_b.size() << '\n'
              << " sender_address=" << sender_stats.local_address << '\n'
              << " receiver_address=" << receiver_stats.local_address << '\n'
              << " candidate_pair=" << sender_stats.local_candidate_type << "->"
              << sender_stats.remote_candidate_type << '\n'
              << " remote_fingerprint=" << sender_stats.remote_fingerprint << '\n'
              << " sender_bytes=" << sender_stats.bytes_sent << '\n'
              << " receiver_bytes=" << receiver_stats.bytes_received << '\n';
    std::cout << " data_channel_bytes=" << received_data.size()
              << " data_messages=" << sender_stats.data_messages_sent << "->"
              << receiver_stats.data_messages_received << '\n';
#ifdef EZDESK_HAS_AUDIO
    std::cout << " opus_payload_bytes=" << encoded_audio.payload.size()
              << " opus_decoded_samples=" << decoded_audio.size() << '\n';
#endif
    return 0;
}
