#include "ezdesk/media/h264_codec.hpp"

#include <Windows.h>
#include <codecapi.h>
#include <d3d10_1.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <wmcodecdsp.h>
#include <wmcontainer.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string_view>
#include <utility>
#include <vector>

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

MediaStatus codec_status_from_hresult(const HRESULT result) noexcept
{
    if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
    {
        return MediaStatus::need_more_input;
    }
    if (result == MF_E_TRANSFORM_STREAM_CHANGE)
    {
        return MediaStatus::stream_changed;
    }
    if (result == MF_E_NOTACCEPTING)
    {
        return MediaStatus::would_block;
    }
    if (result == MF_E_INVALIDMEDIATYPE || result == MF_E_TRANSFORM_TYPE_NOT_SET)
    {
        return MediaStatus::format_not_supported;
    }
    if (result == REGDB_E_CLASSNOTREG || result == MF_E_TOPO_CODEC_NOT_FOUND)
    {
        return MediaStatus::codec_not_found;
    }
    if (result == E_INVALIDARG || result == E_POINTER)
    {
        return MediaStatus::invalid_argument;
    }
    if (result == E_NOINTERFACE || result == E_NOTIMPL)
    {
        return MediaStatus::not_supported;
    }

    return MediaStatus::codec_failure;
}

bool valid_config(const H264CodecConfig& config) noexcept
{
    return config.width >= 48 && config.height >= 48 && config.width % 2 == 0 && config.height % 2 == 0 &&
           config.frame_rate_numerator > 0 && config.frame_rate_denominator > 0 && config.bit_rate > 0;
}

HRESULT configure_video_type(
    IMFMediaType* const type,
    const GUID& subtype,
    const H264CodecConfig& config) noexcept
{
    auto result = type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    if (SUCCEEDED(result))
    {
        result = type->SetGUID(MF_MT_SUBTYPE, subtype);
    }
    if (SUCCEEDED(result))
    {
        result = MFSetAttributeSize(type, MF_MT_FRAME_SIZE, config.width, config.height);
    }
    if (SUCCEEDED(result))
    {
        result = MFSetAttributeRatio(
            type,
            MF_MT_FRAME_RATE,
            config.frame_rate_numerator,
            config.frame_rate_denominator);
    }
    if (SUCCEEDED(result))
    {
        result = MFSetAttributeRatio(type, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    }
    if (SUCCEEDED(result))
    {
        result = type->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    }

    return result;
}

void set_optional_encoder_properties(IMFTransform* const transform, const H264CodecConfig& config) noexcept
{
    ComPtr<ICodecAPI> codec_api;
    if (FAILED(transform->QueryInterface(IID_PPV_ARGS(&codec_api))))
    {
        return;
    }

    VARIANT low_latency{};
    low_latency.vt = VT_BOOL;
    low_latency.boolVal = VARIANT_TRUE;
    codec_api->SetValue(&CODECAPI_AVLowLatencyMode, &low_latency);

    VARIANT rate_control{};
    rate_control.vt = VT_UI4;
    rate_control.ulVal = eAVEncCommonRateControlMode_CBR;
    codec_api->SetValue(&CODECAPI_AVEncCommonRateControlMode, &rate_control);

    VARIANT bit_rate{};
    bit_rate.vt = VT_UI4;
    bit_rate.ulVal = config.bit_rate;
    codec_api->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &bit_rate);

    VARIANT b_frame_count{};
    b_frame_count.vt = VT_UI4;
    b_frame_count.ulVal = 0;
    codec_api->SetValue(&CODECAPI_AVEncMPVDefaultBPictureCount, &b_frame_count);
}

void set_optional_decoder_properties(IMFTransform* const transform) noexcept
{
    ComPtr<ICodecAPI> codec_api;
    if (FAILED(transform->QueryInterface(IID_PPV_ARGS(&codec_api))))
    {
        return;
    }

    // 系统 H.264 解码器历史上要求 VT_UI4，而编码器使用 VT_BOOL。
    VARIANT low_latency{};
    low_latency.vt = VT_UI4;
    low_latency.ulVal = TRUE;
    codec_api->SetValue(&CODECAPI_AVLowLatencyMode, &low_latency);
}

HRESULT create_output_sample(const DWORD buffer_size, ComPtr<IMFSample>& sample) noexcept
{
    auto result = MFCreateSample(sample.ReleaseAndGetAddressOf());
    if (FAILED(result))
    {
        return result;
    }

    ComPtr<IMFMediaBuffer> buffer;
    result = MFCreateMemoryBuffer(buffer_size, buffer.ReleaseAndGetAddressOf());
    if (FAILED(result))
    {
        return result;
    }

    return sample->AddBuffer(buffer.Get());
}

