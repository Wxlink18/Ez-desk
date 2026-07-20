#include "ezdesk/transport/rtcp.hpp"

#include <algorithm>
#include <set>

namespace ezdesk::transport
{
namespace
{

constexpr std::uint8_t rtcp_version_and_fmt = 0x81;
constexpr std::uint8_t rtp_feedback_type = 205;
constexpr std::uint8_t payload_feedback_type = 206;
constexpr std::uint8_t receiver_report_type = 201;
constexpr std::uint8_t rtcp_version_one_report = 0x81;

void write_u16(std::vector<std::uint8_t>& out, const std::uint16_t value)
{
    out.push_back(static_cast<std::uint8_t>(value >> 8u));
    out.push_back(static_cast<std::uint8_t>(value));
}

void write_u32(std::vector<std::uint8_t>& out, const std::uint32_t value)
{
    out.push_back(static_cast<std::uint8_t>(value >> 24u));
    out.push_back(static_cast<std::uint8_t>(value >> 16u));
    out.push_back(static_cast<std::uint8_t>(value >> 8u));
    out.push_back(static_cast<std::uint8_t>(value));
}

std::uint16_t read_u16(const std::uint8_t* in) noexcept
{
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(in[0]) << 8u) | in[1]);
}

std::uint32_t read_u32(const std::uint8_t* in) noexcept
{
    return (static_cast<std::uint32_t>(in[0]) << 24u) |
        (static_cast<std::uint32_t>(in[1]) << 16u) |
        (static_cast<std::uint32_t>(in[2]) << 8u) | in[3];
}

TransportStatus validate_feedback_header(
    const std::span<const std::uint8_t> wire,
    const std::uint8_t packet_type) noexcept
{
    if (wire.size() < 12u || wire[0] != rtcp_version_and_fmt || wire[1] != packet_type)
        return TransportStatus::unsupported_packet;
    const std::size_t declared_size = (static_cast<std::size_t>(read_u16(wire.data() + 2u)) + 1u) * 4u;
    return declared_size == wire.size() ? TransportStatus::ok : TransportStatus::malformed_packet;
}

} // namespace

