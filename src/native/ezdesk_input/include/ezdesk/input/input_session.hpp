#pragma once

#include "ezdesk/input/input_event.hpp"
#include "ezdesk/input/input_status.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>

namespace ezdesk::input
{

enum class InputPermissionState : std::uint8_t
{
    awaiting_consent,
    view_only,
    controlling,
    revoked,
    closed
};

enum class InputAuditAction : std::uint8_t
{
    consent_view_only,
    consent_control,
    event_accepted,
    event_rejected,
    revoked,
    closed
};

struct InputAuditEvent final
{
    InputAuditAction action{};
    InputStatus status{InputStatus::ok};
    std::uint64_t sequence{};
};

struct InputSessionStats final
{
    std::uint64_t events_received{};
    std::uint64_t events_injected{};
    std::uint64_t events_rejected{};
    std::uint64_t replayed_events{};
    std::uint64_t expired_events{};
};

class IInputSink
{
public:
    virtual ~IInputSink() = default;
    [[nodiscard]] virtual InputStatus inject(const InputEvent& event) noexcept = 0;
};

using InputAuditCallback = std::function<void(const InputAuditEvent&)>;

class InputSession final
{
public:
    InputSession(SessionId session_id, std::unique_ptr<IInputSink> sink,
                 InputAuditCallback audit_callback = {}) noexcept;
    ~InputSession();

    InputSession(const InputSession&) = delete;
    InputSession& operator=(const InputSession&) = delete;

    [[nodiscard]] InputStatus grant_view_only() noexcept;
    [[nodiscard]] InputStatus grant_control() noexcept;
    [[nodiscard]] InputStatus dispatch(const InputEvent& event, std::uint64_t now_unix_ms) noexcept;
    [[nodiscard]] InputStatus revoke() noexcept;
    void close() noexcept;

    [[nodiscard]] InputPermissionState state() const noexcept;
    [[nodiscard]] const InputSessionStats& stats() const noexcept;

private:
    void audit(InputAuditAction action, InputStatus status, std::uint64_t sequence = 0) noexcept;
    void release_held_inputs() noexcept;
    [[nodiscard]] bool would_request_secure_attention(const InputEvent& event) const noexcept;

    SessionId session_id_{};
    std::unique_ptr<IInputSink> sink_;
    InputAuditCallback audit_callback_;
    InputPermissionState state_{InputPermissionState::awaiting_consent};
    InputSessionStats stats_;
    std::uint64_t last_sequence_{};
    std::array<bool, 256> pressed_keys_{};
    std::array<bool, 4> pressed_mouse_buttons_{};
};

} // namespace ezdesk::input
