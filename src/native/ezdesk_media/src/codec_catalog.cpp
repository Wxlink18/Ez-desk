#include "ezdesk/media/codec_catalog.hpp"

#include <Windows.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <wrl/client.h>

#include <array>
#include <cstdint>
#include <string>
#include <utility>

namespace ezdesk::media
{
namespace
{

using Microsoft::WRL::ComPtr;

class MediaFoundationLease final
{
public:
    MediaFoundationLease() noexcept
        : result_(MFStartup(MF_VERSION, MFSTARTUP_FULL))
    {
    }

    ~MediaFoundationLease()
    {
        if (SUCCEEDED(result_))
        {
            MFShutdown();
        }
    }

    MediaFoundationLease(const MediaFoundationLease&) = delete;
    MediaFoundationLease& operator=(const MediaFoundationLease&) = delete;

    [[nodiscard]] HRESULT result() const noexcept
    {
        return result_;
    }

private:
    HRESULT result_;
};

class ActivationArray final
{
public:
    ~ActivationArray()
    {
        for (UINT32 index = 0; index < count_; ++index)
        {
            if (values_[index] != nullptr)
            {
                values_[index]->Release();
            }
        }
        CoTaskMemFree(values_);
    }

    [[nodiscard]] IMFActivate*** address() noexcept
    {
        return &values_;
    }

    [[nodiscard]] UINT32* count_address() noexcept
    {
        return &count_;
    }

    [[nodiscard]] IMFActivate* operator[](const UINT32 index) const noexcept
    {
        return values_[index];
    }

    [[nodiscard]] UINT32 count() const noexcept
    {
        return count_;
    }

private:
    IMFActivate** values_{};
    UINT32 count_{};
};

std::string utf8_from_wide(const wchar_t* const value, const int length)
{
    if (value == nullptr || length <= 0)
    {
        return {};
    }

    const auto required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value, length, nullptr, 0, nullptr, nullptr);
    if (required <= 0)
    {
        return {};
    }

    std::string result(static_cast<std::size_t>(required), '\0');
    const auto converted = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        value,
        length,
        result.data(),
        required,
        nullptr,
        nullptr);
    return converted == required ? result : std::string{};
}

std::string allocated_string_attribute(IMFAttributes* const attributes, const GUID& key)
{
    wchar_t* value = nullptr;
    UINT32 length = 0;
    const auto result = attributes->GetAllocatedString(key, &value, &length);
    if (FAILED(result))
    {
        return {};
    }

    const auto converted = utf8_from_wide(value, static_cast<int>(length));
    CoTaskMemFree(value);
    return converted;
}

std::string guid_attribute(IMFAttributes* const attributes, const GUID& key)
{
    GUID value{};
    if (FAILED(attributes->GetGUID(key, &value)))
    {
        return {};
    }

    std::array<wchar_t, 40> buffer{};
    const auto length = StringFromGUID2(value, buffer.data(), static_cast<int>(buffer.size()));
    return length > 1 ? utf8_from_wide(buffer.data(), length - 1) : std::string{};
}

} // namespace

MediaStatus enumerate_codecs(const CodecKind kind, std::vector<CodecDescriptor>& codecs) noexcept
{
    codecs.clear();

    try
    {
        MediaFoundationLease media_foundation;
        if (FAILED(media_foundation.result()))
        {
            return MediaStatus::internal_error;
        }

        const MFT_REGISTER_TYPE_INFO nv12_type{MFMediaType_Video, MFVideoFormat_NV12};
        const MFT_REGISTER_TYPE_INFO h264_type{MFMediaType_Video, MFVideoFormat_H264};
        const auto category = kind == CodecKind::h264_encoder ? MFT_CATEGORY_VIDEO_ENCODER
                                                              : MFT_CATEGORY_VIDEO_DECODER;
        const auto* input_type = kind == CodecKind::h264_encoder ? &nv12_type : &h264_type;
        const auto* output_type = kind == CodecKind::h264_encoder ? &h264_type : &nv12_type;
        constexpr UINT32 flags = MFT_ENUM_FLAG_SYNCMFT | MFT_ENUM_FLAG_ASYNCMFT | MFT_ENUM_FLAG_HARDWARE |
                                 MFT_ENUM_FLAG_LOCALMFT | MFT_ENUM_FLAG_SORTANDFILTER;

        ActivationArray activations;
        const auto result = MFTEnumEx(
            category,
            flags,
            input_type,
            output_type,
            activations.address(),
            activations.count_address());
        if (result == MF_E_TOPO_CODEC_NOT_FOUND)
        {
            return MediaStatus::codec_not_found;
        }
        if (FAILED(result))
        {
            return MediaStatus::codec_failure;
        }

        codecs.reserve(activations.count());
        for (UINT32 index = 0; index < activations.count(); ++index)
        {
            auto* const activation = activations[index];
            UINT32 asynchronous = FALSE;
            const auto hardware_url = allocated_string_attribute(activation, MFT_ENUM_HARDWARE_URL_Attribute);

            CodecDescriptor descriptor{};
            descriptor.name = allocated_string_attribute(activation, MFT_FRIENDLY_NAME_Attribute);
            descriptor.class_id = guid_attribute(activation, MFT_TRANSFORM_CLSID_Attribute);
            descriptor.hardware = !hardware_url.empty();
            descriptor.asynchronous =
                SUCCEEDED(activation->GetUINT32(MF_TRANSFORM_ASYNC, &asynchronous)) && asynchronous != FALSE;
            codecs.push_back(std::move(descriptor));
        }

        return codecs.empty() ? MediaStatus::codec_not_found : MediaStatus::ok;
    }
    catch (...)
    {
        codecs.clear();
        return MediaStatus::internal_error;
    }
}

} // namespace ezdesk::media
