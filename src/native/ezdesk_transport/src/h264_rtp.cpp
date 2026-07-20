#include "ezdesk/transport/h264_rtp.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ezdesk::transport
{
namespace
{

struct NalUnit final
{
    const std::uint8_t* data{};
    std::size_t size{};
};

std::size_t start_code_size(const std::span<const std::uint8_t> bytes, const std::size_t offset) noexcept
{
    if (offset + 3u <= bytes.size() && bytes[offset] == 0 && bytes[offset + 1] == 0)
    {
        if (bytes[offset + 2] == 1) return 3;
        if (offset + 4u <= bytes.size() && bytes[offset + 2] == 0 && bytes[offset + 3] == 1) return 4;
    }
    return 0;
}

std::vector<NalUnit> split_annex_b(const std::span<const std::uint8_t> bytes)
{
    std::vector<NalUnit> result;
    std::size_t offset = 0;
    while (offset < bytes.size() && start_code_size(bytes, offset) == 0) ++offset;
    if (offset == bytes.size())
    {
        if (!bytes.empty()) result.push_back({bytes.data(), bytes.size()});
        return result;
    }

    while (offset < bytes.size())
    {
        const auto prefix = start_code_size(bytes, offset);
        if (prefix == 0) { ++offset; continue; }
        const std::size_t nal_start = offset + prefix;
        std::size_t next = nal_start;
        while (next < bytes.size() && start_code_size(bytes, next) == 0) ++next;
        if (next > nal_start) result.push_back({bytes.data() + nal_start, next - nal_start});
        offset = next;
    }
    return result;
}

std::uint16_t forward_distance(const std::uint16_t from, const std::uint16_t to) noexcept
{
    return static_cast<std::uint16_t>(to - from);
}

bool is_ahead(const std::uint16_t expected, const std::uint16_t value) noexcept
{
    const auto distance = forward_distance(expected, value);
    return distance != 0 && distance < 0x8000u;
}

constexpr std::uint8_t fu_a_type = 28;
constexpr std::uint8_t nal_type_mask = 0x1F;
constexpr std::uint8_t start_bit = 0x80;
constexpr std::uint8_t end_bit = 0x40;
constexpr std::uint8_t idr_type = 5;

} // namespace

H264RtpPacketizer::H264RtpPacketizer(const H264RtpConfig config) noexcept
    : config_(config), next_sequence_(config.initial_sequence)
{
}

TransportStatus H264RtpPacketizer::packetize(
    const std::span<const std::uint8_t> annex_b,
    const std::uint32_t rtp_timestamp,
    std::vector<RtpPacket>& packets) noexcept
{
    if (annex_b.empty() || config_.payload_type > 127 ||
        config_.max_packet_size <= rtp_fixed_header_size + 2u)
    {
        return TransportStatus::invalid_argument;
    }

    try
    {
        const auto nals = split_annex_b(annex_b);
        if (nals.empty()) return TransportStatus::malformed_packet;
        const std::size_t max_payload = config_.max_packet_size - rtp_fixed_header_size;

        for (std::size_t nal_index = 0; nal_index < nals.size(); ++nal_index)
        {
            const auto& nal = nals[nal_index];
            if (nal.size == 0) continue;

            if (nal.size <= max_payload)
            {
                RtpPacket packet;
                packet.payload_type = config_.payload_type;
                packet.marker = nal_index + 1u == nals.size();
                packet.sequence_number = next_sequence_++;
                packet.timestamp = rtp_timestamp;
                packet.ssrc = config_.ssrc;
                packet.payload.assign(nal.data, nal.data + nal.size);
                packets.push_back(std::move(packet));
                continue;
            }

            // RFC 6184 FU-A：保留原 NRI/F 位，NAL type 移入 FU header。
            const std::uint8_t nal_header = nal.data[0];
            const std::uint8_t fu_indicator = static_cast<std::uint8_t>((nal_header & 0xE0u) | fu_a_type);
            const std::uint8_t original_type = nal_header & nal_type_mask;
            std::size_t payload_offset = 1;
            const std::size_t fragment_capacity = max_payload - 2u;
            while (payload_offset < nal.size)
            {
                const std::size_t fragment_size = std::min(fragment_capacity, nal.size - payload_offset);
                const bool first = payload_offset == 1;
                const bool last = payload_offset + fragment_size == nal.size;
                RtpPacket packet;
                packet.payload_type = config_.payload_type;
                packet.marker = last && nal_index + 1u == nals.size();
                packet.sequence_number = next_sequence_++;
                packet.timestamp = rtp_timestamp;
                packet.ssrc = config_.ssrc;
                packet.payload.reserve(fragment_size + 2u);
                packet.payload.push_back(fu_indicator);
                packet.payload.push_back(static_cast<std::uint8_t>(original_type |
                    (first ? start_bit : 0u) | (last ? end_bit : 0u)));
                packet.payload.insert(
                    packet.payload.end(), nal.data + payload_offset, nal.data + payload_offset + fragment_size);
                packets.push_back(std::move(packet));
                payload_offset += fragment_size;
            }
        }
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

std::uint16_t H264RtpPacketizer::next_sequence() const noexcept
{
    return next_sequence_;
}

H264RtpReceiver::H264RtpReceiver(const H264RtpConfig config) noexcept
    : config_(config), expected_sequence_(config.initial_sequence)
{
}

TransportStatus H264RtpReceiver::push(
    RtpPacket packet,
    const std::chrono::steady_clock::time_point arrival_time,
    std::vector<H264AccessUnit>& completed,
    std::vector<std::uint16_t>& nack_sequences) noexcept
{
    if (packet.ssrc != config_.ssrc || packet.payload_type != config_.payload_type || packet.payload.empty())
    {
        return TransportStatus::unsupported_packet;
    }

    ++stats_.packets_received;
    stats_.bytes_received += rtp_fixed_header_size + packet.payload.size();
    update_jitter(packet, arrival_time);

    if (reported_missing_.erase(packet.sequence_number) != 0)
        ++stats_.packets_recovered;

    if (packet.sequence_number == expected_sequence_)
    {
        pending_.emplace(packet.sequence_number, std::move(packet));
        drain_ordered(completed);
        return TransportStatus::ok;
    }

    if (!is_ahead(expected_sequence_, packet.sequence_number))
    {
        ++stats_.duplicate_packets;
        return TransportStatus::ok;
    }

    ++stats_.out_of_order_packets;
    const auto [insert_position, inserted] = pending_.emplace(packet.sequence_number, std::move(packet));
    (void)insert_position;
    if (!inserted)
    {
        ++stats_.duplicate_packets;
        return TransportStatus::ok;
    }

    std::uint16_t gap = 0;
    for (const auto& [sequence, unused] : pending_)
    {
        (void)unused;
        gap = std::max(gap, forward_distance(expected_sequence_, sequence));
    }
    const std::size_t reported = std::min<std::size_t>(gap, config_.reorder_window);
    for (std::size_t i = 0; i < reported; ++i)
    {
        const auto missing = static_cast<std::uint16_t>(expected_sequence_ + i);
        if (!pending_.contains(missing))
        {
            nack_sequences.push_back(missing);
            if (reported_missing_.insert(missing).second) ++stats_.packets_lost;
        }
    }

    if (gap >= config_.reorder_window)
    {
        // 窗口耗尽后不能无限等待；丢弃当前 AU，推进到最早仍可消费的包。
        ++stats_.access_units_dropped;
        current_access_unit_.clear();
        has_current_timestamp_ = false;
        expected_sequence_ = pending_.begin()->first;
        drain_ordered(completed);
        return TransportStatus::access_unit_lost;
    }

    return TransportStatus::would_block;
}

const NetworkStats& H264RtpReceiver::stats() const noexcept
{
    return stats_;
}

void H264RtpReceiver::drain_ordered(std::vector<H264AccessUnit>& completed) noexcept
{
    while (true)
    {
        auto found = pending_.find(expected_sequence_);
        if (found == pending_.end()) break;
        const auto packet = std::move(found->second);
        pending_.erase(found);
        consume_ordered(packet, completed);
        ++expected_sequence_;
    }
}

void H264RtpReceiver::consume_ordered(
    const RtpPacket& packet,
    std::vector<H264AccessUnit>& completed) noexcept
{
    try
    {
        if (!has_current_timestamp_ || current_timestamp_ != packet.timestamp)
        {
            if (has_current_timestamp_ && !current_access_unit_.empty()) ++stats_.access_units_dropped;
            current_access_unit_.clear();
            current_timestamp_ = packet.timestamp;
            has_current_timestamp_ = true;
            current_key_frame_ = false;
        }

        const std::uint8_t nal_type = packet.payload[0] & nal_type_mask;
        if (nal_type >= 1 && nal_type <= 23)
        {
            current_access_unit_.insert(current_access_unit_.end(), {0, 0, 0, 1});
            current_access_unit_.insert(current_access_unit_.end(), packet.payload.begin(), packet.payload.end());
            current_key_frame_ = current_key_frame_ || nal_type == idr_type;
        }
        else if (nal_type == fu_a_type && packet.payload.size() >= 3u)
        {
            const std::uint8_t fu_header = packet.payload[1];
            if ((fu_header & start_bit) != 0)
            {
                current_access_unit_.insert(current_access_unit_.end(), {0, 0, 0, 1});
                const std::uint8_t reconstructed = static_cast<std::uint8_t>(
                    (packet.payload[0] & 0xE0u) | (fu_header & nal_type_mask));
                current_access_unit_.push_back(reconstructed);
                current_key_frame_ = current_key_frame_ || (fu_header & nal_type_mask) == idr_type;
            }
            current_access_unit_.insert(
                current_access_unit_.end(), packet.payload.begin() + 2, packet.payload.end());
        }
        else
        {
            ++stats_.access_units_dropped;
            current_access_unit_.clear();
            has_current_timestamp_ = false;
            return;
        }

        if (packet.marker)
        {
            completed.push_back({std::move(current_access_unit_), current_timestamp_, current_key_frame_});
            current_access_unit_.clear();
            has_current_timestamp_ = false;
            ++stats_.access_units_completed;
        }
    }
    catch (...)
    {
        ++stats_.access_units_dropped;
        current_access_unit_.clear();
        has_current_timestamp_ = false;
    }
}

void H264RtpReceiver::update_jitter(
    const RtpPacket& packet,
    const std::chrono::steady_clock::time_point arrival_time) noexcept
{
    const double arrival_seconds = std::chrono::duration<double>(arrival_time.time_since_epoch()).count();
    const double transit = arrival_seconds * config_.clock_rate - packet.timestamp;
    if (has_transit_)
    {
        const double difference = std::abs(transit - previous_transit_);
        jitter_timestamp_units_ += (difference - jitter_timestamp_units_) / 16.0;
        stats_.jitter_ms = jitter_timestamp_units_ * 1000.0 / config_.clock_rate;
    }
    previous_transit_ = transit;
    has_transit_ = true;
}

} // namespace ezdesk::transport
