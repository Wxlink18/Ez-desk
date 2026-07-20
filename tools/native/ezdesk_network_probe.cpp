#include "ezdesk/transport/adaptive_controller.hpp"
#include "ezdesk/transport/network_impairment.hpp"
#include "ezdesk/transport/rtcp.hpp"
#include "ezdesk/transport/sender_feedback.hpp"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <vector>

int main()
{
    using namespace ezdesk::transport;
    using namespace std::chrono_literals;

    constexpr std::uint32_t media_ssrc = 0x455A444Bu;
    const auto started_at = std::chrono::steady_clock::now();
    DeterministicNetworkLink link({.loss_every_nth = 10,
                                   .duplicate_every_nth = 25,
                                   .reorder_every_nth = 7,
                                   .base_delay = 60ms,
                                   .jitter = 20ms,
                                   .bandwidth_bits_per_second = 2'000'000,
                                   .max_queue_packets = 256});
    for (std::uint16_t sequence = 1; sequence <= 100; ++sequence)
    {
        RtpPacket packet{.payload_type = 96,
                         .sequence_number = sequence,
                         .timestamp = 90'000u + static_cast<std::uint32_t>(sequence) * 3'000u,
                         .ssrc = media_ssrc,
                         .payload = std::vector<std::uint8_t>(1'000, static_cast<std::uint8_t>(sequence))};
        if (link.submit(packet, started_at) != TransportStatus::ok) return 1;
    }
    std::vector<RtpPacket> delivered;
    if (link.poll(started_at + 5s, delivered) != TransportStatus::ok) return 1;

    RtcpReceiverReport report{.sender_ssrc = 0x52454356u,
                              .source_ssrc = media_ssrc,
                              .fraction_lost = 26,
                              .cumulative_packets_lost = 10,
                              .extended_highest_sequence = 100,
                              .interarrival_jitter = 1'800,
                              .last_sender_report = 100u * 65'536u,
                              .delay_since_last_sender_report = 6'554u};
    std::vector<std::uint8_t> report_wire;
    RtcpReceiverReport parsed_report;
    std::chrono::milliseconds rtt;
    const auto arrival = report.last_sender_report + report.delay_since_last_sender_report + 20'972u;
    if (serialize_rtcp_receiver_report(report, report_wire) != TransportStatus::ok ||
        parse_rtcp_receiver_report(report_wire, parsed_report) != TransportStatus::ok ||
        calculate_rtcp_rtt(arrival, parsed_report, rtt) != TransportStatus::ok || rtt != 320ms)
        return 1;

    SenderFeedbackController feedback(media_ssrc);
    if (feedback.update_network_timing(rtt, 20ms) != TransportStatus::ok ||
        feedback.retransmission_window() != 770ms)
        return 1;

    AdaptiveBitrateController controller;
    AdaptiveDecision decision;
    const NetworkQualitySample healthy{.loss_ratio = 0.0, .rtt_ms = 45.0, .jitter_ms = 4.0};
    for (int index = 0; index < 3; ++index)
        if (controller.update(healthy, decision) != TransportStatus::ok) return 1;
    const auto healthy_bit_rate = decision.target_bit_rate;

    if (controller.update({.loss_ratio = 0.10, .rtt_ms = 320.0, .jitter_ms = 20.0, .nack_count = 10},
                          decision) != TransportStatus::ok)
        return 1;
    const auto congested_bit_rate = decision.target_bit_rate;
    if (controller.update({.loss_ratio = 0.15, .rtt_ms = 520.0, .jitter_ms = 80.0,
                           .nack_count = 20, .pli_received = true}, decision) != TransportStatus::ok)
        return 1;
    const auto severe_bit_rate = decision.target_bit_rate;
    for (int index = 0; index < 3; ++index)
        if (controller.update(healthy, decision) != TransportStatus::ok) return 1;
    const auto recovered_bit_rate = decision.target_bit_rate;

    const auto& stats = link.stats();
    if (stats.packets_submitted != 100 || stats.packets_dropped != 10 ||
        stats.packets_duplicated != 2 || stats.packets_reordered != 13 || delivered.size() != 92 ||
        healthy_bit_rate != 8'400'000 || congested_bit_rate != 6'720'000 ||
        severe_bit_rate != 4'032'000 || recovered_bit_rate != 4'282'000)
        return 1;

    std::cout << "M3.4 network adaptation probe passed:\n"
              << " submitted=" << stats.packets_submitted << " delivered=" << stats.packets_delivered
              << " dropped=" << stats.packets_dropped << " duplicated=" << stats.packets_duplicated
              << " reordered=" << stats.packets_reordered << '\n'
              << " rtt_ms=" << rtt.count()
              << " retransmission_window_ms=" << feedback.retransmission_window().count() << '\n'
              << " bitrate_healthy=" << healthy_bit_rate
              << " bitrate_congested=" << congested_bit_rate
              << " bitrate_severe=" << severe_bit_rate
              << " bitrate_recovered=" << recovered_bit_rate << '\n'
              << "{\"stage\":\"M3.4\",\"status\":\"passed\",\"submitted\":" << stats.packets_submitted
              << ",\"delivered\":" << stats.packets_delivered << ",\"dropped\":" << stats.packets_dropped
              << ",\"rttMs\":" << rtt.count() << ",\"retransmissionWindowMs\":"
              << feedback.retransmission_window().count() << ",\"finalBitrate\":" << recovered_bit_rate
              << "}\n";
    return 0;
}
