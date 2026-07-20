#pragma once

#include "ezdesk/transport/transport_status.hpp"

#include <chrono>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace ezdesk::transport
{

class UdpChannel final
{
public:
    ~UdpChannel();
    UdpChannel(UdpChannel&& other) noexcept;
    UdpChannel& operator=(UdpChannel&& other) noexcept;
    UdpChannel(const UdpChannel&) = delete;
    UdpChannel& operator=(const UdpChannel&) = delete;

    [[nodiscard]] static TransportStatus bind(
        std::string_view local_address,
        std::uint16_t local_port,
        std::unique_ptr<UdpChannel>& channel) noexcept;

    [[nodiscard]] TransportStatus send_to(
        std::string_view remote_address,
        std::uint16_t remote_port,
        std::span<const std::uint8_t> bytes) noexcept;
    [[nodiscard]] TransportStatus receive(
        std::vector<std::uint8_t>& bytes,
        std::chrono::milliseconds timeout) noexcept;

    [[nodiscard]] std::uint16_t local_port() const noexcept;

private:
    struct Impl;
    explicit UdpChannel(std::unique_ptr<Impl> impl) noexcept;
    std::unique_ptr<Impl> impl_;
};

} // namespace ezdesk::transport

