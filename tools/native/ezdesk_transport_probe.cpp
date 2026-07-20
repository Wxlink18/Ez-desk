#include "ezdesk/transport/h264_rtp.hpp"
#include "ezdesk/transport/rtcp.hpp"
#include "ezdesk/transport/rtp_packet.hpp"
#include "ezdesk/transport/udp_channel.hpp"
#include "ezdesk/transport/sender_feedback.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <memory>
#include <vector>

int main()
{
    using namespace ezdesk::transport;
    std::unique_ptr<UdpChannel> sender;
    std::unique_ptr<UdpChannel> receiver_socket;
    if (UdpChannel::bind("127.0.0.1", 0, sender) != TransportStatus::ok ||
        UdpChannel::bind("127.0.0.1", 0, receiver_socket) != TransportStatus::ok)
    {
        std::cerr << "Unable to bind UDP loopback sockets.\n";
        return 1;
    }

    H264RtpConfig config;
    config.ssrc = 0x455A444B;
    config.initial_sequence = 4000;
    config.max_packet_size = 1200;
    std::vector<std::uint8_t> source{0, 0, 0, 1, 0x67, 0x64, 0, 0x1F,
                                     0, 0, 0, 1, 0x68, 0xEE, 0x3C, 0x80,
                                     0, 0, 0, 1, 0x65};
    for (std::uint32_t value = 0; value < 5000; ++value)
        source.push_back(static_cast<std::uint8_t>((value * 17u + 9u) & 0xFFu));

    H264RtpPacketizer packetizer(config);
    SenderFeedbackController feedback_controller(config.ssrc);
    std::vector<RtpPacket> packets;
    if (packetizer.packetize(source, 123'456, packets) != TransportStatus::ok || packets.size() < 5)
    {
        std::cerr << "Packetizer did not create the expected FU-A packets.\n";
        return 1;
    }

    // 故意先跳过一个 RTP 包，接收端必须产生 NACK；随后重传并恢复完整帧。
    const std::size_t dropped_index = 2;
    const auto sent_at = std::chrono::steady_clock::now();
    for (std::size_t index = 0; index < packets.size(); ++index)
    {
        if (feedback_controller.remember(packets[index], sent_at) != TransportStatus::ok) return 1;
        if (index == dropped_index) continue;
        std::vector<std::uint8_t> wire;
        if (serialize_rtp(packets[index], wire) != TransportStatus::ok ||
            sender->send_to("127.0.0.1", receiver_socket->local_port(), wire) != TransportStatus::ok)
            return 1;
    }

    H264RtpReceiver receiver(config);
    std::vector<H264AccessUnit> completed;
    std::vector<std::uint16_t> requested;
    for (std::size_t count = 0; count < packets.size() - 1u; ++count)
    {
        std::vector<std::uint8_t> wire;
        RtpPacket packet;
        if (receiver_socket->receive(wire, std::chrono::milliseconds(500)) != TransportStatus::ok ||
            parse_rtp(wire, packet) != TransportStatus::ok) return 1;
        std::vector<std::uint16_t> nack;
        (void)receiver.push(std::move(packet), std::chrono::steady_clock::now(), completed, nack);
        requested.insert(requested.end(), nack.begin(), nack.end());
    }

    const auto missing_sequence = packets[dropped_index].sequence_number;
    if (std::find(requested.begin(), requested.end(), missing_sequence) == requested.end())
    {
        std::cerr << "Receiver did not request the dropped RTP packet.\n";
        return 1;
    }

    std::vector<std::uint8_t> nack_wire;
    RtcpNack nack{0x434F4E54, config.ssrc, {missing_sequence}};
    RtcpNack parsed_nack;
    if (serialize_rtcp_nack(nack, nack_wire) != TransportStatus::ok ||
        receiver_socket->send_to("127.0.0.1", sender->local_port(), nack_wire) != TransportStatus::ok)
        return 1;
    std::vector<std::uint8_t> feedback;
    if (sender->receive(feedback, std::chrono::milliseconds(500)) != TransportStatus::ok ||
        parse_rtcp_nack(feedback, parsed_nack) != TransportStatus::ok ||
        parsed_nack.lost_sequences != nack.lost_sequences) return 1;

    std::vector<RtpPacket> retransmission_packets;
    if (feedback_controller.handle_nack(parsed_nack, std::chrono::steady_clock::now(), retransmission_packets) !=
            TransportStatus::ok ||
        retransmission_packets.size() != 1) return 1;
    std::vector<std::uint8_t> retransmission;
    if (serialize_rtp(retransmission_packets.front(), retransmission) != TransportStatus::ok ||
        sender->send_to("127.0.0.1", receiver_socket->local_port(), retransmission) != TransportStatus::ok)
        return 1;
    RtpPacket recovered;
    if (receiver_socket->receive(feedback, std::chrono::milliseconds(500)) != TransportStatus::ok ||
        parse_rtp(feedback, recovered) != TransportStatus::ok) return 1;
    requested.clear();
    if (receiver.push(std::move(recovered), std::chrono::steady_clock::now(), completed, requested) !=
            TransportStatus::ok ||
        completed.size() != 1 || completed[0].annex_b != source)
    {
        std::cerr << "Retransmitted access unit was not recovered.\n";
        return 1;
    }

    bool key_frame_requested = false;
    const RtcpPli pli{0x434F4E54, config.ssrc};
    if (feedback_controller.handle_pli(pli, std::chrono::steady_clock::now(), key_frame_requested) !=
            TransportStatus::ok || !key_frame_requested)
        return 1;

    std::cout << "UDP RTP loopback passed:\n"
              << " sender_port=" << sender->local_port() << '\n'
              << " receiver_port=" << receiver_socket->local_port() << '\n'
              << " rtp_packets=" << packets.size() << '\n'
              << " retransmitted_sequence=" << missing_sequence << '\n'
              << " access_unit_bytes=" << completed[0].annex_b.size() << '\n'
              << " history_retransmissions=" << feedback_controller.stats().retransmissions << '\n'
              << " pli_requests=" << feedback_controller.stats().pli_requests << '\n'
              << " out_of_order_packets=" << receiver.stats().out_of_order_packets << '\n'
              << " jitter_ms=" << receiver.stats().jitter_ms << '\n';
    return 0;
}
