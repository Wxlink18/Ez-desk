#pragma once

#include "ezdesk/media/media_status.hpp"

#include <string>
#include <vector>

namespace ezdesk::media
{

enum class CodecKind
{
    h264_encoder,
    h264_decoder,
};

struct CodecDescriptor final
{
    std::string name;
    std::string class_id;
    bool hardware{};
    bool asynchronous{};
};

// 枚举系统中 NV12→H.264 编码器或 H.264→NV12 解码器，不在此处激活 MFT。
[[nodiscard]] MediaStatus enumerate_codecs(
    CodecKind kind,
    std::vector<CodecDescriptor>& codecs) noexcept;

} // namespace ezdesk::media
