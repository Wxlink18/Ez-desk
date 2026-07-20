#include "ezdesk/transport/rtp_packet.hpp"

#include <algorithm>
#include <limits>

namespace ezdesk::transport
{
namespace
{

void write_u16(std::uint8_t* output, const std::uint16_t value) noexcept
{
    output[0] = static_cast<std::uint8_t>(value >> 8u);
    output[1] = static_cast<std::uint8_t>(value);
}

void write_u32(std::uint8_t* output, const std::uint32_t value) noexcept
{
    output[0] = static_cast<std::uint8_t>(value >> 24u);
    output[1] = static_cast<std::uint8_t>(value >> 16u);
    output[2] = static_cast<std::uint8_t>(value >> 8u);
    output[3] = static_cast<std::uint8_t>(value);
}

std::uint16_t read_u16(const std::uint8_t* input) noexcept
{
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(input[0]) << 8u) | input[1]);
}

std::uint32_t read_u32(const std::uint8_t* input) noexcept
{
    return (static_cast<std::uint32_t>(input[0]) << 24u) |
        (static_cast<std::uint32_t>(input[1]) << 16u) |
        (static_cast<std::uint32_t>(input[2]) << 8u) |
        input[3];
}

} // namespace

TransportStatus serialize_rtp(const RtpPacket& packet, std::vector<std::uint8_t>& wire) noexcept
{
    if (packet.payload_type > 127 ||
        packet.payload.size() > std::numeric_limits<std::uint16_t>::max())
    {
        return TransportStatus::invalid_argument;
    }

    try
    {
        wire.resize(rtp_fixed_header_size + packet.payload.size());
        wire[0] = 0x80; // RTP version 2，无 CSRC、扩展与 padding。
        wire[1] = static_cast<std::uint8_t>((packet.marker ? 0x80u : 0u) | packet.payload_type);
        write_u16(wire.data() + 2, packet.sequence_number);
        write_u32(wire.data() + 4, packet.timestamp);
        write_u32(wire.data() + 8, packet.ssrc);
        std::copy(packet.payload.begin(), packet.payload.end(), wire.begin() + rtp_fixed_header_size);
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus parse_rtp(const std::span<const std::uint8_t> wire, RtpPacket& packet) noexcept
{
    if (wire.size() < rtp_fixed_header_size || (wire[0] >> 6u) != 2u)
    {
        return TransportStatus::malformed_packet;
    }

    const bool padding = (wire[0] & 0x20u) != 0;
    const bool extension = (wire[0] & 0x10u) != 0;
    const std::size_t csrc_count = wire[0] & 0x0Fu;
    std::size_t header_size = rtp_fixed_header_size + csrc_count * 4u;
    if (wire.size() < header_size)
    {
        return TransportStatus::malformed_packet;
    }

    if (extension)
    {
        if (wire.size() < header_size + 4u)
        {
            return TransportStatus::malformed_packet;
        }
        const std::size_t extension_words = read_u16(wire.data() + header_size + 2u);
        header_size += 4u + extension_words * 4u;
        if (wire.size() < header_size)
        {
            return TransportStatus::malformed_packet;
        }
    }

    std::size_t payload_end = wire.size();
    if (padding)
    {
        const std::size_t padding_size = wire.back();
        if (padding_size == 0 || padding_size > payload_end - header_size)
        {
            return TransportStatus::malformed_packet;
        }
        payload_end -= padding_size;
    }

    try
    {
        packet.payload_type = wire[1] & 0x7Fu;
        packet.marker = (wire[1] & 0x80u) != 0;
        packet.sequence_number = read_u16(wire.data() + 2);
        packet.timestamp = read_u32(wire.data() + 4);
        packet.ssrc = read_u32(wire.data() + 8);
        packet.payload.assign(wire.begin() + header_size, wire.begin() + payload_end);
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

} // namespace ezdesk::transport