MediaStatus append_encoded_sample(IMFSample* const sample, std::vector<EncodedFrame>& output)
{
    ComPtr<IMFMediaBuffer> buffer;
    auto result = sample->ConvertToContiguousBuffer(buffer.ReleaseAndGetAddressOf());
    if (FAILED(result))
    {
        return codec_status_from_hresult(result);
    }

    BYTE* data = nullptr;
    DWORD maximum_length = 0;
    DWORD current_length = 0;
    result = buffer->Lock(&data, &maximum_length, &current_length);
    if (FAILED(result))
    {
        return codec_status_from_hresult(result);
    }

    try
    {
        EncodedFrame frame{};
        frame.bytes.assign(data, data + current_length);
        sample->GetSampleTime(&frame.timestamp_100ns);
        sample->GetSampleDuration(&frame.duration_100ns);
        UINT32 clean_point = FALSE;
        frame.key_frame = SUCCEEDED(sample->GetUINT32(MFSampleExtension_CleanPoint, &clean_point)) &&
                          clean_point != FALSE;
        buffer->Unlock();
        output.push_back(std::move(frame));
        return MediaStatus::ok;
    }
    catch (...)
    {
        buffer->Unlock();
        return MediaStatus::internal_error;
    }
}

MediaStatus pull_encoder_output(
    IMFTransform* const transform,
    const MFT_OUTPUT_STREAM_INFO& stream_info,
    const DWORD fallback_buffer_size,
    std::vector<EncodedFrame>& output) noexcept
{
    for (;;)
    {
        ComPtr<IMFSample> provided_sample;
        if ((stream_info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0)
        {
            const auto result = create_output_sample(
                (std::max)(stream_info.cbSize, fallback_buffer_size),
                provided_sample);
            if (FAILED(result))
            {
                return codec_status_from_hresult(result);
            }
        }

        MFT_OUTPUT_DATA_BUFFER output_buffer{};
        output_buffer.dwStreamID = 0;
        output_buffer.pSample = provided_sample.Get();
        DWORD output_status = 0;
        const auto result = transform->ProcessOutput(0, 1, &output_buffer, &output_status);

        ComPtr<IMFSample> produced_sample;
        if (output_buffer.pSample == provided_sample.Get())
        {
            produced_sample = provided_sample;
        }
        else if (output_buffer.pSample != nullptr)
        {
            produced_sample.Attach(output_buffer.pSample);
        }
        if (output_buffer.pEvents != nullptr)
        {
            output_buffer.pEvents->Release();
        }

        if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
        {
            return MediaStatus::ok;
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }
        if (!produced_sample)
        {
            return MediaStatus::codec_failure;
        }

        const auto append_status = append_encoded_sample(produced_sample.Get(), output);
        if (!succeeded(append_status))
        {
            return append_status;
        }
    }
}

HRESULT select_decoder_nv12_output(
    IMFTransform* const transform,
    const H264CodecConfig& config) noexcept
{
    for (DWORD index = 0;; ++index)
    {
        ComPtr<IMFMediaType> candidate;
        const auto available_result = transform->GetOutputAvailableType(
            0,
            index,
            candidate.ReleaseAndGetAddressOf());
        if (available_result == MF_E_NO_MORE_TYPES)
        {
            return MF_E_INVALIDMEDIATYPE;
        }
        if (FAILED(available_result))
        {
            return available_result;
        }

        GUID subtype{};
        if (FAILED(candidate->GetGUID(MF_MT_SUBTYPE, &subtype)) || subtype != MFVideoFormat_NV12)
        {
            continue;
        }

        auto result = configure_video_type(candidate.Get(), MFVideoFormat_NV12, config);
        if (SUCCEEDED(result))
        {
            result = candidate->SetUINT32(MF_MT_DEFAULT_STRIDE, config.width);
        }
        if (SUCCEEDED(result))
        {
            result = transform->SetOutputType(0, candidate.Get(), 0);
        }
        return result;
    }
}

struct DecodedSurface final
{
    ComPtr<IMFSample> sample;
    ComPtr<ID3D11Texture2D> texture;
    std::uint32_t subresource_index{};
    std::int64_t timestamp_100ns{};
    std::int64_t duration_100ns{};
};

MediaStatus upload_cpu_nv12_sample(
    ID3D11Device* const device,
    IMFMediaBuffer* const buffer,
    const H264CodecConfig& config,
    ComPtr<ID3D11Texture2D>& texture) noexcept
{
    const auto required_length = static_cast<DWORD>(
        static_cast<std::uint64_t>(config.width) * config.height * 3 / 2);
    BYTE* data = nullptr;
    DWORD maximum_length = 0;
    DWORD current_length = 0;
    auto result = buffer->Lock(&data, &maximum_length, &current_length);
    if (FAILED(result))
    {
        return codec_status_from_hresult(result);
    }
    if (current_length < required_length)
    {
        buffer->Unlock();
        return MediaStatus::codec_failure;
    }

    D3D11_TEXTURE2D_DESC description{};
    description.Width = config.width;
    description.Height = config.height;
    description.MipLevels = 1;
    description.ArraySize = 1;
    description.Format = DXGI_FORMAT_NV12;
    description.SampleDesc.Count = 1;
    description.Usage = D3D11_USAGE_DEFAULT;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;

    const D3D11_SUBRESOURCE_DATA initial_data{
        .pSysMem = data,
        .SysMemPitch = config.width,
        .SysMemSlicePitch = 0,
    };
    result = device->CreateTexture2D(
        &description,
        &initial_data,
        texture.ReleaseAndGetAddressOf());
    buffer->Unlock();
    return SUCCEEDED(result) ? MediaStatus::ok : MediaStatus::gpu_failure;
}

MediaStatus extract_decoded_surface(
    ID3D11Device* const device,
    IMFSample* const sample,
    const H264CodecConfig& config,
    DecodedSurface& surface) noexcept
{
    ComPtr<IMFMediaBuffer> buffer;
    auto result = sample->GetBufferByIndex(0, buffer.ReleaseAndGetAddressOf());
    if (FAILED(result))
    {
        return codec_status_from_hresult(result);
    }

    ComPtr<IMFDXGIBuffer> dxgi_buffer;
    if (SUCCEEDED(buffer.As(&dxgi_buffer)))
    {
        result = dxgi_buffer->GetResource(IID_PPV_ARGS(surface.texture.ReleaseAndGetAddressOf()));
        if (FAILED(result))
        {
            return MediaStatus::gpu_failure;
        }
        UINT subresource_index = 0;
        result = dxgi_buffer->GetSubresourceIndex(&subresource_index);
        if (FAILED(result))
        {
            return MediaStatus::gpu_failure;
        }
        surface.subresource_index = subresource_index;
    }
    else
    {
        ComPtr<IMFMediaBuffer> contiguous_buffer;
        result = sample->ConvertToContiguousBuffer(contiguous_buffer.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }
        const auto upload_status = upload_cpu_nv12_sample(device, contiguous_buffer.Get(), config, surface.texture);
        if (!succeeded(upload_status))
        {
            return upload_status;
        }
    }

    surface.sample = sample;
    sample->GetSampleTime(&surface.timestamp_100ns);
    sample->GetSampleDuration(&surface.duration_100ns);
    return MediaStatus::ok;
}

MediaStatus pull_decoder_output(
    IMFTransform* const transform,
    ID3D11Device* const device,
    const H264CodecConfig& config,
    MFT_OUTPUT_STREAM_INFO& stream_info,
    std::vector<DecodedSurface>& output)
{
    const auto fallback_buffer_size = static_cast<DWORD>(
        static_cast<std::uint64_t>(config.width) * config.height * 3 / 2);

    for (;;)
    {
        ComPtr<IMFSample> provided_sample;
        if ((stream_info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0)
        {
            const auto sample_result = create_output_sample(
                (std::max)(stream_info.cbSize, fallback_buffer_size),
                provided_sample);
            if (FAILED(sample_result))
            {
                return codec_status_from_hresult(sample_result);
            }
        }

        MFT_OUTPUT_DATA_BUFFER output_buffer{};
        output_buffer.dwStreamID = 0;
        output_buffer.pSample = provided_sample.Get();
        DWORD output_status = 0;
        const auto result = transform->ProcessOutput(0, 1, &output_buffer, &output_status);

        ComPtr<IMFSample> produced_sample;
        if (output_buffer.pSample == provided_sample.Get())
        {
            produced_sample = provided_sample;
        }
        else if (output_buffer.pSample != nullptr)
        {
            produced_sample.Attach(output_buffer.pSample);
        }
        if (output_buffer.pEvents != nullptr)
        {
            output_buffer.pEvents->Release();
        }

        if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
        {
            return MediaStatus::ok;
        }
        if (result == MF_E_TRANSFORM_STREAM_CHANGE)
        {
            const auto type_result = select_decoder_nv12_output(transform, config);
            if (FAILED(type_result))
            {
                return codec_status_from_hresult(type_result);
            }
            const auto info_result = transform->GetOutputStreamInfo(0, &stream_info);
            if (FAILED(info_result))
            {
                return codec_status_from_hresult(info_result);
            }
            continue;
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }
        if (!produced_sample)
        {
            return MediaStatus::codec_failure;
        }

        DecodedSurface surface{};
        const auto extract_status = extract_decoded_surface(device, produced_sample.Get(), config, surface);
        if (!succeeded(extract_status))
        {
            return extract_status;
        }
        output.push_back(std::move(surface));
    }
}

} // namespace

struct H264Encoder::Impl final
{
    MediaFoundationLease media_foundation;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11Texture2D> staging_texture;
    ComPtr<IMFTransform> transform;
    MFT_OUTPUT_STREAM_INFO output_stream_info{};
    H264CodecConfig config;
    DWORD output_buffer_size{};
    DWORD owner_thread_id{};
    bool started{};
    bool key_frame_pending{};

    ~Impl()
    {
        if (started && transform)
        {
            transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
            transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        }
    }
};

struct DecodedFrame::Impl final
{
    ComPtr<IMFSample> sample;
    ComPtr<ID3D11Texture2D> texture;
    std::uint32_t subresource_index{};
    std::uint32_t width{};
    std::uint32_t height{};
    std::int64_t timestamp_100ns{};
    std::int64_t duration_100ns{};
};

struct H264Decoder::Impl final
{
    MediaFoundationLease media_foundation;
    ComPtr<ID3D11Device> device;
    ComPtr<IMFTransform> transform;
    ComPtr<IMFDXGIDeviceManager> device_manager;
    MFT_OUTPUT_STREAM_INFO output_stream_info{};
    H264CodecConfig config;
    DWORD owner_thread_id{};
    bool started{};
    bool d3d11_accelerated{};

    ~Impl()
    {
        if (started && transform)
        {
            transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
            transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        }
        if (d3d11_accelerated && transform)
        {
            transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0);
        }
    }
};

