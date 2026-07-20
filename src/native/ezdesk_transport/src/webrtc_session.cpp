#include "ezdesk/transport/webrtc_session.hpp"

#include <rtc/rtc.hpp>

#include <atomic>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <utility>

namespace ezdesk::transport
{
namespace
{

WebRtcState convert_state(const rtc::PeerConnection::State state) noexcept
{
    switch (state)
    {
    case rtc::PeerConnection::State::New: return WebRtcState::new_session;
    case rtc::PeerConnection::State::Connecting: return WebRtcState::connecting;
    case rtc::PeerConnection::State::Connected: return WebRtcState::connected;
    case rtc::PeerConnection::State::Disconnected: return WebRtcState::disconnected;
    case rtc::PeerConnection::State::Failed: return WebRtcState::failed;
    case rtc::PeerConnection::State::Closed: return WebRtcState::closed;
    }
    return WebRtcState::failed;
}

std::string candidate_type_name(const rtc::Candidate::Type type)
{
    switch (type)
    {
    case rtc::Candidate::Type::Host: return "host";
    case rtc::Candidate::Type::ServerReflexive: return "srflx";
    case rtc::Candidate::Type::PeerReflexive: return "prflx";
    case rtc::Candidate::Type::Relayed: return "relay";
    case rtc::Candidate::Type::Unknown: return "unknown";
    }
    return "unknown";
}

struct SharedState final
{
    explicit SharedState(WebRtcCallbacks value) : callbacks(std::move(value)) {}

