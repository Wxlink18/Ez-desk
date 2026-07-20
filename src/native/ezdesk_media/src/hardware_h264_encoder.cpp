#include "ezdesk/media/hardware_h264_encoder.hpp"

#include <Windows.h>
#include <codecapi.h>
#include <d3d10_1.h>
#include <d3d11.h>
#include <dxgi.h>
#include <icodecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <wmcontainer.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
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

MediaStatus status_from_hresult(const HRESULT result) noexcept
{
    if (result == MF_E_NO_EVENTS_AVAILABLE)
    {
        return MediaStatus::would_block;
    }
    if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
    {
        return MediaStatus::need_more_input;
    }
    if (result == MF_E_TRANSFORM_STREAM_CHANGE)
    {
        return MediaStatus::stream_changed;
    }
    if (result == MF_E_INVALIDMEDIATYPE || result == MF_E_TRANSFORM_TYPE_NOT_SET ||
        result == MF_E_UNSUPPORTED_D3D_TYPE)
    {
        return MediaStatus::format_not_supported;
    }
    if (result == MF_E_TOPO_CODEC_NOT_FOUND || result == REGDB_E_CLASSNOTREG)
    {
        return MediaStatus::codec_not_found;
    }
    if (result == E_INVALIDARG || result == E_POINTER)
    {
        return MediaStatus::invalid_argument;
    }
    if (result == E_NOINTERFACE || result == E_NOTIMPL || result == MF_E_TRANSFORM_ASYNC_LOCKED)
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

    VARIANT b_frames{};
    b_frames.vt = VT_UI4;
    b_frames.ulVal = 0;
    codec_api->SetValue(&CODECAPI_AVEncMPVDefaultBPictureCount, &b_frames);
}

std::string utf8_from_allocated_string(IMFAttributes* const attributes, const GUID& key)
{
    wchar_t* wide = nullptr;
    UINT32 length = 0;
    if (FAILED(attributes->GetAllocatedString(key, &wide, &length)))
    {
        return {};
    }

    const auto required = WideCharToMultiByte(
        CP_UTF8,
        WC_ERR_INVALID_CHARS,
        wide,
        static_cast<int>(length),
        nullptr,
        0,
        nullptr,
        nullptr);
    std::string value;
    if (required > 0)
    {
        value.resize(static_cast<std::size_t>(required));
        WideCharToMultiByte(
            CP_UTF8,
            WC_ERR_INVALID_CHARS,
            wide,
            static_cast<int>(length),
            value.data(),
            required,
            nullptr,
            nullptr);
    }
    CoTaskMemFree(wide);
    return value;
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
    if (SUCCEEDED(result))
    {
        result = sample->AddBuffer(buffer.Get());
    }
    return result;
}

