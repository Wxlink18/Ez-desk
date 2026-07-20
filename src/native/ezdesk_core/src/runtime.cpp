#include "ezdesk/core/runtime.hpp"

#include "ezdesk/core/version.hpp"

#ifndef EZDESK_BUILD_ID
#define EZDESK_BUILD_ID "unknown"
#endif

namespace ezdesk::core
{

RuntimeInfo runtime_info() noexcept
{
    return RuntimeInfo{
        .abi_version = native_abi_version,
        .version_major = version_major,
        .version_minor = version_minor,
        .version_patch = version_patch,
        .build_id = EZDESK_BUILD_ID,
    };
}

} // namespace ezdesk::core