    std::mutex mutex;
    WebRtcCallbacks callbacks;
    std::vector<std::shared_ptr<rtc::Track>> receive_tracks;
    std::shared_ptr<rtc::DataChannel> data_channel;
    std::string data_channel_label;
    std::string data_channel_protocol;
    std::size_t maximum_data_message_size{};
    std::atomic<WebRtcState> state{WebRtcState::new_session};
    std::atomic<std::uint64_t> rtp_packets_sent{};
    std::atomic<std::uint64_t> rtp_packets_received{};
    std::atomic<std::uint64_t> bytes_sent{};
    std::atomic<std::uint64_t> bytes_received{};
    std::atomic<std::uint32_t> receiving_tracks{};
    std::atomic<std::uint64_t> data_messages_sent{};
    std::atomic<std::uint64_t> data_messages_received{};
};

void report_error(const std::shared_ptr<SharedState>& state, std::string message) noexcept
{
    std::function<void(std::string)> callback;
    {
        std::scoped_lock lock(state->mutex);
        callback = state->callbacks.on_error;
    }
    try { if (callback) callback(std::move(message)); }
    catch (...) {}
}

void configure_receive_track(
    const std::shared_ptr<SharedState>& state,
    const std::shared_ptr<rtc::Track>& track)
{
    auto receiving_session = std::make_shared<rtc::RtcpReceivingSession>();
    track->setMediaHandler(receiving_session);
    track->onMessage(
        [state](rtc::binary message) {
            try
            {
                std::vector<std::uint8_t> bytes(message.size());
                if (!message.empty()) std::memcpy(bytes.data(), message.data(), message.size());
                RtpPacket packet;
                if (parse_rtp(bytes, packet) == TransportStatus::ok)
                {
                    ++state->rtp_packets_received;
                    state->bytes_received += bytes.size();
                    std::function<void(RtpPacket)> callback;
                    {
                        std::scoped_lock lock(state->mutex);
                        callback = state->callbacks.on_rtp;
                    }
                    if (callback) callback(std::move(packet));
                }
                else
                {
                    std::function<void(std::vector<std::uint8_t>)> callback;
                    {
                        std::scoped_lock lock(state->mutex);
                        callback = state->callbacks.on_rtcp;
                    }
                    if (callback) callback(std::move(bytes));
                }
            }
            catch (const std::exception& error)
            {
                report_error(state, error.what());
            }
        },
        nullptr);
    std::scoped_lock lock(state->mutex);
    // PeerConnection 不保证替应用层持有每条远端 Track；多媒体会话必须分别保留音频和视频。
    state->receive_tracks.push_back(track);
    ++state->receiving_tracks;
}

void configure_data_channel(
    const std::shared_ptr<SharedState>& state,
    const std::shared_ptr<rtc::DataChannel>& channel)
{
    if (channel->label() != state->data_channel_label || channel->protocol() != state->data_channel_protocol)
    {
        channel->close();
        report_error(state, "Rejected an unexpected WebRTC DataChannel label or protocol.");
        return;
    }
    bool duplicate = false;
    {
        std::scoped_lock lock(state->mutex);
        // 一个远程会话只有一条可靠协作通道，拒绝对端额外创建通道扩大解析面。
        if (state->data_channel && state->data_channel != channel)
            duplicate = true;
        else state->data_channel = channel;
    }
    if (duplicate)
    {
        channel->close();
        report_error(state, "Rejected an additional WebRTC DataChannel.");
        return;
    }
    channel->onOpen([state]() {
        std::function<void()> callback;
        {
            std::scoped_lock lock(state->mutex);
            callback = state->callbacks.on_data_channel_open;
        }
        try { if (callback) callback(); }
        catch (const std::exception& error) { report_error(state, error.what()); }
        catch (...) { report_error(state, "DataChannel open callback failed."); }
    });
    channel->onMessage(
        [state, weak_channel = std::weak_ptr<rtc::DataChannel>(channel)](rtc::binary message) {
            if (message.size() > state->maximum_data_message_size)
            {
                if (const auto active = weak_channel.lock()) active->close();
                report_error(state, "Closed WebRTC DataChannel after an oversized binary message.");
                return;
            }
            std::vector<std::uint8_t> bytes(message.size());
            if (!message.empty()) std::memcpy(bytes.data(), message.data(), message.size());
            ++state->data_messages_received;
            std::function<void(std::vector<std::uint8_t>)> callback;
            {
                std::scoped_lock lock(state->mutex);
                callback = state->callbacks.on_data_message;
            }
            try { if (callback) callback(std::move(bytes)); }
            catch (const std::exception& error) { report_error(state, error.what()); }
            catch (...) { report_error(state, "DataChannel binary callback failed."); }
        },
        [state, weak_channel = std::weak_ptr<rtc::DataChannel>(channel)](std::string) {
            if (const auto active = weak_channel.lock()) active->close();
            report_error(state, "Closed WebRTC DataChannel after a text message; EzDesk requires binary framing.");
        });
}

} // namespace

struct WebRtcVideoSession::Impl final
{
    WebRtcVideoConfig config;
    std::shared_ptr<SharedState> state;
    std::shared_ptr<rtc::PeerConnection> peer;
    std::shared_ptr<rtc::Track> send_track;
    std::shared_ptr<rtc::Track> send_audio_track;
};

WebRtcVideoSession::WebRtcVideoSession(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {}
WebRtcVideoSession::~WebRtcVideoSession() { close(); }
WebRtcVideoSession::WebRtcVideoSession(WebRtcVideoSession&& other) noexcept = default;
WebRtcVideoSession& WebRtcVideoSession::operator=(WebRtcVideoSession&& other) noexcept
{
    if (this != &other)
    {
        close();
        impl_ = std::move(other.impl_);
    }
    return *this;
}

TransportStatus WebRtcVideoSession::create(
    const WebRtcVideoConfig& config,
    WebRtcCallbacks callbacks,
    std::unique_ptr<WebRtcVideoSession>& session) noexcept
{
    session.reset();
    if (config.payload_type > 127 || config.ssrc == 0 || config.mid.empty() || config.cname.empty() ||
        config.audio_payload_type > 127 || config.audio_ssrc == 0 || config.audio_mid.empty() ||
        config.audio_cname.empty() || (config.send_video && config.send_audio &&
            (config.payload_type == config.audio_payload_type || config.ssrc == config.audio_ssrc ||
             config.mid == config.audio_mid)) ||
        config.port_range_begin == 0 || config.port_range_begin > config.port_range_end || config.mtu < 576 ||
        config.ice_servers.size() > 8 || config.data_channel_label.empty() ||
        config.data_channel_label.size() > 64 || config.data_channel_protocol.empty() ||
        config.data_channel_protocol.size() > 64 || config.maximum_data_message_size == 0 ||
        config.maximum_data_message_size > 1024 * 1024)
        return TransportStatus::invalid_argument;
    bool has_turn_server = false;
    for (const auto& server : config.ice_servers)
    {
        if (server.url.empty() || server.url.size() > 2048 || server.username.size() > 1024 ||
            server.credential.size() > 1024)
            return TransportStatus::invalid_argument;
        if (server.url.starts_with("turn:") || server.url.starts_with("turns:")) has_turn_server = true;
    }
    if (config.relay_only && !has_turn_server) return TransportStatus::invalid_argument;
    try
    {
        auto impl = std::make_unique<Impl>();
        impl->config = config;
        impl->state = std::make_shared<SharedState>(std::move(callbacks));
        impl->state->data_channel_label = config.data_channel_label;
        impl->state->data_channel_protocol = config.data_channel_protocol;
        impl->state->maximum_data_message_size = config.maximum_data_message_size;
        rtc::Configuration rtc_config;
        rtc_config.disableAutoNegotiation = true;
        rtc_config.portRangeBegin = config.port_range_begin;
        rtc_config.portRangeEnd = config.port_range_end;
        rtc_config.mtu = config.mtu;
        rtc_config.maxMessageSize = config.maximum_data_message_size;
        if (!config.bind_address.empty()) rtc_config.bindAddress = config.bind_address;
        rtc_config.iceTransportPolicy = config.relay_only ? rtc::TransportPolicy::Relay : rtc::TransportPolicy::All;
        for (const auto& entry : config.ice_servers)
        {
            rtc::IceServer server(entry.url);
            if (server.type == rtc::IceServer::Type::Turn)
            {
                // TURN 密码只在建链阶段交给 ICE 栈，不写日志，也不保存到会话统计中。
                server.username = entry.username;
                server.password = entry.credential;
            }
            else if (!entry.username.empty() || !entry.credential.empty())
            {
                return TransportStatus::invalid_argument;
            }
            rtc_config.iceServers.push_back(std::move(server));
        }
        impl->peer = std::make_shared<rtc::PeerConnection>(std::move(rtc_config));

        const auto state = impl->state;
        impl->peer->onLocalDescription([state](rtc::Description description) {
            std::function<void(WebRtcDescription)> callback;
            {
                std::scoped_lock lock(state->mutex);
                callback = state->callbacks.on_local_description;
            }
            try { if (callback) callback({description.typeString(), std::string(description)}); }
            catch (const std::exception& error) { report_error(state, error.what()); }
            catch (...) { report_error(state, "Local-description callback failed."); }
        });
        impl->peer->onLocalCandidate([state](rtc::Candidate candidate) {
            std::function<void(WebRtcCandidate)> callback;
            {
                std::scoped_lock lock(state->mutex);
                callback = state->callbacks.on_local_candidate;
            }
            try { if (callback) callback({candidate.candidate(), candidate.mid()}); }
            catch (const std::exception& error) { report_error(state, error.what()); }
            catch (...) { report_error(state, "Local-candidate callback failed."); }
        });
        impl->peer->onStateChange([state](const rtc::PeerConnection::State rtc_state) {
            const auto converted = convert_state(rtc_state);
            state->state = converted;
            std::function<void(WebRtcState)> callback;
            {
                std::scoped_lock lock(state->mutex);
                callback = state->callbacks.on_state_change;
            }
            try { if (callback) callback(converted); }
            catch (const std::exception& error) { report_error(state, error.what()); }
            catch (...) { report_error(state, "Peer-state callback failed."); }
        });
        impl->peer->onTrack([state](std::shared_ptr<rtc::Track> track) {
            configure_receive_track(state, track);
        });
        impl->peer->onDataChannel([state](std::shared_ptr<rtc::DataChannel> channel) {
            configure_data_channel(state, channel);
        });

        if (config.send_video || config.receive_video)
        {
            const auto direction = config.send_video && config.receive_video ?
                rtc::Description::Direction::SendRecv :
                (config.send_video ? rtc::Description::Direction::SendOnly : rtc::Description::Direction::RecvOnly);
            rtc::Description::Video video(config.mid, direction);
            video.addH264Codec(config.payload_type);
            if (config.send_video) video.addSSRC(config.ssrc, config.cname, "ezdesk-video-stream", config.cname);
            auto track = impl->peer->addTrack(video);
            if (config.send_video) impl->send_track = track;
            if (config.receive_video) configure_receive_track(impl->state, track);
        }
        if (config.send_audio || config.receive_audio)
        {
            const auto direction = config.send_audio && config.receive_audio ?
                rtc::Description::Direction::SendRecv :
                (config.send_audio ? rtc::Description::Direction::SendOnly : rtc::Description::Direction::RecvOnly);
            rtc::Description::Audio audio(config.audio_mid, direction);
            audio.addOpusCodec(config.audio_payload_type);
            if (config.send_audio)
                audio.addSSRC(config.audio_ssrc, config.audio_cname, "ezdesk-audio-stream", config.audio_cname);
            auto track = impl->peer->addTrack(audio);
            if (config.send_audio) impl->send_audio_track = track;
            if (config.receive_audio) configure_receive_track(impl->state, track);
        }
        if (config.create_data_channel)
        {
            rtc::DataChannelInit init;
            init.protocol = config.data_channel_protocol;
            configure_data_channel(impl->state, impl->peer->createDataChannel(config.data_channel_label, init));
        }
        session.reset(new WebRtcVideoSession(std::move(impl)));
        return TransportStatus::ok;
    }
    catch (const std::invalid_argument&)
    {
        return TransportStatus::invalid_argument;
    }
    catch (const std::exception& error)
    {
        if (callbacks.on_error) callbacks.on_error(error.what());
        return TransportStatus::internal_error;
    }
    catch (...)
    {
        return TransportStatus::internal_error;
    }
}

TransportStatus WebRtcVideoSession::start_offer() noexcept
{
    if (!impl_ || !impl_->peer || (!impl_->config.send_video && !impl_->config.send_audio &&
        !impl_->config.create_data_channel))
        return TransportStatus::invalid_state;
    try { impl_->peer->setLocalDescription(rtc::Description::Type::Offer); return TransportStatus::ok; }
    catch (const std::exception& error) { report_error(impl_->state, error.what()); return TransportStatus::internal_error; }
}

TransportStatus WebRtcVideoSession::start_answer() noexcept
{
    if (!impl_ || !impl_->peer) return TransportStatus::invalid_state;
    try { impl_->peer->setLocalDescription(rtc::Description::Type::Answer); return TransportStatus::ok; }
    catch (const std::exception& error) { report_error(impl_->state, error.what()); return TransportStatus::internal_error; }
}

TransportStatus WebRtcVideoSession::set_remote_description(const WebRtcDescription& description) noexcept
{
    if (!impl_ || !impl_->peer || description.sdp.empty() || description.type.empty())
        return TransportStatus::invalid_argument;
    try
    {
        impl_->peer->setRemoteDescription(rtc::Description(description.sdp, description.type));
        return TransportStatus::ok;
    }
    catch (const std::exception& error) { report_error(impl_->state, error.what()); return TransportStatus::malformed_packet; }
}

TransportStatus WebRtcVideoSession::add_remote_candidate(const WebRtcCandidate& candidate) noexcept
{
    if (!impl_ || !impl_->peer || candidate.candidate.empty()) return TransportStatus::invalid_argument;
    try
    {
        impl_->peer->addRemoteCandidate(rtc::Candidate(candidate.candidate, candidate.mid));
        return TransportStatus::ok;
    }
    catch (const std::exception& error) { report_error(impl_->state, error.what()); return TransportStatus::malformed_packet; }
}

TransportStatus WebRtcVideoSession::send_rtp(const RtpPacket& packet) noexcept
{
    if (!impl_ || !impl_->send_track || packet.ssrc != impl_->config.ssrc ||
        packet.payload_type != impl_->config.payload_type)
        return TransportStatus::invalid_argument;
    if (!impl_->send_track->isOpen()) return TransportStatus::would_block;
    std::vector<std::uint8_t> wire;
    const auto status = serialize_rtp(packet, wire);
    if (status != TransportStatus::ok) return status;
    try
    {
        if (!impl_->send_track->send(reinterpret_cast<const std::byte*>(wire.data()), wire.size()))
            return TransportStatus::would_block;
        ++impl_->state->rtp_packets_sent;
        impl_->state->bytes_sent += wire.size();
        return TransportStatus::ok;
    }
    catch (const std::exception& error) { report_error(impl_->state, error.what()); return TransportStatus::socket_failure; }
}

TransportStatus WebRtcVideoSession::send_audio_rtp(const RtpPacket& packet) noexcept
{
    if (!impl_ || !impl_->send_audio_track || packet.ssrc != impl_->config.audio_ssrc ||
        packet.payload_type != impl_->config.audio_payload_type)
        return TransportStatus::invalid_argument;
    if (!impl_->send_audio_track->isOpen()) return TransportStatus::would_block;
    std::vector<std::uint8_t> wire;
    const auto status = serialize_rtp(packet, wire);
    if (status != TransportStatus::ok) return status;
    try
    {
        if (!impl_->send_audio_track->send(reinterpret_cast<const std::byte*>(wire.data()), wire.size()))
            return TransportStatus::would_block;
        ++impl_->state->rtp_packets_sent;
        impl_->state->bytes_sent += wire.size();
        return TransportStatus::ok;
    }
    catch (const std::exception& error)
    {
        report_error(impl_->state, error.what());
        return TransportStatus::socket_failure;
    }
}

TransportStatus WebRtcVideoSession::send_data(const std::span<const std::uint8_t> message) noexcept
{
    if (!impl_ || message.empty() || message.size() > impl_->config.maximum_data_message_size)
        return TransportStatus::invalid_argument;
    std::shared_ptr<rtc::DataChannel> channel;
    {
        std::scoped_lock lock(impl_->state->mutex);
        channel = impl_->state->data_channel;
    }
    if (!channel || !channel->isOpen()) return TransportStatus::would_block;
    try
    {
        if (!channel->send(reinterpret_cast<const std::byte*>(message.data()), message.size()))
            return TransportStatus::would_block;
        ++impl_->state->data_messages_sent;
        return TransportStatus::ok;
    }
    catch (const std::exception& error)
    {
        report_error(impl_->state, error.what());
        return TransportStatus::socket_failure;
    }
}

bool WebRtcVideoSession::connected() const noexcept
{
    return impl_ && impl_->state->state.load() == WebRtcState::connected;
}

WebRtcSessionStats WebRtcVideoSession::stats() const noexcept
{
    WebRtcSessionStats result;
    if (!impl_ || !impl_->peer) return result;
    result.state = impl_->state->state.load();
    result.rtp_packets_sent = impl_->state->rtp_packets_sent.load();
    result.rtp_packets_received = impl_->state->rtp_packets_received.load();
    result.bytes_sent = impl_->state->bytes_sent.load();
    result.bytes_received = impl_->state->bytes_received.load();
    result.receiving_tracks = impl_->state->receiving_tracks.load();
    result.data_messages_sent = impl_->state->data_messages_sent.load();
    result.data_messages_received = impl_->state->data_messages_received.load();
    try
    {
        if (const auto address = impl_->peer->localAddress()) result.local_address = *address;
        if (const auto address = impl_->peer->remoteAddress()) result.remote_address = *address;
        rtc::Candidate local;
        rtc::Candidate remote;
        if (impl_->peer->getSelectedCandidatePair(&local, &remote))
        {
            result.local_candidate_type = candidate_type_name(local.type());
            result.remote_candidate_type = candidate_type_name(remote.type());
        }
        const auto fingerprint = impl_->peer->remoteFingerprint();
        if (fingerprint.isValid()) result.remote_fingerprint = fingerprint.value;
    }
    catch (...) {}
    return result;
}

void WebRtcVideoSession::close() noexcept
{
    if (!impl_) return;
    try
    {
        if (impl_->send_track) { impl_->send_track->resetCallbacks(); impl_->send_track->close(); }
        if (impl_->send_audio_track)
        {
            impl_->send_audio_track->resetCallbacks();
            impl_->send_audio_track->close();
        }
        std::vector<std::shared_ptr<rtc::Track>> receive_tracks;
        {
            std::scoped_lock lock(impl_->state->mutex);
            receive_tracks = std::move(impl_->state->receive_tracks);
        }
        // close 可能同步触发库回调，不能在持有应用回调互斥量时调用。
        for (const auto& receive_track : receive_tracks)
            if (receive_track) { receive_track->resetCallbacks(); receive_track->close(); }
        std::shared_ptr<rtc::DataChannel> data_channel;
        {
            std::scoped_lock lock(impl_->state->mutex);
            data_channel = std::move(impl_->state->data_channel);
        }
        if (data_channel) { data_channel->resetCallbacks(); data_channel->close(); }
        if (impl_->peer) { impl_->peer->resetCallbacks(); impl_->peer->close(); }
        impl_->state->state = WebRtcState::closed;
    }
    catch (...) {}
}

} // namespace ezdesk::transport
