#include "ezdesk/input/input_codec.hpp"
#include "ezdesk/input/input_session.hpp"

#include <cstdint>
#include <iostream>
#include <memory>
#include <utility>
#include <vector>

namespace
{

bool require(const bool condition, const char* message)
{
    if (!condition) std::cerr << "FAILED: " << message << '\n';
    return condition;
}

class RecordingSink final : public ezdesk::input::IInputSink
{
public:
    explicit RecordingSink(std::vector<ezdesk::input::InputEvent>& events) : events_(events) {}
    ezdesk::input::InputStatus inject(const ezdesk::input::InputEvent& event) noexcept override
    {
        try { events_.push_back(event); return ezdesk::input::InputStatus::ok; }
        catch (...) { return ezdesk::input::InputStatus::internal_error; }
    }
private:
    std::vector<ezdesk::input::InputEvent>& events_;
};

} // namespace

int main()
{
    using namespace ezdesk::input;
    const SessionId session_id{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    constexpr std::uint64_t now = 1'800'000'000'000;
    InputEvent move{.session_id = session_id, .sequence = 1, .expires_at_unix_ms = now + 1'000,
                    .type = InputEventType::mouse_move, .x = 32'768, .y = 65'535};
    std::vector<std::uint8_t> wire;
    InputEvent parsed;
    if (!require(serialize_input_event(move, wire) == InputStatus::ok && wire.size() == input_event_wire_size,
                 "input serialize failed") ||
        !require(parse_input_event(wire, parsed) == InputStatus::ok, "input parse failed") ||
        !require(parsed.session_id == move.session_id && parsed.sequence == move.sequence &&
                     parsed.x == move.x && parsed.y == move.y,
                 "input protocol roundtrip mismatch")) return 1;
    wire[4] = 2;
    if (!require(parse_input_event(wire, parsed) == InputStatus::unsupported_version,
                 "protocol version was not rejected")) return 1;

    std::vector<InputEvent> injected;
    std::vector<InputAuditEvent> audit;
    InputSession session(session_id, std::make_unique<RecordingSink>(injected),
                         [&](const InputAuditEvent& event) { audit.push_back(event); });
    if (!require(session.dispatch(move, now) == InputStatus::access_denied,
                 "input before consent was accepted") ||
        !require(session.grant_control() == InputStatus::ok, "control consent failed")) return 1;

    auto wrong_session = move;
    wrong_session.session_id[0] = 99;
    if (!require(session.dispatch(wrong_session, now) == InputStatus::wrong_session,
                 "wrong session was accepted")) return 1;
    auto expired = move;
    expired.sequence = 2;
    expired.expires_at_unix_ms = now - 1;
    if (!require(session.dispatch(expired, now) == InputStatus::expired, "expired event was accepted")) return 1;

    InputEvent control{.session_id = session_id, .sequence = 3, .expires_at_unix_ms = now + 1'000,
                       .type = InputEventType::key, .pressed = true, .virtual_key = 0xA2};
    InputEvent alt = control;
    alt.sequence = 4;
    alt.virtual_key = 0xA4;
    InputEvent delete_key = alt;
    delete_key.sequence = 5;
    delete_key.virtual_key = 0x2E;
    if (!require(session.dispatch(control, now) == InputStatus::ok &&
                     session.dispatch(alt, now) == InputStatus::ok,
                 "modifier injection failed") ||
        !require(session.dispatch(delete_key, now) == InputStatus::access_denied,
                 "secure attention sequence was accepted") ||
        !require(session.dispatch(alt, now) == InputStatus::replay_detected,
                 "replayed event was accepted")) return 1;

    InputEvent button{.session_id = session_id, .sequence = 5, .expires_at_unix_ms = now + 1'000,
                      .type = InputEventType::mouse_button, .pressed = true,
                      .data = static_cast<std::int32_t>(MouseButton::left)};
    if (!require(session.dispatch(button, now) == InputStatus::ok, "mouse button injection failed") ||
        !require(session.revoke() == InputStatus::ok && session.state() == InputPermissionState::revoked,
                 "session revoke failed") ||
        !require(injected.size() == 6, "held inputs were not released on revoke") ||
        !require(session.dispatch(move, now) == InputStatus::access_denied,
                 "input after revoke was accepted") ||
        !require(session.stats().events_injected == 3 && session.stats().replayed_events == 1 &&
                     session.stats().expired_events == 1,
                 "input session statistics mismatch")) return 1;

    std::vector<InputEvent> view_events;
    InputSession view_only(session_id, std::make_unique<RecordingSink>(view_events));
    if (!require(view_only.grant_view_only() == InputStatus::ok &&
                     view_only.dispatch(move, now) == InputStatus::access_denied,
                 "view-only session accepted control")) return 1;

    std::cout << "Input security tests passed: injected=" << session.stats().events_injected
              << " rejected=" << session.stats().events_rejected
              << " replayed=" << session.stats().replayed_events
              << " audit_events=" << audit.size() << '\n';
    return 0;
}
