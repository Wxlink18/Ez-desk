#pragma once

#include <cstdint>
#include <string_view>

namespace ezdesk::core
{

struct RuntimeInfo final
{
    std::uint32_t abi_version;
    std::uint32_t version_major;
    std::uint32_t version_minor;
    std::uint32_t version_patch;
    std::string_view build_id;
};

[[nodiscard]] RuntimeInfo runtime_info() noexcept;

} // namespace ezdesk::core

