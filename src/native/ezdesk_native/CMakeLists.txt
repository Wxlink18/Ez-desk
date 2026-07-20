add_library(ezdesk_native SHARED)

target_sources(
    ezdesk_native
    PRIVATE
        src/ezdesk_native.cpp
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS include
        FILES include/ezdesk_native.h)

target_include_directories(ezdesk_native PUBLIC include)
target_link_libraries(ezdesk_native PRIVATE ezdesk_capture ezdesk_core ezdesk_input)
target_compile_definitions(ezdesk_native PRIVATE EZDESK_NATIVE_BUILD)

set_target_properties(
    ezdesk_native
    PROPERTIES
        OUTPUT_NAME "ezdesk_native"
        WINDOWS_EXPORT_ALL_SYMBOLS OFF)

ezdesk_configure_cpp_target(ezdesk_native)