MediaStatus append_encoded_sample(IMFSample* const sample, std::vector<EncodedFrame>& output)
{
    ComPtr<IMFMediaBuffer> buffer;
    auto result = sample->ConvertToContiguousBuffer(buffer.ReleaseAndGetAddressOf());
    if (FAILED(result))
    {
        return status_from_hresult(result);
    }

    BYTE* bytes = nullptr;
    DWORD current_length = 0;
    result = buffer->Lock(&bytes, nullptr, &current_length);
    if (FAILED(result))
    {
        return status_from_hresult(result);
    }

    try
    {
        EncodedFrame frame{};
        frame.bytes.assign(bytes, bytes + current_length);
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

} // namespace

struct HardwareH264Encoder::Impl final
{
    MediaFoundationLease media_foundation;
    ComPtr<ID3D11Device> device;
    ComPtr<IMFDXGIDeviceManager> device_manager;
    ComPtr<IMFActivate> activation;
    ComPtr<IMFTransform> transform;
    ComPtr<IMFMediaEventGenerator> event_generator;
    MFT_OUTPUT_STREAM_INFO output_stream_info{};
    H264CodecConfig config;
    std::string backend_name;
    DWORD output_buffer_size{};
    DWORD owner_thread_id{};
    std::uint32_t timeout_ms{};
    std::uint32_t need_input_events{};
    std::uint32_t have_output_events{};
    bool drain_complete{};
    bool started{};
    bool first_sample{true};
    bool key_frame_pending{};

    ~Impl()
    {
        if (started && transform)
        {
            transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
            transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        }
        if (transform)
        {
            transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0);
            transform.Reset();
        }
        if (activation)
        {
            activation->ShutdownObject();
        }
    }

    [[nodiscard]] MediaStatus poll_event() noexcept
    {
        ComPtr<IMFMediaEvent> event;
        const auto result = event_generator->GetEvent(MF_EVENT_FLAG_NO_WAIT, event.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        HRESULT event_status = S_OK;
        event->GetStatus(&event_status);
        if (FAILED(event_status))
        {
            return status_from_hresult(event_status);
        }

        MediaEventType event_type = MEUnknown;
        if (FAILED(event->GetType(&event_type)))
        {
            return MediaStatus::codec_failure;
        }

        if (event_type == METransformNeedInput)
        {
            ++need_input_events;
        }
        else if (event_type == METransformHaveOutput)
        {
            ++have_output_events;
        }
        else if (event_type == METransformDrainComplete)
        {
            drain_complete = true;
        }
        else if (event_type == MEError)
        {
            return MediaStatus::codec_failure;
        }
        return MediaStatus::ok;
    }

    [[nodiscard]] MediaStatus wait_for_need_input() noexcept
    {
        const auto deadline = GetTickCount64() + timeout_ms;
        while (need_input_events == 0)
        {
            const auto status = poll_event();
            if (status != MediaStatus::would_block && !succeeded(status))
            {
                return status;
            }
            if (need_input_events > 0)
            {
                break;
            }
            if (GetTickCount64() >= deadline)
            {
                return MediaStatus::timeout;
            }
            Sleep(1);
        }
        return MediaStatus::ok;
    }

    [[nodiscard]] MediaStatus wait_for_have_output() noexcept
    {
        const auto deadline = GetTickCount64() + timeout_ms;
        while (have_output_events == 0)
        {
            const auto status = poll_event();
            if (status != MediaStatus::would_block && !succeeded(status))
            {
                return status;
            }
            if (have_output_events > 0)
            {
                break;
            }
            if (GetTickCount64() >= deadline)
            {
                return MediaStatus::timeout;
            }
            Sleep(1);
        }
        --have_output_events;
        return MediaStatus::ok;
    }

    [[nodiscard]] MediaStatus process_one_output(std::vector<EncodedFrame>& output) noexcept
    {
        ComPtr<IMFSample> provided_sample;
        if ((output_stream_info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) == 0)
        {
            const auto result = create_output_sample(
                (std::max)(output_stream_info.cbSize, output_buffer_size),
                provided_sample);
            if (FAILED(result))
            {
                return status_from_hresult(result);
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

        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        return produced_sample ? append_encoded_sample(produced_sample.Get(), output)
                               : MediaStatus::codec_failure;
    }
};

HardwareH264Encoder::HardwareH264Encoder(std::unique_ptr<Impl> impl) noexcept
    : impl_(std::move(impl))
{
}

HardwareH264Encoder::~HardwareH264Encoder() = default;
HardwareH264Encoder::HardwareH264Encoder(HardwareH264Encoder&& other) noexcept = default;
HardwareH264Encoder& HardwareH264Encoder::operator=(HardwareH264Encoder&& other) noexcept = default;

MediaStatus HardwareH264Encoder::create(
    ID3D11Texture2D* const reference_nv12_texture,
    const H264CodecConfig& config,
    std::unique_ptr<HardwareH264Encoder>& encoder,
    const HardwareEncoderOptions& options) noexcept
{
    encoder.reset();
    if (reference_nv12_texture == nullptr || !valid_config(config) || options.event_timeout_ms == 0)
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
        impl->timeout_ms = options.event_timeout_ms;
        impl->owner_thread_id = GetCurrentThreadId();
        reference_nv12_texture->GetDevice(impl->device.ReleaseAndGetAddressOf());

        ComPtr<ID3D10Multithread> multithread;
        if (SUCCEEDED(impl->device.As(&multithread)))
        {
            multithread->SetMultithreadProtected(TRUE);
        }

        ComPtr<IDXGIDevice> dxgi_device;
        ComPtr<IDXGIAdapter> adapter;
        auto result = impl->device.As(&dxgi_device);
        if (SUCCEEDED(result))
        {
            result = dxgi_device->GetAdapter(adapter.ReleaseAndGetAddressOf());
        }
        DXGI_ADAPTER_DESC adapter_description{};
        if (SUCCEEDED(result))
        {
            result = adapter->GetDesc(&adapter_description);
        }
        if (FAILED(result))
        {
            return MediaStatus::gpu_failure;
        }

        ComPtr<IMFAttributes> enumeration_attributes;
        result = MFCreateAttributes(enumeration_attributes.ReleaseAndGetAddressOf(), 1);
        if (SUCCEEDED(result))
        {
            result = enumeration_attributes->SetBlob(
                MFT_ENUM_ADAPTER_LUID,
                reinterpret_cast<const UINT8*>(&adapter_description.AdapterLuid),
                sizeof(adapter_description.AdapterLuid));
        }
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        const MFT_REGISTER_TYPE_INFO input_type_info{MFMediaType_Video, MFVideoFormat_NV12};
        const MFT_REGISTER_TYPE_INFO output_type_info{MFMediaType_Video, MFVideoFormat_H264};
        ActivationArray activations;
        result = MFTEnum2(
            MFT_CATEGORY_VIDEO_ENCODER,
            MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER,
            &input_type_info,
            &output_type_info,
            enumeration_attributes.Get(),
            activations.address(),
            activations.count_address());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        if (activations.count() == 0)
        {
            return MediaStatus::codec_not_found;
        }

        MediaStatus last_status = MediaStatus::codec_not_found;
        for (UINT32 index = 0; index < activations.count(); ++index)
        {
            impl->activation = activations[index];
            impl->backend_name = utf8_from_allocated_string(impl->activation.Get(), MFT_FRIENDLY_NAME_Attribute);
            result = impl->activation->ActivateObject(IID_PPV_ARGS(impl->transform.ReleaseAndGetAddressOf()));
            if (FAILED(result))
            {
                last_status = status_from_hresult(result);
                impl->activation.Reset();
                continue;
            }

            ComPtr<IMFAttributes> transform_attributes;
            result = impl->transform->GetAttributes(transform_attributes.ReleaseAndGetAddressOf());
            if (SUCCEEDED(result))
            {
                result = transform_attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
            }
            UINT32 asynchronous = FALSE;
            UINT32 d3d11_aware = FALSE;
            if (SUCCEEDED(result))
            {
                result = transform_attributes->GetUINT32(MF_TRANSFORM_ASYNC, &asynchronous);
            }
            if (SUCCEEDED(result))
            {
                result = transform_attributes->GetUINT32(MF_SA_D3D11_AWARE, &d3d11_aware);
            }
            if (FAILED(result) || asynchronous == FALSE || d3d11_aware == FALSE)
            {
                last_status = MediaStatus::not_supported;
                impl->transform.Reset();
                impl->activation->ShutdownObject();
                impl->activation.Reset();
                continue;
            }

            UINT reset_token = 0;
            result = MFCreateDXGIDeviceManager(&reset_token, impl->device_manager.ReleaseAndGetAddressOf());
            if (SUCCEEDED(result))
            {
                result = impl->device_manager->ResetDevice(impl->device.Get(), reset_token);
            }
            if (SUCCEEDED(result))
            {
                result = impl->transform->ProcessMessage(
                    MFT_MESSAGE_SET_D3D_MANAGER,
                    reinterpret_cast<ULONG_PTR>(impl->device_manager.Get()));
            }

            set_optional_encoder_properties(impl->transform.Get(), config);
            ComPtr<IMFMediaType> output_type;
            if (SUCCEEDED(result))
            {
                result = MFCreateMediaType(output_type.ReleaseAndGetAddressOf());
            }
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

            ComPtr<IMFMediaType> input_type;
            if (SUCCEEDED(result))
            {
                result = MFCreateMediaType(input_type.ReleaseAndGetAddressOf());
            }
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
            if (SUCCEEDED(result))
            {
                result = impl->transform.As(&impl->event_generator);
            }

            if (SUCCEEDED(result))
            {
                result = impl->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
            }
            if (SUCCEEDED(result))
            {
                result = impl->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
            }
            if (FAILED(result))
            {
                last_status = status_from_hresult(result);
                impl->transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0);
                impl->event_generator.Reset();
                impl->transform.Reset();
                impl->device_manager.Reset();
                impl->activation->ShutdownObject();
                impl->activation.Reset();
                continue;
            }

            const auto raw_frame_bytes = static_cast<std::uint64_t>(config.width) * config.height * 3 / 2;
            impl->output_buffer_size = static_cast<DWORD>(
                (std::min)(raw_frame_bytes, static_cast<std::uint64_t>(MAXDWORD)));
            impl->started = true;
            last_status = impl->wait_for_need_input();
            if (succeeded(last_status))
            {
                encoder = std::unique_ptr<HardwareH264Encoder>(new HardwareH264Encoder(std::move(impl)));
                return MediaStatus::ok;
            }

            impl->started = false;
            impl->transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
            impl->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
            impl->transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0);
            impl->event_generator.Reset();
            impl->transform.Reset();
            impl->device_manager.Reset();
            impl->activation->ShutdownObject();
            impl->activation.Reset();
        }
        return last_status;
    }
    catch (...)
    {
        encoder.reset();
        return MediaStatus::internal_error;
    }
}

