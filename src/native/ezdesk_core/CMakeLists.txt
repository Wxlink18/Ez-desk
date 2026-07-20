add_library(ezdesk_core STATIC)

target_sources(
    ezdesk_core
    PRIVATE
        src/runtime.cpp
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS include
        FILES
            include/ezdesk/core/runtime.hpp
            include/ezdesk/core/version.hpp)

target_include_directories(ezdesk_core PUBLIC include)
target_compile_definitions(
    ezdesk_core
    PUBLIC
        EZDESK_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        EZDESK_VERSION_MINOR=${PROJECT_VERSION_MINOR}
        EZDESK_VERSION_PATCH=${PROJECT_VERSION_PATCH}
    PRIVATE
        EZDESK_BUILD_ID="local-msvc")
set_target_properties(ezdesk_core PROPERTIES POSITION_INDEPENDENT_CODE ON)

ezdesk_configure_cpp_target(ezdesk_core)
