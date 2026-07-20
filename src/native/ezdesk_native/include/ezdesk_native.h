#ifndef EZDESK_NATIVE_H
#define EZDESK_NATIVE_H

#include <stdint.h>

#if defined(_WIN32)
#if defined(EZDESK_NATIVE_BUILD)
#define EZDESK_API __declspec(dllexport)
#else
#define EZDESK_API __declspec(dllimport)
#endif
#define EZDESK_CALL __cdecl
#else
#define EZDESK_API __attribute__((visibility("default")))
#define EZDESK_CALL
#endif

#if defined(__cplusplus)
#define EZDESK_NOEXCEPT noexcept
extern "C"
{
#else
#define EZDESK_NOEXCEPT
#endif

#define EZDESK_NATIVE_ABI_VERSION 1u
#define EZDESK_BUILD_ID_CAPACITY 64u
#define EZDESK_DISPLAY_DEVICE_NAME_CAPACITY 64u
#define EZDESK_DISPLAY_ADAPTER_NAME_CAPACITY 128u

typedef enum ezdesk_status
{
    EZDESK_STATUS_OK = 0,
    EZDESK_STATUS_INVALID_ARGUMENT = 1,
    EZDESK_STATUS_ABI_MISMATCH = 2,
    EZDESK_STATUS_INTERNAL_ERROR = 3,
    EZDESK_STATUS_BUFFER_TOO_SMALL = 4,
    EZDESK_STATUS_NOT_FOUND = 5,
    EZDESK_STATUS_NOT_SUPPORTED = 6,
    EZDESK_STATUS_TIMEOUT = 7,
    EZDESK_STATUS_ACCESS_DENIED = 8,
    EZDESK_STATUS_ACCESS_LOST = 9,
    EZDESK_STATUS_DEVICE_BUSY = 10,
    EZDESK_STATUS_GPU_FAILURE = 11,
    EZDESK_STATUS_INVALID_STATE = 12,
    EZDESK_STATUS_EXPIRED = 13,
    EZDESK_STATUS_REPLAY_DETECTED = 14,
    EZDESK_STATUS_WRONG_SESSION = 15,
    EZDESK_STATUS_INJECTION_FAILED = 16
} ezdesk_status;

typedef enum ezdesk_input_permission
{
    EZDESK_INPUT_PERMISSION_VIEW_ONLY = 1,
    EZDESK_INPUT_PERMISSION_CONTROL = 2
} ezdesk_input_permission;

typedef enum ezdesk_input_state
{
    EZDESK_INPUT_STATE_AWAITING_CONSENT = 0,
    EZDESK_INPUT_STATE_VIEW_ONLY = 1,
    EZDESK_INPUT_STATE_CONTROLLING = 2,
    EZDESK_INPUT_STATE_REVOKED = 3,
    EZDESK_INPUT_STATE_CLOSED = 4
} ezdesk_input_state;

typedef enum ezdesk_input_event_type
{
    EZDESK_INPUT_EVENT_MOUSE_MOVE = 1,
    EZDESK_INPUT_EVENT_MOUSE_BUTTON = 2,
    EZDESK_INPUT_EVENT_MOUSE_WHEEL = 3,
    EZDESK_INPUT_EVENT_KEY = 4
} ezdesk_input_event_type;

typedef enum ezdesk_display_rotation
{
    EZDESK_DISPLAY_ROTATION_IDENTITY = 0,
    EZDESK_DISPLAY_ROTATION_90 = 1,
    EZDESK_DISPLAY_ROTATION_180 = 2,
    EZDESK_DISPLAY_ROTATION_270 = 3,
    EZDESK_DISPLAY_ROTATION_UNSPECIFIED = 4
} ezdesk_display_rotation;

typedef struct ezdesk_runtime_info
{
    /* 调用方必须设置为 sizeof(ezdesk_runtime_info)，用于未来 ABI 向后兼容。 */
    uint32_t struct_size;
    uint32_t abi_version;
    uint32_t version_major;
    uint32_t version_minor;
    uint32_t version_patch;
    char build_id[EZDESK_BUILD_ID_CAPACITY];
} ezdesk_runtime_info;

typedef struct ezdesk_display_info
{
    uint32_t struct_size;
    uint32_t display_index;
    uint64_t adapter_luid;
    uint32_t output_index;
    uint32_t width;
    uint32_t height;
    int32_t desktop_left;
    int32_t desktop_top;
    int32_t desktop_right;
    int32_t desktop_bottom;
    uint32_t rotation;
    uint32_t attached_to_desktop;
    char device_name[EZDESK_DISPLAY_DEVICE_NAME_CAPACITY];
    char adapter_name[EZDESK_DISPLAY_ADAPTER_NAME_CAPACITY];
} ezdesk_display_info;

typedef struct ezdesk_capture_config
{
    uint32_t struct_size;
    uint32_t display_index;
} ezdesk_capture_config;

typedef struct ezdesk_capture_frame_info
{
    uint32_t struct_size;
    uint64_t sequence;
    int64_t acquired_qpc;
    int64_t present_qpc;
    int64_t mouse_update_qpc;
    int64_t qpc_frequency;
    uint32_t width;
    uint32_t height;
    uint32_t accumulated_frames;
    uint32_t dirty_rect_count;
    uint32_t move_rect_count;
    uint32_t pointer_shape_bytes;
    int32_t pointer_x;
    int32_t pointer_y;
    uint32_t pointer_visible;
} ezdesk_capture_frame_info;

typedef struct ezdesk_input_session_config
{
    uint32_t struct_size;
    uint8_t session_id[16];
    /* 仅被控端本地确认流程可设为 1；测试和主控预览必须保持 0。 */
    uint32_t enable_system_injection;
} ezdesk_input_session_config;

typedef struct ezdesk_input_event
{
    uint32_t struct_size;
    uint8_t session_id[16];
    uint64_t sequence;
    uint64_t expires_at_unix_ms;
    uint32_t type;
    int32_t x;
    int32_t y;
    int32_t data;
    uint16_t virtual_key;
    uint8_t pressed;
    uint8_t extended_key;
} ezdesk_input_event;

typedef struct ezdesk_input_session_info
{
    uint32_t struct_size;
    uint32_t state;
    uint64_t events_received;
    uint64_t events_injected;
    uint64_t events_rejected;
    uint64_t replayed_events;
    uint64_t expired_events;
} ezdesk_input_session_info;

typedef struct ezdesk_capture_session ezdesk_capture_session;
typedef ezdesk_capture_session* ezdesk_capture_handle;
typedef struct ezdesk_input_session ezdesk_input_session;
typedef ezdesk_input_session* ezdesk_input_handle;

EZDESK_API uint32_t EZDESK_CALL ezdesk_get_abi_version(void) EZDESK_NOEXCEPT;

EZDESK_API ezdesk_status EZDESK_CALL
ezdesk_get_runtime_info(ezdesk_runtime_info* info) EZDESK_NOEXCEPT;

/* 返回进程生命周期内有效的只读 UTF-8 字符串，调用方不得释放或修改。 */
EZDESK_API const char* EZDESK_CALL ezdesk_status_message(ezdesk_status status) EZDESK_NOEXCEPT;

/*
 * displays 为空或容量不足时返回 BUFFER_TOO_SMALL，并通过 required_count 返回最新数量。
 * display_info_size 必须等于 sizeof(ezdesk_display_info)，防止不同 ABI 布局导致越界。
 */
EZDESK_API ezdesk_status EZDESK_CALL ezdesk_enumerate_displays(
    ezdesk_display_info* displays,
    uint32_t capacity,
    uint32_t display_info_size,
    uint32_t* required_count) EZDESK_NOEXCEPT;

EZDESK_API ezdesk_status EZDESK_CALL ezdesk_capture_create(
    const ezdesk_capture_config* config,
    ezdesk_capture_handle* capture) EZDESK_NOEXCEPT;

EZDESK_API void EZDESK_CALL ezdesk_capture_destroy(ezdesk_capture_handle capture) EZDESK_NOEXCEPT;

EZDESK_API ezdesk_status EZDESK_CALL ezdesk_capture_acquire_next_frame(
    ezdesk_capture_handle capture,
    uint32_t timeout_ms,
    ezdesk_capture_frame_info* frame_info) EZDESK_NOEXCEPT;

EZDESK_API ezdesk_status EZDESK_CALL ezdesk_input_create(
    const ezdesk_input_session_config* config,
    ezdesk_input_handle* session) EZDESK_NOEXCEPT;
EZDESK_API void EZDESK_CALL ezdesk_input_destroy(ezdesk_input_handle session) EZDESK_NOEXCEPT;
EZDESK_API ezdesk_status EZDESK_CALL ezdesk_input_grant(
    ezdesk_input_handle session,
    uint32_t permission) EZDESK_NOEXCEPT;
EZDESK_API ezdesk_status EZDESK_CALL ezdesk_input_revoke(ezdesk_input_handle session) EZDESK_NOEXCEPT;
EZDESK_API ezdesk_status EZDESK_CALL ezdesk_input_dispatch(
    ezdesk_input_handle session,
    const ezdesk_input_event* event,
    uint64_t now_unix_ms) EZDESK_NOEXCEPT;
EZDESK_API ezdesk_status EZDESK_CALL ezdesk_input_get_info(
    ezdesk_input_handle session,
    ezdesk_input_session_info* info) EZDESK_NOEXCEPT;

#if defined(__cplusplus)
}
#endif

#undef EZDESK_NOEXCEPT

#endif
