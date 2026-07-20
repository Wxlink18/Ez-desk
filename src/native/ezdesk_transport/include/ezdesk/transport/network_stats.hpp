#pragma once

#include <cstdint>

namespace ezdesk::transport
{

struct NetworkStats final
{
    std::uint64_t packets_received{};
    std::uint64_t bytes_received{};
    std::uint64_t packets_lost{};
    std::uint64_t packets_recovered{};
    std::uint64_t duplicate_packets{};
    std::uint64_t out_of_order_packets{};
    std::uint64_t access_units_completed{};
    std::uint64_t access_units_dropped{};
    double jitter_ms{};
};

} // namespace ezdesk::transport

