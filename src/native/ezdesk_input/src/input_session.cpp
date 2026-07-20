#include "ezdesk/input/input_session.hpp"
#include "ezdesk/input/input_codec.hpp"

#include <utility>

namespace ezdesk::input
{
namespace
{

constexpr std::uint16_t vk_control = 0x11;
constexpr std::uint16_t vk_menu = 0x12;
constexpr std::uint16_t vk_delete = 0x2E;
constexpr std::uint16_t vk_left_control = 0xA2;
constexpr std::uint16_t vk_right_control = 0xA3;
constexpr std::uint16_t vk_left_menu = 0xA4;
constexpr std::uint16_t vk_right_menu = 0xA5;

} // namespace

InputSession::InputSession(SessionId session_id, std::unique_ptr<IInputSink> sink,
                           InputAuditCallback audit_callback) noexcept
    : session_id_(session_id), sink_(std::move(sink)), audit_callback_(std::move(audit_callback))
{
}

InputSession::~InputSession() { close(); }

InputStatus InputSession::grant_view_only() noexcept
{
    if (state_ != InputPermissionState::awaiting_consent) return InputStatus::invalid_state;
    state_ = InputPermissionState::view_only;
    audit(InputAuditAction::consent_view_only, InputStatus::ok);
    return InputStatus::ok;
}

InputStatus InputSession::grant_control() noexcept
{
    if (state_ != InputPermissionState::awaiting_consent || !sink_) return InputStatus::invalid_state;
    state_ = InputPermissionState::controlling;
    audit(InputAuditAction::consent_control, InputStatus::ok);
    return InputStatus::ok;
}

InputStatus InputSession::dispatch(const InputEvent& event, const std::uint64_t now_unix_ms) noexcept
{
    ++stats_.events_received;
    auto reject = [&](const InputStatus status) {
        ++stats_.events_rejected;
        if (status == InputStatus::replay_detected) ++stats_.replayed_events;
        if (status == InputStatus::expired) ++stats_.expired_events;
        audit(InputAuditAction::event_rejected, status, event.sequence);
        return status;
    };

    const auto validation = validate_input_event(event);
    if (!succeeded(validation)) return reject(validation);
    if (event.session_id != session_id_) return reject(InputStatus::wrong_session);
    if (state_ != InputPermissionState::controlling) return reject(InputStatus::access_denied);
    if (event.expires_at_unix_ms < now_unix_ms || event.expires_at_unix_ms - now_unix_ms > 5'000u)
        return reject(InputStatus::expired); // 远端不能通过设置遥远过期时间扩大重放窗口。
    if (event.sequence <= last_sequence_) return reject(InputStatus::replay_detected);
    if (would_request_secure_attention(event)) return reject(InputStatus::access_denied);

    // 序列号在注入前消费：即使平台注入暂时失败，相同网络消息也不能被重放。
    last_sequence_ = event.sequence;
    const auto status = sink_->inject(event);
    if (!succeeded(status)) return reject(status);

    if (event.type == InputEventType::key) pressed_keys_[event.virtual_key] = event.pressed;
    if (event.type == InputEventType::mouse_button)
        pressed_mouse_buttons_[static_cast<std::size_t>(event.data)] = event.pressed;
    ++stats_.events_injected;
    audit(InputAuditAction::event_accepted, InputStatus::ok, event.sequence);
    return InputStatus::ok;
}

InputStatus InputSession::revoke() noexcept
{
    if (state_ == InputPermissionState::closed) return InputStatus::invalid_state;
    release_held_inputs();
    state_ = InputPermissionState::revoked;
    audit(InputAuditAction::revoked, InputStatus::ok);
    return InputStatus::ok;
}

void InputSession::close() noexcept
{
    if (state_ == InputPermissionState::closed) return;
    release_held_inputs();
    state_ = InputPermissionState::closed;
    audit(InputAuditAction::closed, InputStatus::ok);
}

InputPermissionState InputSession::state() const noexcept { return state_; }
const InputSessionStats& InputSession::stats() const noexcept { return stats_; }

void InputSession::audit(const InputAuditAction action, const InputStatus status,
                         const std::uint64_t sequence) noexcept
{
    if (!audit_callback_) return;
    try { audit_callback_({action, status, sequence}); }
    catch (...) { /* 审计消费者故障不能破坏输入状态机或跨越原生边界。 */ }
}

bool InputSession::would_request_secure_attention(const InputEvent& event) const noexcept
{
    if (event.type != InputEventType::key || !event.pressed || event.virtual_key != vk_delete) return false;
    const bool control_pressed = pressed_keys_[vk_control] || pressed_keys_[vk_left_control] ||
        pressed_keys_[vk_right_control];
    const bool alt_pressed = pressed_keys_[vk_menu] || pressed_keys_[vk_left_menu] ||
        pressed_keys_[vk_right_menu];
    return control_pressed && alt_pressed;
}

void InputSession::release_held_inputs() noexcept
{
    if (!sink_) return;
    // 撤销控制时主动释放按键/鼠标，避免远端断线后本机残留“按住”状态。
    for (std::size_t key = 1; key < pressed_keys_.size(); ++key)
    {
        if (!pressed_keys_[key]) continue;
        InputEvent release{.session_id = session_id_, .sequence = last_sequence_ + 1,
                           .expires_at_unix_ms = 1, .type = InputEventType::key,
                           .pressed = false, .virtual_key = static_cast<std::uint16_t>(key)};
        static_cast<void>(sink_->inject(release));
        pressed_keys_[key] = false;
    }
    for (std::size_t button = 1; button < pressed_mouse_buttons_.size(); ++button)
    {
        if (!pressed_mouse_buttons_[button]) continue;
        InputEvent release{.session_id = session_id_, .sequence = last_sequence_ + 1,
                           .expires_at_unix_ms = 1, .type = InputEventType::mouse_button,
                           .pressed = false, .data = static_cast<std::int32_t>(button)};
        static_cast<void>(sink_->inject(release));
        pressed_mouse_buttons_[button] = false;
    }
}

} // namespace ezdesk::input
