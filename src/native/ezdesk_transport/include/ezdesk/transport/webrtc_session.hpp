#pragma once

#include "ezdesk/transport/rtp_packet.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ezdesk::transport
{

enum class WebRtcState : std::uint8_t
{
    new_session,
    connecting,
    connected,
    disconnected,
    failed,
    closed,
};

struct WebRtcDescription final
{
    std::string type;
    std::string sdp;
};

struct WebRtcCandidate final
{
    std::string candidate;
    std::string mid;
};

struct WebRtcIceServer final
{
    std::string url;
    std::string username;
    std::string credential;
};

struct WebRtcVideoConfig final
{
    bool send_video{};
    bool send_audio{};
    bool receive_video{};
    bool receive_audio{};
    std::uint32_t ssrc{0x455A444Bu};
    std::uint8_t payload_type{96};
    std::string mid{"video"};
    std::string cname{"ezdesk-video"};
    std::uint32_t audio_ssrc{0x455A4155u};
    std::uint8_t audio_payload_type{111};
    std::string audio_mid{"audio"};
    std::string audio_cname{"ezdesk-audio"};
    std::string bind_address;
    std::uint16_t port_range_begin{20'000};
    std::uint16_t port_range_end{40'000};
    std::size_t mtu{1200};
    std::vector<WebRtcIceServer> ice_servers;
    bool relay_only{};
    bool create_data_channel{};
    std::string data_channel_label{"ezdesk-control-v1"};
    std::string data_channel_protocol{"ezdesk-control-v1"};
    std::size_t maximum_data_message_size{256 * 1024};
};

struct WebRtcCallbacks final
{
    std::function<void(WebRtcDescription)> on_local_description;
    std::function<void(WebRtcCandidate)> on_local_candidate;
    std::function<void(WebRtcState)> on_state_change;
    std::function<void(RtpPacket)> on_rtp;
    std::function<void(std::vector<std::uint8_t>)> on_rtcp;
    std::function<void()> on_data_channel_open;
    std::function<void(std::vector<std::uint8_t>)> on_data_message;
    std::function<void(std::string)> on_error;
};

struct WebRtcSessionStats final
{
    WebRtcState state{WebRtcState::new_session};
    std::uint64_t rtp_packets_sent{};
    std::uint64_t rtp_packets_received{};
    std::uint64_t bytes_sent{};
    std::uint64_t bytes_received{};
    std::uint32_t receiving_tracks{};
    std::uint64_t data_messages_sent{};
    std::uint64_t data_messages_received{};
    std::string local_address;
    std::string remote_address;
    std::string local_candidate_type;
    std::string remote_candidate_type;
    std::string remote_fingerprint;
};

class WebRtcVideoSession final
{
public:
    ~WebRtcVideoSession();
    WebRtcVideoSession(WebRtcVideoSession&& other) noexcept;
    WebRtcVideoSession& operator=(WebRtcVideoSession&& other) noexcept;
    WebRtcVideoSession(const WebRtcVideoSession&) = delete;
    WebRtcVideoSession& operator=(const WebRtcVideoSession&) = delete;

    [[nodiscard]] static TransportStatus create(
        const WebRtcVideoConfig& config,
        WebRtcCallbacks callbacks,
        std::unique_ptr<WebRtcVideoSession>& session) noexcept;

    [[nodiscard]] TransportStatus start_offer() noexcept;
    [[nodiscard]] TransportStatus start_answer() noexcept;
    [[nodiscard]] TransportStatus set_remote_description(const WebRtcDescription& description) noexcept;
    [[nodiscard]] TransportStatus add_remote_candidate(const WebRtcCandidate& candidate) noexcept;
    [[nodiscard]] TransportStatus send_rtp(const RtpPacket& packet) noexcept;
    [[nodiscard]] TransportStatus send_audio_rtp(const RtpPacket& packet) noexcept;
    [[nodiscard]] TransportStatus send_data(std::span<const std::uint8_t> message) noexcept;

    [[nodiscard]] bool connected() const noexcept;
    [[nodiscard]] WebRtcSessionStats stats() const noexcept;
    void close() noexcept;

private:
    struct Impl;
    explicit WebRtcVideoSession(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::transport
