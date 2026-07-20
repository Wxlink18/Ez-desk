#include "ezdesk/transport/h264_rtp.hpp"
#include "ezdesk/transport/adaptive_controller.hpp"
#include "ezdesk/transport/network_impairment.hpp"
#include "ezdesk/transport/media_adaptation.hpp"
#include "ezdesk/transport/rtcp.hpp"
#include "ezdesk/transport/rtp_packet.hpp"
#include "ezdesk/transport/sender_feedback.hpp"
#ifdef EZDESK_HAS_WEBRTC
#include "ezdesk/transport/webrtc_session.hpp"
#endif

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

namespace
{

bool require(const bool condition, const char* message)
{
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

} // namespace

int main()
{
    using namespace ezdesk::transport;
#ifdef EZDESK_HAS_WEBRTC
    {
        std::unique_ptr<WebRtcVideoSession> invalid_session;
        WebRtcVideoConfig relay_without_turn;
        relay_without_turn.relay_only = true;
        if (!require(WebRtcVideoSession::create(relay_without_turn, {}, invalid_session) ==
                         TransportStatus::invalid_argument,
                     "relay-only session accepted without TURN") ||
            !require(!invalid_session, "invalid relay-only session was created")) return 1;

        WebRtcVideoConfig stun_with_secret;
        stun_with_secret.ice_servers.push_back({"stun:127.0.0.1:3478", "unexpected", "secret"});
        if (!require(WebRtcVideoSession::create(stun_with_secret, {}, invalid_session) ==
                         TransportStatus::invalid_argument,
                     "STUN server accepted TURN credentials")) return 1;

        WebRtcVideoConfig excessive_servers;
        excessive_servers.ice_servers.resize(9, {"stun:127.0.0.1:3478", {}, {}});
        if (!require(WebRtcVideoSession::create(excessive_servers, {}, invalid_session) ==
                         TransportStatus::invalid_argument,
                     "ICE server count bound was not enforced")) return 1;
    }
#endif

    H264RtpConfig config;
    config.ssrc = 0x10203040;
    config.initial_sequence = 65'534;
    config.max_packet_size = 300;

    // SPS + PPS + 大 IDR，覆盖单 NAL、FU-A、序列号回绕和 marker。
    std::vector<std::uint8_t> access_unit{0, 0, 0, 1, 0x67, 0x64, 0, 0x1F,
                                          0, 0, 0, 1, 0x68, 0xEE, 0x3C, 0x80,
                                          0, 0, 0, 1, 0x65};
    for (std::uint32_t value = 0; value < 900; ++value)
        access_unit.push_back(static_cast<std::uint8_t>((value * 31u) & 0xFFu));

    H264RtpPacketizer packetizer(config);
    std::vector<RtpPacket> packets;
    if (!require(packetizer.packetize(access_unit, 90'000, packets) == TransportStatus::ok,
                 "packetize failed") ||
        !require(packets.size() >= 6, "expected fragmented packets") ||
        !require(packets.back().marker, "last packet must carry marker") ||
        !require(packets[2].sequence_number == 0, "sequence number did not wrap")) return 1;

    for (const auto& packet : packets)
    {
        std::vector<std::uint8_t> wire;
        RtpPacket parsed;
        if (!require(serialize_rtp(packet, wire) == TransportStatus::ok, "RTP serialization failed") ||
            !require(wire.size() <= config.max_packet_size, "RTP exceeds configured MTU") ||
            !require(parse_rtp(wire, parsed) == TransportStatus::ok, "RTP parse failed") ||
            !require(parsed.sequence_number == packet.sequence_number && parsed.payload == packet.payload,
                     "RTP roundtrip mismatch")) return 1;
    }

    H264RtpReceiver receiver(config);
    std::vector<H264AccessUnit> completed;
    std::vector<std::uint16_t> nack;
    const auto now = std::chrono::steady_clock::now();
    if (!require(receiver.push(packets[0], now, completed, nack) == TransportStatus::ok, "first packet failed") ||
        !require(receiver.push(packets[2], now + std::chrono::milliseconds(3), completed, nack) ==
                     TransportStatus::would_block,
                 "out-of-order packet did not block") ||
        !require(std::find(nack.begin(), nack.end(), packets[1].sequence_number) != nack.end(),
                 "missing sequence was not NACKed")) return 1;

    nack.clear();
    if (!require(receiver.push(packets[1], now + std::chrono::milliseconds(4), completed, nack) ==
                     TransportStatus::ok,
                 "reordered packet recovery failed")) return 1;
    for (std::size_t index = 3; index < packets.size(); ++index)
        if (!require(receiver.push(packets[index], now + std::chrono::milliseconds(index * 2), completed, nack) ==
                         TransportStatus::ok,
                     "ordered receiver push failed")) return 1;

    if (!require(completed.size() == 1, "access unit was not completed") ||
        !require(completed[0].annex_b == access_unit, "depacketized Annex-B differs") ||
        !require(completed[0].key_frame, "IDR was not recognized") ||
        !require(receiver.stats().out_of_order_packets == 1, "out-of-order statistic mismatch") ||
        !require(receiver.stats().packets_lost == 1 && receiver.stats().packets_recovered == 1,
                 "loss/recovery statistic mismatch")) return 1;

    RtcpNack nack_packet{0xAABBCCDD, config.ssrc, {100, 101, 105, 120}};
    std::vector<std::uint8_t> rtcp_wire;
    RtcpNack parsed_nack;
    if (!require(serialize_rtcp_nack(nack_packet, rtcp_wire) == TransportStatus::ok, "NACK serialize failed") ||
        !require(parse_rtcp_nack(rtcp_wire, parsed_nack) == TransportStatus::ok, "NACK parse failed") ||
        !require(parsed_nack.lost_sequences == nack_packet.lost_sequences, "NACK roundtrip mismatch")) return 1;

    RtcpPli pli{0xAABBCCDD, config.ssrc};
    RtcpPli parsed_pli;
    if (!require(serialize_rtcp_pli(pli, rtcp_wire) == TransportStatus::ok, "PLI serialize failed") ||
        !require(parse_rtcp_pli(rtcp_wire, parsed_pli) == TransportStatus::ok, "PLI parse failed") ||
        !require(parsed_pli.sender_ssrc == pli.sender_ssrc && parsed_pli.media_ssrc == pli.media_ssrc,
                 "PLI roundtrip mismatch")) return 1;

    SendHistoryConfig history_config{.max_packets = 3, .max_age = std::chrono::milliseconds(100)};
    SenderFeedbackController feedback(config.ssrc, history_config, std::chrono::milliseconds(250));
    const auto sent_at = now + std::chrono::seconds(1);
    for (std::size_t index = 0; index < 4; ++index)
        if (!require(feedback.remember(packets[index], sent_at + std::chrono::milliseconds(index)) ==
                         TransportStatus::ok,
                     "send history store failed")) return 1;
    if (!require(feedback.history_size() == 3, "packet-count history bound was not enforced")) return 1;

    RtcpNack history_nack{0xAABBCCDD, config.ssrc,
                          {packets[0].sequence_number, packets[2].sequence_number}};
    std::vector<RtpPacket> retransmissions;
    if (!require(feedback.handle_nack(history_nack, sent_at + std::chrono::milliseconds(10), retransmissions) ==
                     TransportStatus::ok,
                 "feedback NACK failed") ||
        !require(retransmissions.size() == 1 &&
                     retransmissions[0].sequence_number == packets[2].sequence_number,
                 "history hit/miss result mismatch") ||
        !require(feedback.stats().retransmission_misses == 1, "history miss statistic mismatch")) return 1;

    bool request_key_frame = false;
    if (!require(feedback.handle_pli(pli, sent_at, request_key_frame) == TransportStatus::ok && request_key_frame,
                 "first PLI was not accepted") ||
        !require(feedback.handle_pli(pli, sent_at + std::chrono::milliseconds(20), request_key_frame) ==
                     TransportStatus::ok && !request_key_frame,
                 "PLI debounce failed") ||
        !require(feedback.handle_pli(pli, sent_at + std::chrono::milliseconds(300), request_key_frame) ==
                     TransportStatus::ok && request_key_frame,
                 "PLI after debounce interval was not accepted")) return 1;

    history_nack.lost_sequences = {packets[3].sequence_number};
    if (!require(feedback.handle_nack(history_nack, sent_at + std::chrono::milliseconds(500), retransmissions) ==
                     TransportStatus::ok,
                 "expired NACK handling failed") ||
        !require(retransmissions.empty(), "expired packet was retransmitted") ||
        !require(feedback.history_size() == 0, "time-based history bound was not enforced")) return 1;

    RtcpReceiverReport report{.sender_ssrc = 0xAABBCCDD,
                              .source_ssrc = config.ssrc,
                              .fraction_lost = 26,
                              .cumulative_packets_lost = -2,
                              .extended_highest_sequence = 70'000,
                              .interarrival_jitter = 900,
                              .last_sender_report = 10u * 65'536u,
                              .delay_since_last_sender_report = 65'536u / 10u};
    RtcpReceiverReport parsed_report;
    std::chrono::milliseconds measured_rtt;
    if (!require(serialize_rtcp_receiver_report(report, rtcp_wire) == TransportStatus::ok,
                 "receiver report serialize failed") ||
        !require(parse_rtcp_receiver_report(rtcp_wire, parsed_report) == TransportStatus::ok,
                 "receiver report parse failed") ||
        !require(parsed_report.cumulative_packets_lost == -2 && parsed_report.fraction_lost == 26,
                 "receiver report roundtrip mismatch") ||
        !require(calculate_rtcp_rtt(report.last_sender_report + report.delay_since_last_sender_report +
                                       13'107u,
                                   parsed_report, measured_rtt) == TransportStatus::ok,
                 "RTCP RTT calculation failed") ||
        !require(measured_rtt == std::chrono::milliseconds(200), "RTCP RTT value mismatch") ||
        !require(feedback.update_network_timing(measured_rtt, std::chrono::milliseconds(25)) ==
                     TransportStatus::ok,
                 "dynamic retransmission window update failed") ||
        !require(feedback.retransmission_window() == std::chrono::milliseconds(550),
                 "dynamic retransmission window mismatch")) return 1;

    AdaptiveBitrateController adaptive;
    AdaptiveDecision decision;
    const NetworkQualitySample congestion{.loss_ratio = 0.08, .rtt_ms = 280.0, .jitter_ms = 65.0,
                                           .nack_count = 12};
    if (!require(adaptive.update(congestion, decision) == TransportStatus::ok,
                 "congestion sample rejected") ||
        !require(decision.condition == NetworkCondition::congested && decision.target_bit_rate == 6'400'000,
                 "congestion decrease mismatch") ||
        !require(decision.retransmission_window == std::chrono::milliseconds(870),
                 "adaptive retransmission window mismatch")) return 1;
    const NetworkQualitySample healthy{.loss_ratio = 0.0, .rtt_ms = 40.0, .jitter_ms = 3.0};
    for (int sample = 0; sample < 3; ++sample)
        if (!require(adaptive.update(healthy, decision) == TransportStatus::ok, "healthy sample rejected"))
            return 1;
    if (!require(decision.target_bit_rate == 6'720'000 && decision.bit_rate_changed,
                 "healthy additive recovery mismatch")) return 1;
    const NetworkQualitySample severe{.loss_ratio = 0.15, .rtt_ms = 600.0, .jitter_ms = 100.0,
                                      .nack_count = 20, .pli_received = true};
    if (!require(adaptive.update(severe, decision) == TransportStatus::ok,
                 "severe sample rejected") ||
        !require(decision.condition == NetworkCondition::severe && decision.target_bit_rate == 4'032'000 &&
                     decision.request_key_frame,
                 "severe backoff mismatch")) return 1;

    MediaAdaptationCoordinator media_adaptation;
    MediaAdaptationDecision media_decision;
    AdaptiveDecision stable_network;
    stable_network.target_bit_rate = 8'000'000;
    stable_network.condition = NetworkCondition::stable;
    if (!require(media_adaptation.update(stable_network, 1920, 1080, true, media_decision) ==
                     TransportStatus::ok,
                 "media adaptation stable update failed") ||
        !require(media_decision.encode_width == 1920 && media_decision.encode_height == 1080 &&
                     media_decision.maximum_frame_rate == 60 && media_decision.audio_bit_rate == 96'000,
                 "stable media profile mismatch")) return 1;

    AdaptiveDecision severe_network;
    severe_network.target_bit_rate = 1'000'000;
    severe_network.condition = NetworkCondition::severe;
    severe_network.request_key_frame = true;
    if (!require(media_adaptation.update(severe_network, 1920, 1080, true, media_decision) ==
                     TransportStatus::ok,
                 "media adaptation severe update failed") ||
        !require(media_decision.encode_width == 960 && media_decision.encode_height == 540 &&
                     media_decision.maximum_frame_rate == 15 && media_decision.audio_bit_rate == 48'000 &&
                     media_decision.restart_video_encoder && media_decision.request_key_frame,
                 "severe media profile mismatch")) return 1;

    for (int sample = 0; sample < 4; ++sample)
        if (!require(media_adaptation.update(stable_network, 1920, 1080, true, media_decision) ==
                         TransportStatus::ok && media_decision.encode_width == 960,
                     "resolution upgraded before hysteresis threshold")) return 1;
    if (!require(media_adaptation.update(stable_network, 1920, 1080, true, media_decision) ==
                     TransportStatus::ok && media_decision.encode_width == 1440 &&
                     media_decision.restart_video_encoder && media_decision.request_key_frame,
                 "first hysteretic resolution upgrade failed")) return 1;
    for (int sample = 0; sample < 5; ++sample)
        if (!require(media_adaptation.update(stable_network, 1920, 1080, false, media_decision) ==
                         TransportStatus::ok,
                     "second hysteretic resolution update failed")) return 1;
    if (!require(media_decision.encode_width == 1920 && media_decision.audio_bit_rate == 0,
                 "full-resolution or audio-disable adaptation failed")) return 1;

    NetworkImpairmentConfig impairment_config{.loss_every_nth = 10,
                                               .duplicate_every_nth = 15,
                                               .reorder_every_nth = 7,
                                               .base_delay = std::chrono::milliseconds(20),
                                               .jitter = std::chrono::milliseconds(5),
                                               .bandwidth_bits_per_second = 2'000'000,
                                               .max_queue_packets = 128};
    DeterministicNetworkLink impaired_link(impairment_config);
    for (std::uint16_t sequence = 1; sequence <= 30; ++sequence)
    {
        RtpPacket sample_packet{.payload_type = 96, .sequence_number = sequence, .timestamp = 90'000,
                                .ssrc = config.ssrc, .payload = std::vector<std::uint8_t>(200, 0x5A)};
        if (!require(impaired_link.submit(sample_packet, now) == TransportStatus::ok,
                     "network impairment submit failed")) return 1;
    }
    std::vector<RtpPacket> delivered;
    if (!require(impaired_link.poll(now + std::chrono::seconds(2), delivered) == TransportStatus::ok,
                 "network impairment poll failed") ||
        !require(impaired_link.stats().packets_dropped == 3 &&
                     impaired_link.stats().packets_duplicated == 1 &&
                     impaired_link.stats().packets_reordered == 4,
                 "network impairment counters mismatch") ||
        !require(delivered.size() == 28 && impaired_link.queued_packets() == 0,
                 "network impairment delivery mismatch")) return 1;

    std::cout << "Transport tests passed: packets=" << packets.size()
              << " out_of_order=" << receiver.stats().out_of_order_packets
              << " retransmissions=" << feedback.stats().retransmissions
              << " pli_suppressed=" << feedback.stats().pli_suppressed
              << " rtt_ms=" << measured_rtt.count()
              << " adaptive_bitrate=" << adaptive.target_bit_rate()
              << " adapted_resolution=" << media_decision.encode_width << 'x' << media_decision.encode_height
              << " adapted_audio_bitrate=" << media_decision.audio_bit_rate
              << " impaired_drops=" << impaired_link.stats().packets_dropped
              << " jitter_ms=" << receiver.stats().jitter_ms << '\n';
    return 0;
}