H264Encoder::H264Encoder(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

H264Encoder::~H264Encoder() = default;
H264Encoder::H264Encoder(H264Encoder&& other) noexcept = default;
H264Encoder& H264Encoder::operator=(H264Encoder&& other) noexcept = default;

MediaStatus H264Encoder::create(
    ID3D11Texture2D* const reference_nv12_texture,
    const H264CodecConfig& config,
    std::unique_ptr<H264Encoder>& encoder) noexcept
{
    encoder.reset();
    if (reference_nv12_texture == nullptr || !valid_config(config))
    {
        return MediaStatus::invalid_argument;
    }

    try
    {
        D3D11_TEXTURE2D_DESC texture_description{};
        reference_nv12_texture->GetDesc(&texture_description);
        if (texture_description.Format != DXGI_FORMAT_NV12 || texture_description.Width != config.width ||
            texture_description.Height != config.height || texture_description.ArraySize != 1)
        {
            return MediaStatus::format_not_supported;
        }

        auto impl = std::make_unique<Impl>();
        if (FAILED(impl->media_foundation.result()))
        {
            return MediaStatus::internal_error;
        }
        impl->config = config;
        impl->owner_thread_id = GetCurrentThreadId();
        reference_nv12_texture->GetDevice(impl->device.ReleaseAndGetAddressOf());
        impl->device->GetImmediateContext(impl->context.ReleaseAndGetAddressOf());

        auto staging_description = texture_description;
        staging_description.Usage = D3D11_USAGE_STAGING;
        staging_description.BindFlags = 0;
        staging_description.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        staging_description.MiscFlags = 0;
        auto result = impl->device->CreateTexture2D(
            &staging_description,
            nullptr,
            impl->staging_texture.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return MediaStatus::gpu_failure;
        }

        result = CoCreateInstance(
            CLSID_CMSH264EncoderMFT,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(impl->transform.ReleaseAndGetAddressOf()));
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        set_optional_encoder_properties(impl->transform.Get(), config);

        ComPtr<IMFMediaType> output_type;
        result = MFCreateMediaType(output_type.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result))
        {
            result = configure_video_type(output_type.Get(), MFVideoFormat_H264, config);
        }
        if (SUCCEEDED(result))
        {
            result = output_type->SetUINT32(MF_MT_AVG_BITRATE, config.bit_rate);
        }
        if (SUCCEEDED(result))
        {
            result = output_type->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
        }
        if (SUCCEEDED(result))
        {
            result = impl->transform->SetOutputType(0, output_type.Get(), 0);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        ComPtr<IMFMediaType> input_type;
        result = MFCreateMediaType(input_type.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result))
        {
            result = configure_video_type(input_type.Get(), MFVideoFormat_NV12, config);
        }
        if (SUCCEEDED(result))
        {
            result = input_type->SetUINT32(MF_MT_DEFAULT_STRIDE, config.width);
        }
        if (SUCCEEDED(result))
        {
            result = impl->transform->SetInputType(0, input_type.Get(), 0);
        }
        if (SUCCEEDED(result))
        {
            result = impl->transform->GetOutputStreamInfo(0, &impl->output_stream_info);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        const auto raw_frame_bytes = static_cast<std::uint64_t>(config.width) * config.height * 3 / 2;
        impl->output_buffer_size = static_cast<DWORD>(std::min<std::uint64_t>(raw_frame_bytes, MAXDWORD));

        result = impl->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        if (SUCCEEDED(result))
        {
            result = impl->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        impl->started = true;
        encoder = std::unique_ptr<H264Encoder>(new H264Encoder(std::move(impl)));
        return MediaStatus::ok;
    }
    catch (...)
    {
        encoder.reset();
        return MediaStatus::internal_error;
    }
}

MediaStatus H264Encoder::encode(const Nv12Frame& frame, std::vector<EncodedFrame>& output) noexcept
{
    output.clear();
    if (!impl_ || !impl_->started || impl_->owner_thread_id != GetCurrentThreadId() || !frame ||
        frame.texture() == nullptr)
    {
        return MediaStatus::invalid_state;
    }
    if (frame.width() != impl_->config.width || frame.height() != impl_->config.height)
    {
        return MediaStatus::format_not_supported;
    }

    try
    {
        ComPtr<ID3D11Device> frame_device;
        frame.texture()->GetDevice(frame_device.ReleaseAndGetAddressOf());
        if (frame_device.Get() != impl_->device.Get())
        {
            return MediaStatus::invalid_argument;
        }

        const auto buffer_length = static_cast<DWORD>(
            static_cast<std::uint64_t>(impl_->config.width) * impl_->config.height * 3 / 2);
        ComPtr<IMFMediaBuffer> input_buffer;
        auto result = MFCreateMemoryBuffer(buffer_length, input_buffer.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        BYTE* destination = nullptr;
        DWORD maximum_length = 0;
        result = input_buffer->Lock(&destination, &maximum_length, nullptr);
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        impl_->context->CopyResource(impl_->staging_texture.Get(), frame.texture());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        result = impl_->context->Map(impl_->staging_texture.Get(), 0, D3D11_MAP_READ, 0, &mapped);
        if (FAILED(result))
        {
            input_buffer->Unlock();
            return MediaStatus::gpu_failure;
        }

        const auto* const source = static_cast<const std::uint8_t*>(mapped.pData);
        for (std::uint32_t row = 0; row < impl_->config.height; ++row)
        {
            std::memcpy(
                destination + static_cast<std::size_t>(impl_->config.width) * row,
                source + static_cast<std::size_t>(mapped.RowPitch) * row,
                impl_->config.width);
        }
        const auto* const source_chroma =
            source + static_cast<std::size_t>(mapped.RowPitch) * impl_->config.height;
        auto* const destination_chroma =
            destination + static_cast<std::size_t>(impl_->config.width) * impl_->config.height;
        for (std::uint32_t row = 0; row < impl_->config.height / 2; ++row)
        {
            std::memcpy(
                destination_chroma + static_cast<std::size_t>(impl_->config.width) * row,
                source_chroma + static_cast<std::size_t>(mapped.RowPitch) * row,
                impl_->config.width);
        }
        impl_->context->Unmap(impl_->staging_texture.Get(), 0);
        input_buffer->Unlock();
        input_buffer->SetCurrentLength(buffer_length);

        ComPtr<IMFSample> input_sample;
        result = MFCreateSample(input_sample.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result))
        {
            result = input_sample->AddBuffer(input_buffer.Get());
        }
        if (SUCCEEDED(result))
        {
            result = input_sample->SetSampleTime(frame.timing().timestamp_100ns);
        }
        if (SUCCEEDED(result))
        {
            result = input_sample->SetSampleDuration(frame.timing().duration_100ns);
        }
        if (SUCCEEDED(result) && impl_->key_frame_pending)
        {
            result = input_sample->SetUINT32(MFASFSampleExtension_OutputCleanPoint, TRUE);
            if (SUCCEEDED(result)) result = input_sample->SetUINT32(MFSampleExtension_CleanPoint, TRUE);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }
        result = impl_->transform->ProcessInput(0, input_sample.Get(), 0);
        if (result == MF_E_NOTACCEPTING)
        {
            const auto pull_status = pull_encoder_output(
                impl_->transform.Get(),
                impl_->output_stream_info,
                impl_->output_buffer_size,
                output);
            if (!succeeded(pull_status))
            {
                return pull_status;
            }
            result = impl_->transform->ProcessInput(0, input_sample.Get(), 0);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }
        impl_->key_frame_pending = false;

        return pull_encoder_output(
            impl_->transform.Get(),
            impl_->output_stream_info,
            impl_->output_buffer_size,
            output);
    }
    catch (...)
    {
        output.clear();
        return MediaStatus::internal_error;
    }
}

MediaStatus H264Encoder::drain(std::vector<EncodedFrame>& output) noexcept
{
    output.clear();
    if (!impl_ || !impl_->started || impl_->owner_thread_id != GetCurrentThreadId())
    {
        return MediaStatus::invalid_state;
    }

    auto result = impl_->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    if (SUCCEEDED(result))
    {
        result = impl_->transform->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
    }
    if (FAILED(result))
    {
        return codec_status_from_hresult(result);
    }

    impl_->started = false;
    const auto pull_status = pull_encoder_output(
        impl_->transform.Get(),
        impl_->output_stream_info,
        impl_->output_buffer_size,
        output);
    impl_->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    return pull_status;
}

MediaStatus H264Encoder::request_key_frame() noexcept
{
    if (!impl_ || !impl_->started || impl_->owner_thread_id != GetCurrentThreadId())
        return MediaStatus::invalid_state;
    ComPtr<ICodecAPI> codec_api;
    const auto query_result = impl_->transform.As(&codec_api);
    if (FAILED(query_result))
    {
        impl_->key_frame_pending = true;
        return MediaStatus::ok;
    }
    VARIANT value{};
    value.vt = VT_UI4;
    value.ulVal = TRUE;
    const auto result = codec_api->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &value);
    if (SUCCEEDED(result)) return MediaStatus::ok;
    impl_->key_frame_pending = true;
    return MediaStatus::ok;
}

MediaStatus H264Encoder::update_bit_rate(const std::uint32_t bit_rate) noexcept
{
    if (!impl_ || !impl_->started || impl_->owner_thread_id != GetCurrentThreadId())
        return MediaStatus::invalid_state;
    if (bit_rate == 0) return MediaStatus::invalid_argument;
    ComPtr<ICodecAPI> codec_api;
    const auto query_result = impl_->transform.As(&codec_api);
    if (FAILED(query_result)) return codec_status_from_hresult(query_result);
    VARIANT value{};
    value.vt = VT_UI4;
    value.ulVal = bit_rate;
    const auto result = codec_api->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &value);
    if (FAILED(result)) return codec_status_from_hresult(result);
    impl_->config.bit_rate = bit_rate;
    return MediaStatus::ok;
}