MediaStatus HardwareH264Encoder::encode(
    const Nv12Frame& frame,
    std::vector<EncodedFrame>& output) noexcept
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

        if (impl_->need_input_events == 0)
        {
            const auto input_status = impl_->wait_for_need_input();
            if (!succeeded(input_status))
            {
                return input_status;
            }
        }
        --impl_->need_input_events;

        ComPtr<IMFMediaBuffer> surface_buffer;
        auto result = MFCreateDXGISurfaceBuffer(
            __uuidof(ID3D11Texture2D),
            frame.texture(),
            0,
            FALSE,
            surface_buffer.ReleaseAndGetAddressOf());
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        ComPtr<IMFSample> sample;
        result = MFCreateSample(sample.ReleaseAndGetAddressOf());
        if (SUCCEEDED(result))
        {
            result = sample->AddBuffer(surface_buffer.Get());
        }
        if (SUCCEEDED(result))
        {
            result = sample->SetSampleTime(frame.timing().timestamp_100ns);
        }
        if (SUCCEEDED(result))
        {
            result = sample->SetSampleDuration(frame.timing().duration_100ns);
        }
        if (SUCCEEDED(result) && impl_->first_sample)
        {
            result = sample->SetUINT32(MFSampleExtension_Discontinuity, TRUE);
        }
        if (SUCCEEDED(result) && impl_->key_frame_pending)
        {
            // 部分厂商 MFT 拒绝 CodecAPI，却支持输入样本上的强制 clean-point DUE。
            result = sample->SetUINT32(MFASFSampleExtension_OutputCleanPoint, TRUE);
            if (SUCCEEDED(result)) result = sample->SetUINT32(MFSampleExtension_CleanPoint, TRUE);
        }
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }

        result = impl_->transform->ProcessInput(0, sample.Get(), 0);
        if (FAILED(result))
        {
            return status_from_hresult(result);
        }
        impl_->first_sample = false;
        impl_->key_frame_pending = false;

        const auto output_status = impl_->wait_for_have_output();
        if (!succeeded(output_status))
        {
            return output_status;
        }
        return impl_->process_one_output(output);
    }
    catch (...)
    {
        output.clear();
        return MediaStatus::internal_error;
    }
}

