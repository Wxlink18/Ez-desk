#include "ezdesk_native.h"

#include <stdio.h>

int main(void)
{
    ezdesk_runtime_info info = {0};
    info.struct_size = (uint32_t)sizeof(info);

    if (ezdesk_get_runtime_info(&info) != EZDESK_STATUS_OK)
    {
        fputs("C ABI runtime info query failed\n", stderr);
        return 1;
    }

    if (info.abi_version != EZDESK_NATIVE_ABI_VERSION)
    {
        fputs("C ABI version mismatch\n", stderr);
        return 1;
    }

    {
        uint32_t required_count = 0;
        const ezdesk_status query_status = ezdesk_enumerate_displays(
            NULL,
            0,
            (uint32_t)sizeof(ezdesk_display_info),
            &required_count);
        if (query_status != EZDESK_STATUS_OK && query_status != EZDESK_STATUS_BUFFER_TOO_SMALL)
        {
            fputs("C ABI display count query failed\n", stderr);
            return 1;
        }

        if (required_count > 0 && required_count <= 16)
        {
            ezdesk_display_info displays[16] = {0};
            uint32_t written_count = 0;
            const ezdesk_status enumerate_status = ezdesk_enumerate_displays(
                displays,
                16,
                (uint32_t)sizeof(ezdesk_display_info),
                &written_count);
            if (enumerate_status != EZDESK_STATUS_OK || written_count != required_count)
            {
                fputs("C ABI display enumeration failed\n", stderr);
                return 1;
            }
            if (displays[0].struct_size != sizeof(ezdesk_display_info) || displays[0].width == 0 ||
                displays[0].height == 0)
            {
                fputs("C ABI returned invalid display metadata\n", stderr);
                return 1;
            }
        }
    }

    {
        ezdesk_input_session_config config = {0};
        ezdesk_input_handle session = NULL;
        ezdesk_input_event event = {0};
        ezdesk_input_session_info session_info = {0};
        uint32_t index = 0;
        config.struct_size = (uint32_t)sizeof(config);
        config.enable_system_injection = 0; /* ABI 测试绝不向本机注入真实输入。 */
        for (index = 0; index < 16; ++index) config.session_id[index] = (uint8_t)(index + 1);
        if (ezdesk_input_create(&config, &session) != EZDESK_STATUS_OK || session == NULL)
        {
            fputs("C ABI input session creation failed\n", stderr);
            return 1;
        }
        if (ezdesk_input_grant(session, EZDESK_INPUT_PERMISSION_CONTROL) != EZDESK_STATUS_OK)
        {
            ezdesk_input_destroy(session);
            fputs("C ABI input consent failed\n", stderr);
            return 1;
        }
        event.struct_size = (uint32_t)sizeof(event);
        for (index = 0; index < 16; ++index) event.session_id[index] = config.session_id[index];
        event.sequence = 1;
        event.expires_at_unix_ms = 1800000001000ULL;
        event.type = EZDESK_INPUT_EVENT_MOUSE_MOVE;
        event.x = 32768;
        event.y = 32768;
        if (ezdesk_input_dispatch(session, &event, 1800000000000ULL) != EZDESK_STATUS_OK)
        {
            ezdesk_input_destroy(session);
            fputs("C ABI input dispatch failed\n", stderr);
            return 1;
        }
        if (ezdesk_input_dispatch(session, &event, 1800000000000ULL) != EZDESK_STATUS_REPLAY_DETECTED)
        {
            ezdesk_input_destroy(session);
            fputs("C ABI input replay protection failed\n", stderr);
            return 1;
        }
        session_info.struct_size = (uint32_t)sizeof(session_info);
        if (ezdesk_input_get_info(session, &session_info) != EZDESK_STATUS_OK ||
            session_info.events_injected != 1 || session_info.replayed_events != 1)
        {
            ezdesk_input_destroy(session);
            fputs("C ABI input statistics failed\n", stderr);
            return 1;
        }
        if (ezdesk_input_revoke(session) != EZDESK_STATUS_OK)
        {
            ezdesk_input_destroy(session);
            fputs("C ABI input revoke failed\n", stderr);
            return 1;
        }
        ezdesk_input_destroy(session);
    }

    printf("EzDesk C header smoke test passed: ABI %u\n", info.abi_version);
    return 0;
}
