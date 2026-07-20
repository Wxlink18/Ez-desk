cmake_minimum_required(VERSION 3.25)

project(
    EzDesk
    VERSION 1.0.0
    DESCRIPTION "Windows-first remote desktop learning project"
    LANGUAGES C CXX)

option(EZDESK_BUILD_TESTS "Build EzDesk native smoke tests" ON)
option(EZDESK_ENABLE_WEBRTC "Build the libdatachannel WebRTC transport" ON)
option(EZDESK_ENABLE_AUDIO "Build WASAPI and Opus system-audio support" ON)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(EZDESK_ARTIFACT_ROOT "${CMAKE_SOURCE_DIR}/artifacts/native")
foreach(configuration Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${configuration}" configuration_upper)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_${configuration_upper} "${EZDESK_ARTIFACT_ROOT}/${configuration}")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY_${configuration_upper} "${EZDESK_ARTIFACT_ROOT}/${configuration}")
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY_${configuration_upper} "${EZDESK_ARTIFACT_ROOT}/${configuration}/lib")
endforeach()

function(ezdesk_configure_cpp_target target_name)
    target_compile_features(${target_name} PUBLIC cxx_std_23)

    if(MSVC)
        target_compile_options(
            ${target_name}
            PRIVATE
                /W4
                /WX
                /permissive-
                /Zc:__cplusplus
                /Zc:preprocessor
                /utf-8)
    else()
        target_compile_options(${target_name} PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()
endfunction()

if(EZDESK_ENABLE_WEBRTC)
    set(EZDESK_MBEDTLS_SOURCE_DIR "${CMAKE_SOURCE_DIR}/.tools/mbedtls-src")
    set(EZDESK_LIBDATACHANNEL_SOURCE_DIR "${CMAKE_SOURCE_DIR}/.tools/libdatachannel-src")
    if(NOT EXISTS "${EZDESK_MBEDTLS_SOURCE_DIR}/CMakeLists.txt" OR
       NOT EXISTS "${EZDESK_LIBDATACHANNEL_SOURCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "WebRTC dependencies are missing. Run bootstrap.cmd first.")
    endif()

    # 安全依赖全部静态链接；不构建第三方示例、测试、安装目标和 WebSocket 信令层。
    set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(MBEDTLS_USER_CONFIG_FILE "" CACHE FILEPATH "" FORCE)
    set(USE_STATIC_MBEDTLS_LIBRARY ON CACHE BOOL "" FORCE)
    set(USE_SHARED_MBEDTLS_LIBRARY OFF CACHE BOOL "" FORCE)
    add_subdirectory("${EZDESK_MBEDTLS_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/third_party/mbedtls" EXCLUDE_FROM_ALL)
    target_compile_definitions(mbedtls PUBLIC MBEDTLS_SSL_DTLS_SRTP)
    if(NOT TARGET MbedTLS::MbedTLS)
        add_library(MbedTLS::MbedTLS INTERFACE IMPORTED)
        set_property(TARGET MbedTLS::MbedTLS PROPERTY INTERFACE_LINK_LIBRARIES MbedTLS::mbedtls)
    endif()

    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(USE_MBEDTLS ON CACHE BOOL "" FORCE)
    # libSRTP 自带经过其测试的 AES/SHA 实现；Mbed TLS 专用于 DTLS 和证书。
    set(ENABLE_MBEDTLS OFF CACHE BOOL "" FORCE)
    set(NO_WEBSOCKET ON CACHE BOOL "" FORCE)
    set(NO_EXAMPLES ON CACHE BOOL "" FORCE)
    set(NO_TESTS ON CACHE BOOL "" FORCE)
    set(WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
    set(RTC_UPDATE_VERSION_HEADER OFF CACHE BOOL "" FORCE)
    add_subdirectory(
        "${EZDESK_LIBDATACHANNEL_SOURCE_DIR}"
        "${CMAKE_BINARY_DIR}/third_party/libdatachannel"
        EXCLUDE_FROM_ALL)
    if(MSVC AND TARGET usrsctp)
        # 上游在特定内联路径触发 C4703 误报；只对第三方目标局部关闭，不降低 EzDesk /W4 /WX。
        target_compile_options(usrsctp PRIVATE /wd4703)
    endif()
endif()

if(EZDESK_ENABLE_AUDIO)
    set(EZDESK_OPUS_SOURCE_DIR "${CMAKE_SOURCE_DIR}/.tools/opus-src")
    if(NOT EXISTS "${EZDESK_OPUS_SOURCE_DIR}/CMakeLists.txt")
        message(FATAL_ERROR "Opus dependency is missing. Run bootstrap.cmd first.")
    endif()
    # 只静态链接加固后的 RFC 6716 基础编解码器，不构建示例、测试、安装目标或实验 DNN。
    set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
    set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
    set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
    set(OPUS_DRED OFF CACHE BOOL "" FORCE)
    set(OPUS_OSCE OFF CACHE BOOL "" FORCE)
    set(OPUS_HARDENING ON CACHE BOOL "" FORCE)
    # Opus 1.6 CMake 向 MSVC 传递 GCC 风格的 -msse4.1；关闭可选运行时分支以保持零告警构建。
    set(OPUS_X86_MAY_HAVE_SSE4_1 OFF CACHE BOOL "" FORCE)
    set(OPUS_X86_MAY_HAVE_AVX2 OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    add_subdirectory("${EZDESK_OPUS_SOURCE_DIR}" "${CMAKE_BINARY_DIR}/third_party/opus" EXCLUDE_FROM_ALL)
    set(BUILD_TESTING ${EZDESK_BUILD_TESTS} CACHE BOOL "" FORCE)
endif()

add_subdirectory(src/native/ezdesk_core)
add_subdirectory(src/native/ezdesk_capture)
add_subdirectory(src/native/ezdesk_media)
add_subdirectory(src/native/ezdesk_audio)
add_subdirectory(src/native/ezdesk_transport)
add_subdirectory(src/native/ezdesk_input)
add_subdirectory(src/native/ezdesk_native)

add_subdirectory(tools/native)

if(EZDESK_BUILD_TESTS)
    include(CTest)
    enable_testing()
    add_subdirectory(tests/native)
endif()