MediaStatus HardwareH264Encoder::drain(std::vector<EncodedFrame>& output) noexcept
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
        return status_from_hresult(result);
    }

    const auto deadline = GetTickCount64() + impl_->timeout_ms;
    while (!impl_->drain_complete)
    {
        while (impl_->have_output_events > 0)
        {
            --impl_->have_output_events;
            const auto output_status = impl_->process_one_output(output);
            if (!succeeded(output_status))
            {
                return output_status;
            }
        }

        const auto event_status = impl_->poll_event();
        if (event_status != MediaStatus::would_block && !succeeded(event_status))
        {
            return event_status;
        }
        if (!impl_->drain_complete && GetTickCount64() >= deadline)
        {
            return MediaStatus::timeout;
        }
        if (!impl_->drain_complete)
        {
            Sleep(1);
        }
    }

    while (impl_->have_output_events > 0)
    {
        --impl_->have_output_events;
        const auto output_status = impl_->process_one_output(output);
        if (!succeeded(output_status))
        {
            return output_status;
        }
    }

    impl_->transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
    impl_->started = false;
    return MediaStatus::ok;
}

MediaStatus HardwareH264Encoder::request_key_frame() noexcept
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
    // 请求尚未消费，转为逐样本 DUE；实际输出仍由调用方检查 CleanPoint。
    impl_->key_frame_pending = true;
    return MediaStatus::ok;
}

MediaStatus HardwareH264Encoder::update_bit_rate(const std::uint32_t bit_rate) noexcept
{
    if (!impl_ || !impl_->started || impl_->owner_thread_id != GetCurrentThreadId())
        return MediaStatus::invalid_state;
    if (bit_rate == 0) return MediaStatus::invalid_argument;
    ComPtr<ICodecAPI> codec_api;
    const auto query_result = impl_->transform.As(&codec_api);
    if (FAILED(query_result)) return status_from_hresult(query_result);
    VARIANT value{};
    value.vt = VT_UI4;
    value.ulVal = bit_rate;
    const auto result = codec_api->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &value);
    if (FAILED(result)) return status_from_hresult(result);
    impl_->config.bit_rate = bit_rate;
    return MediaStatus::ok;
}

std::string_view HardwareH264Encoder::backend_name() const noexcept
{
    return impl_ ? std::string_view{impl_->backend_name} : std::string_view{};
}

bool HardwareH264Encoder::zero_copy_input() const noexcept
{
    return impl_ != nullptr;
}

} // namespace ezdesk::media