std::string_view H264Encoder::backend_name() const noexcept
{
    return impl_ ? "Microsoft H264 Encoder MFT (synchronous reference)" : std::string_view{};
}

DecodedFrame::DecodedFrame() noexcept = default;
DecodedFrame::~DecodedFrame() = default;
DecodedFrame::DecodedFrame(DecodedFrame&& other) noexcept = default;
DecodedFrame& DecodedFrame::operator=(DecodedFrame&& other) noexcept = default;

DecodedFrame::DecodedFrame(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

DecodedFrame::operator bool() const noexcept
{
    return impl_ && impl_->texture;
}

ID3D11Texture2D* DecodedFrame::texture() const noexcept
{
    return impl_ ? impl_->texture.Get() : nullptr;
}

std::uint32_t DecodedFrame::subresource_index() const noexcept
{
    return impl_ ? impl_->subresource_index : 0;
}

std::uint32_t DecodedFrame::width() const noexcept
{
    return impl_ ? impl_->width : 0;
}

std::uint32_t DecodedFrame::height() const noexcept
{
    return impl_ ? impl_->height : 0;
}

std::int64_t DecodedFrame::timestamp_100ns() const noexcept
{
    return impl_ ? impl_->timestamp_100ns : 0;
}

std::int64_t DecodedFrame::duration_100ns() const noexcept
{
    return impl_ ? impl_->duration_100ns : 0;
}

H264Decoder::H264Decoder(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

H264Decoder::~H264Decoder() = default;
H264Decoder::H264Decoder(H264Decoder&& other) noexcept = default;
H264Decoder& H264Decoder::operator=(H264Decoder&& other) noexcept = default;

MediaStatus H264Decoder::create(
    ID3D11Device* const device,
    const H264CodecConfig& config,
    std::unique_ptr<H264Decoder>& decoder) noexcept
{
    decoder.reset();
    if (device == nullptr || !valid_config(config))
    {
        return MediaStatus::invalid_argument;
    }

    try
    {
        auto impl = std::make_unique<Impl>();
        if (FAILED(impl->media_foundation.result()))
        {
            return MediaStatus::internal_error;
        }
        impl->device = device;
        impl->config = config;
        impl->owner_thread_id = GetCurrentThreadId();

        auto result = CoCreateInstance(
            CLSID_CMSH264DecoderMFT,
            nullptr,
            CLSCTX_INPROC_SERVER,
            IID_PPV_ARGS(impl->transform.ReleaseAndGetAddressOf()));
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        set_optional_decoder_properties(impl->transform.Get());

        ComPtr<IMFAttributes> transform_attributes;
        UINT32 d3d11_aware = FALSE;
        if (SUCCEEDED(impl->transform->GetAttributes(transform_attributes.ReleaseAndGetAddressOf())) &&
            SUCCEEDED(transform_attributes->GetUINT32(MF_SA_D3D11_AWARE, &d3d11_aware)) &&
            d3d11_aware != FALSE)
        {
            ComPtr<ID3D10Multithread> multithread;
            if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&multithread))))
            {
                multithread->SetMultithreadProtected(TRUE);
            }

            UINT reset_token = 0;
            result = MFCreateDXGIDeviceManager(&reset_token, impl->device_manager.ReleaseAndGetAddressOf());
            if (SUCCEEDED(result))
            {
                result = impl->device_manager->ResetDevice(device, reset_token);
            }
            if (SUCCEEDED(result))
            {
                result = impl->transform->ProcessMessage(
                    MFT_MESSAGE_SET_D3D_MANAGER,
                    reinterpret_cast<ULONG_PTR>(impl->device_manager.Get()));
            }
            if (SUCCEEDED(result))
            {
                impl->d3d11_accelerated = true;
            }
            else
            {
                impl->device_manager.Reset();
            }
        }

        ComPtr<IMFMediaType> input_type;
        result = MFCreateMediaType(input_type.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result))
        {
            result = configure_video_type(input_type.Get(), MFVideoFormat_H264, config);
        }
        if (SUCCEEDED(result))
        {
            result = impl->transform->SetInputType(0, input_type.Get(), 0);
        }
        if (SUCCEEDED(result))
        {
            result = select_decoder_nv12_output(impl->transform.Get(), config);
        }
        if (SUCCEEDED(result))
        {
            result = impl->transform->GetOutputStreamInfo(0, &impl->output_stream_info);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        result = impl->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        if (SUCCEEDED(result))
        {
            result = impl->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        impl->started = true;
        decoder = std::unique_ptr<H264Decoder>(new H264Decoder(std::move(impl)));
        return MediaStatus::ok;
    }
    catch (...)
    {
        decoder.reset();
        return MediaStatus::internal_error;
    }
}

