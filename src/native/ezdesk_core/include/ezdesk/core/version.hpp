#pragma once

#include <cstdint>

namespace ezdesk::core
{

#if !defined(EZDESK_VERSION_MAJOR) || !defined(EZDESK_VERSION_MINOR) || !defined(EZDESK_VERSION_PATCH)
#error "EzDesk product version must be supplied by the root CMake project."
#endif

// 产品版本只在根 CMakeLists.txt 维护，避免 DLL、测试和托管层各自保留过期常量。
inline constexpr std::uint32_t version_major = EZDESK_VERSION_MAJOR;
inline constexpr std::uint32_t version_minor = EZDESK_VERSION_MINOR;
inline constexpr std::uint32_t version_patch = EZDESK_VERSION_PATCH;

// ABI 版本只在二进制边界不兼容时递增，不跟随产品小版本变化。
inline constexpr std::uint32_t native_abi_version = 1;

} // namespace ezdesk::core
