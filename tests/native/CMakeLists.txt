add_executable(ezdesk_native_smoke ezdesk_native_smoke.cpp)
target_link_libraries(ezdesk_native_smoke PRIVATE ezdesk_native)
target_compile_definitions(
    ezdesk_native_smoke
    PRIVATE
        EZDESK_EXPECTED_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        EZDESK_EXPECTED_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        EZDESK_EXPECTED_VERSION_PATCH=${PROJECT_VERSION_PATCH})
ezdesk_configure_cpp_target(ezdesk_native_smoke)
add_test(NAME ezdesk_native_smoke COMMAND ezdesk_native_smoke)

add_executable(ezdesk_abi_c_smoke ezdesk_abi_c_smoke.c)
target_link_libraries(ezdesk_abi_c_smoke PRIVATE ezdesk_native)
if(MSVC)
    target_compile_options(ezdesk_abi_c_smoke PRIVATE /W4 /WX /utf-8)
else()
    target_compile_options(ezdesk_abi_c_smoke PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()
add_test(NAME ezdesk_abi_c_smoke COMMAND ezdesk_abi_c_smoke)

add_executable(ezdesk_capture_smoke ezdesk_capture_smoke.cpp)
target_link_libraries(ezdesk_capture_smoke PRIVATE ezdesk_capture)
ezdesk_configure_cpp_target(ezdesk_capture_smoke)
add_test(NAME ezdesk_capture_smoke COMMAND ezdesk_capture_smoke)
set_tests_properties(ezdesk_capture_smoke PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 15)

add_executable(ezdesk_display_selector_tests ezdesk_display_selector_tests.cpp)
target_link_libraries(ezdesk_display_selector_tests PRIVATE ezdesk_capture)
ezdesk_configure_cpp_target(ezdesk_display_selector_tests)
add_test(NAME ezdesk_display_selector_tests COMMAND ezdesk_display_selector_tests)

add_executable(ezdesk_latest_frame_queue_tests ezdesk_latest_frame_queue_tests.cpp)
target_link_libraries(ezdesk_latest_frame_queue_tests PRIVATE ezdesk_media)
ezdesk_configure_cpp_target(ezdesk_latest_frame_queue_tests)
add_test(NAME ezdesk_latest_frame_queue_tests COMMAND ezdesk_latest_frame_queue_tests)

add_executable(ezdesk_transport_tests ezdesk_transport_tests.cpp)
target_link_libraries(ezdesk_transport_tests PRIVATE ezdesk_transport)
ezdesk_configure_cpp_target(ezdesk_transport_tests)
add_test(NAME ezdesk_transport_tests COMMAND ezdesk_transport_tests)

add_test(NAME ezdesk_network_probe COMMAND ezdesk_network_probe)
set_tests_properties(ezdesk_network_probe PROPERTIES TIMEOUT 10)

add_executable(ezdesk_input_tests ezdesk_input_tests.cpp)
target_link_libraries(ezdesk_input_tests PRIVATE ezdesk_input)
ezdesk_configure_cpp_target(ezdesk_input_tests)
add_test(NAME ezdesk_input_tests COMMAND ezdesk_input_tests)

if(EZDESK_ENABLE_WEBRTC)
    add_test(NAME ezdesk_webrtc_probe COMMAND ezdesk_webrtc_probe)
    set_tests_properties(ezdesk_webrtc_probe PROPERTIES TIMEOUT 20)
endif()

add_test(NAME ezdesk_media_probe COMMAND ezdesk_media_probe --display 0)
set_tests_properties(ezdesk_media_probe PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)

if(EZDESK_ENABLE_AUDIO)
    add_executable(ezdesk_audio_tests ezdesk_audio_tests.cpp)
    target_link_libraries(ezdesk_audio_tests PRIVATE ezdesk_audio)
    ezdesk_configure_cpp_target(ezdesk_audio_tests)
    add_test(NAME ezdesk_audio_tests COMMAND ezdesk_audio_tests)

    add_test(NAME ezdesk_audio_probe COMMAND ezdesk_audio_probe)
    set_tests_properties(ezdesk_audio_probe PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 10)
endif()