MediaStatus H264Decoder::decode(const EncodedFrame& frame, std::vector<DecodedFrame>& output) noexcept
{
    output.clear();
    if (!impl_ || !impl_->started || impl_->owner_thread_id != GetCurrentThreadId() || frame.bytes.empty())
    {
        return MediaStatus::invalid_state;
    }

    try
    {
        if (frame.bytes.size() > MAXDWORD)
        {
            return MediaStatus::invalid_argument;
        }

        ComPtr<IMFMediaBuffer> input_buffer;
        auto result = MFCreateMemoryBuffer(
            static_cast<DWORD>(frame.bytes.size()),
            input_buffer.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        BYTE* destination = nullptr;
        result = input_buffer->Lock(&destination, nullptr, nullptr);
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }
        std::memcpy(destination, frame.bytes.data(), frame.bytes.size());
        input_buffer->Unlock();
        input_buffer->SetCurrentLength(static_cast<DWORD>(frame.bytes.size()));

        ComPtr<IMFSample> input_sample;
        result = MFCreateSample(input_sample.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result))
        {
            result = input_sample->AddBuffer(input_buffer.Get());
        }
        if (SUCCEEDED(result))
        {
            result = input_sample->SetSampleTime(frame.timestamp_100ns);
        }
        if (SUCCEEDED(result))
        {
            result = input_sample->SetSampleDuration(frame.duration_100ns);
        }
        if (SUCCEEDED(result) && frame.key_frame)
        {
            result = input_sample->SetUINT32(MFSampleExtension_CleanPoint, TRUE);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        std::vector<DecodedSurface> surfaces;
        result = impl_->transform->ProcessInput(0, input_sample.Get(), 0);
        if (result == MF_E_NOTACCEPTING)
        {
            const auto pull_status = pull_decoder_output(
                impl_->transform.Get(),
                impl_->device.Get(),
                impl_->config,
                impl_->output_stream_info,
                surfaces);
            if (!succeeded(pull_status))
            {
                return pull_status;
            }
            result = impl_->transform->ProcessInput(0, input_sample.Get(), 0);
        }
        if (FAILED(result))
        {
            return codec_status_from_hresult(result);
        }

        const auto pull_status = pull_decoder_output(
            impl_->transform.Get(),
            impl_->device.Get(),
            impl_->config,
            impl_->output_stream_info,
            surfaces);
        if (!succeeded(pull_status))
        {
            return pull_status;
        }

        output.reserve(surfaces.size());
        for (auto& surface : surfaces)
        {
            auto frame_impl = std::make_unique<DecodedFrame::Impl>();
            frame_impl->sample = std::move(surface.sample);
            frame_impl->texture = std::move(surface.texture);
            frame_impl->subresource_index = surface.subresource_index;
            frame_impl->width = impl_->config.width;
            frame_impl->height = impl_->config.height;
            frame_impl->timestamp_100ns = surface.timestamp_100ns;
            frame_impl->duration_100ns = surface.duration_100ns;
            output.emplace_back(DecodedFrame(std::move(frame_impl)));
        }
        return MediaStatus::ok;
    }
    catch (...)
    {
        output.clear();
        return MediaStatus::internal_error;
    }
}

