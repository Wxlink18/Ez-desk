#include "ezdesk/transport/udp_channel.hpp"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <WinSock2.h>
#include <WS2tcpip.h>

#include <array>
#include <limits>
#include <string>
#include <utility>

namespace ezdesk::transport
{

struct UdpChannel::Impl final
{
    SOCKET socket{INVALID_SOCKET};
    std::uint16_t port{};
    bool winsock_started{};

    ~Impl()
    {
        if (socket != INVALID_SOCKET) closesocket(socket);
        if (winsock_started) WSACleanup();
    }
};

UdpChannel::UdpChannel(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
UdpChannel::~UdpChannel() = default;
UdpChannel::UdpChannel(UdpChannel&& other) noexcept = default;
UdpChannel& UdpChannel::operator=(UdpChannel&& other) noexcept = default;

TransportStatus UdpChannel::bind(
    const std::string_view local_address,
    const std::uint16_t local_port,
    std::unique_ptr<UdpChannel>& channel) noexcept
{
    try
    {
        auto impl = std::make_unique<Impl>();
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0) return TransportStatus::socket_failure;
        impl->winsock_started = true;
        impl->socket = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (impl->socket == INVALID_SOCKET) return TransportStatus::socket_failure;

        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(local_port);
        const std::string address_text(local_address);
        if (inet_pton(AF_INET, address_text.c_str(), &address.sin_addr) != 1)
            return TransportStatus::invalid_argument;
        if (::bind(impl->socket, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == SOCKET_ERROR)
            return TransportStatus::socket_failure;

        int address_size = sizeof(address);
        if (getsockname(impl->socket, reinterpret_cast<sockaddr*>(&address), &address_size) == SOCKET_ERROR)
            return TransportStatus::socket_failure;
        impl->port = ntohs(address.sin_port);
        channel.reset(new UdpChannel(std::move(impl)));
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus UdpChannel::send_to(
    const std::string_view remote_address,
    const std::uint16_t remote_port,
    const std::span<const std::uint8_t> bytes) noexcept
{
    if (!impl_ || bytes.empty() || bytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        return TransportStatus::invalid_argument;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(remote_port);
    const std::string address_text(remote_address);
    if (inet_pton(AF_INET, address_text.c_str(), &address.sin_addr) != 1)
        return TransportStatus::invalid_argument;
    const int sent = sendto(
        impl_->socket,
        reinterpret_cast<const char*>(bytes.data()),
        static_cast<int>(bytes.size()),
        0,
        reinterpret_cast<const sockaddr*>(&address),
        sizeof(address));
    return sent == static_cast<int>(bytes.size()) ? TransportStatus::ok : TransportStatus::socket_failure;
}

TransportStatus UdpChannel::receive(
    std::vector<std::uint8_t>& bytes,
    const std::chrono::milliseconds timeout) noexcept
{
    if (!impl_ || timeout.count() < 0) return TransportStatus::invalid_argument;
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(impl_->socket, &read_set);
    timeval value{};
    value.tv_sec = static_cast<long>(timeout.count() / 1000);
    value.tv_usec = static_cast<long>((timeout.count() % 1000) * 1000);
    const int selected = select(0, &read_set, nullptr, nullptr, &value);
    if (selected == 0) return TransportStatus::timeout;
    if (selected == SOCKET_ERROR) return TransportStatus::socket_failure;

    try
    {
        std::array<std::uint8_t, 65'536> buffer{};
        const int received = recvfrom(
            impl_->socket, reinterpret_cast<char*>(buffer.data()), static_cast<int>(buffer.size()), 0, nullptr, nullptr);
        if (received == SOCKET_ERROR) return TransportStatus::socket_failure;
        bytes.assign(buffer.begin(), buffer.begin() + received);
        return TransportStatus::ok;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

std::uint16_t UdpChannel::local_port() const noexcept
{
    return impl_ ? impl_->port : 0;
}

} // namespace ezdesk::transport