TransportStatus serialize_rtcp_nack(const RtcpNack& nack, std::vector<std::uint8_t>& wire) noexcept
{
    if (nack.lost_sequences.empty()) return TransportStatus::invalid_argument;
    try
    {
        std::set<std::uint16_t> remaining(nack.lost_sequences.begin(), nack.lost_sequences.end());
        wire.clear();
        wire.reserve(12u + remaining.size() * 4u);
        wire.push_back(rtcp_version_and_fmt);
        wire.push_back(rtp_feedback_type);
        write_u16(wire, 0); // 最后按实际 FCI 数量回填 length。
        write_u32(wire, nack.sender_ssrc);
        write_u32(wire, nack.media_ssrc);
        while (!remaining.empty())
        {
            const std::uint16_t pid = *remaining.begin();
            remaining.erase(remaining.begin());
            std::uint16_t blp = 0;
            for (auto iterator = remaining.begin(); iterator != remaining.end();)
            {
                const auto distance = static_cast<std::uint16_t>(*iterator - pid);
                if (distance >= 1u && distance <= 16u)
                {
                    blp |= static_cast<std::uint16_t>(1u << (distance - 1u));
                    iterator = remaining.erase(iterator);
                }
                else ++iterator;
            }
            write_u16(wire, pid);
            write_u16(wire, blp);
        }
        const auto length_words = static_cast<std::uint16_t>(wire.size() / 4u - 1u);
        wire[2] = static_cast<std::uint8_t>(length_words >> 8u);
        wire[3] = static_cast<std::uint8_t>(length_words);
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus parse_rtcp_nack(const std::span<const std::uint8_t> wire, RtcpNack& nack) noexcept
{
    const auto status = validate_feedback_header(wire, rtp_feedback_type);
    if (status != TransportStatus::ok || (wire.size() - 12u) % 4u != 0u) return status;
    try
    {
        nack.sender_ssrc = read_u32(wire.data() + 4u);
        nack.media_ssrc = read_u32(wire.data() + 8u);
        nack.lost_sequences.clear();
        for (std::size_t offset = 12u; offset < wire.size(); offset += 4u)
        {
            const auto pid = read_u16(wire.data() + offset);
            const auto blp = read_u16(wire.data() + offset + 2u);
            nack.lost_sequences.push_back(pid);
            for (std::uint16_t bit = 0; bit < 16u; ++bit)
                if ((blp & (1u << bit)) != 0)
                    nack.lost_sequences.push_back(static_cast<std::uint16_t>(pid + bit + 1u));
        }
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus serialize_rtcp_pli(const RtcpPli& pli, std::vector<std::uint8_t>& wire) noexcept
{
    try
    {
        wire.clear();
        wire.reserve(12);
        wire.push_back(rtcp_version_and_fmt);
        wire.push_back(payload_feedback_type);
        write_u16(wire, 2); // 12 字节，即 length = 12 / 4 - 1。
        write_u32(wire, pli.sender_ssrc);
        write_u32(wire, pli.media_ssrc);
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus parse_rtcp_pli(const std::span<const std::uint8_t> wire, RtcpPli& pli) noexcept
{
    const auto status = validate_feedback_header(wire, payload_feedback_type);
    if (status != TransportStatus::ok) return status;
    if (wire.size() != 12u) return TransportStatus::malformed_packet;
    pli.sender_ssrc = read_u32(wire.data() + 4u);
    pli.media_ssrc = read_u32(wire.data() + 8u);
    return TransportStatus::ok;
}

TransportStatus serialize_rtcp_receiver_report(
    const RtcpReceiverReport& report,
    std::vector<std::uint8_t>& wire) noexcept
{
    if (report.cumulative_packets_lost < -8'388'608 || report.cumulative_packets_lost > 8'388'607)
        return TransportStatus::invalid_argument;
    try
    {
        wire.clear();
        wire.reserve(32);
        wire.push_back(rtcp_version_one_report);
        wire.push_back(receiver_report_type);
        write_u16(wire, 7); // 一个接收报告块共 32 字节。
        write_u32(wire, report.sender_ssrc);
        write_u32(wire, report.source_ssrc);
        wire.push_back(report.fraction_lost);
        const auto cumulative = static_cast<std::uint32_t>(report.cumulative_packets_lost) & 0x00FF'FFFFu;
        wire.push_back(static_cast<std::uint8_t>(cumulative >> 16u));
        wire.push_back(static_cast<std::uint8_t>(cumulative >> 8u));
        wire.push_back(static_cast<std::uint8_t>(cumulative));
        write_u32(wire, report.extended_highest_sequence);
        write_u32(wire, report.interarrival_jitter);
        write_u32(wire, report.last_sender_report);
        write_u32(wire, report.delay_since_last_sender_report);
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus parse_rtcp_receiver_report(
    const std::span<const std::uint8_t> wire,
    RtcpReceiverReport& report) noexcept
{
    if (wire.size() != 32u || wire[0] != rtcp_version_one_report || wire[1] != receiver_report_type)
        return TransportStatus::unsupported_packet;
    if (read_u16(wire.data() + 2u) != 7u) return TransportStatus::malformed_packet;
    report.sender_ssrc = read_u32(wire.data() + 4u);
    report.source_ssrc = read_u32(wire.data() + 8u);
    report.fraction_lost = wire[12];
    auto cumulative = (static_cast<std::uint32_t>(wire[13]) << 16u) |
        (static_cast<std::uint32_t>(wire[14]) << 8u) | wire[15];
    if ((cumulative & 0x0080'0000u) != 0) cumulative |= 0xFF00'0000u;
    report.cumulative_packets_lost = static_cast<std::int32_t>(cumulative);
    report.extended_highest_sequence = read_u32(wire.data() + 16u);
    report.interarrival_jitter = read_u32(wire.data() + 20u);
    report.last_sender_report = read_u32(wire.data() + 24u);
    report.delay_since_last_sender_report = read_u32(wire.data() + 28u);
    return TransportStatus::ok;
}

TransportStatus calculate_rtcp_rtt(
    const std::uint32_t arrival_compact_ntp,
    const RtcpReceiverReport& report,
    std::chrono::milliseconds& rtt) noexcept
{
    rtt = std::chrono::milliseconds::zero();
    if (report.last_sender_report == 0) return TransportStatus::invalid_argument;
    const auto elapsed = arrival_compact_ntp - report.last_sender_report;
    if (elapsed < report.delay_since_last_sender_report) return TransportStatus::invalid_argument;
    const auto round_trip_units = elapsed - report.delay_since_last_sender_report;
    const auto milliseconds = (static_cast<std::uint64_t>(round_trip_units) * 1'000u + 32'768u) / 65'536u;
    rtt = std::chrono::milliseconds{static_cast<std::int64_t>(milliseconds)};
    return TransportStatus::ok;
}

} // namespace ezdesk::transport