MediaStatus H264Decoder::drain(std::vector<DecodedFrame>& output) noexcept
{
    output.clear();
    if (!impl_ || !impl_->started || impl_->owner_thread_id != GetCurrentThreadId())
    {
        return MediaStatus::invalid_state;
    }

    auto result = impl_->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    if (SUCCEEDED(result))
    {
        result = impl_->transform->ProcessMessage(MFT_MESSAGE_COMMAND_DRAIN, 0);
    }
    if (FAILED(result))
    {
        return codec_status_from_hresult(result);
    }

    try
    {
        std::vector<DecodedSurface> surfaces;
        const auto pull_status = pull_decoder_output(
            impl_->transform.Get(),
            impl_->device.Get(),
            impl_->config,
            impl_->output_stream_info,
            surfaces);
        impl_->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        impl_->started = false;
        if (!succeeded(pull_status))
        {
            return pull_status;
        }

        output.reserve(surfaces.size());
        for (auto& surface : surfaces)
        {
            auto frame_impl = std::make_unique<DecodedFrame::Impl>();
            frame_impl->sample = std::move(surface.sample);
            frame_impl->texture = std::move(surface.texture);
            frame_impl->subresource_index = surface.subresource_index;
            frame_impl->width = impl_->config.width;
            frame_impl->height = impl_->config.height;
            frame_impl->timestamp_100ns = surface.timestamp_100ns;
            frame_impl->duration_100ns = surface.duration_100ns;
            output.emplace_back(DecodedFrame(std::move(frame_impl)));
        }
        return MediaStatus::ok;
    }
    catch (...)
    {
        impl_->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        impl_->started = false;
        output.clear();
        return MediaStatus::internal_error;
    }
}

std::string_view H264Decoder::backend_name() const noexcept
{
    return impl_ ? "Microsoft H264 Video Decoder MFT" : std::string_view{};
}

bool H264Decoder::d3d11_accelerated() const noexcept
{
    return impl_ && impl_->d3d11_accelerated;
}

} // namespace ezdesk::media
