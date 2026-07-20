using EzDesk.Client.Core.Native;
using EzDesk.Client.Core.Capture;
using EzDesk.Client.Core.Input;

try
{
    var info = NativeRuntime.Query();

    Require(info.AbiVersion == NativeRuntime.ExpectedAbiVersion, "ABI 版本不一致");
    Require(info.VersionMajor == 1 && info.VersionMinor == 0 && info.VersionPatch == 0,
        "产品版本不符合 1.0.0 发布约定");
    Require(!string.IsNullOrWhiteSpace(info.BuildId), "Build ID 不能为空");

    var displays = DisplayCatalog.Enumerate();
    foreach (var display in displays)
    {
        Require(display.Width > 0 && display.Height > 0, "显示器尺寸无效");
        Require(!string.IsNullOrWhiteSpace(display.DeviceName), "显示器设备名不能为空");
    }

    var inputSessionId = Guid.Parse("11223344-5566-7788-99aa-bbccddeeff00");
    using (var inputSession = RemoteInputSession.CreatePreview(inputSessionId))
    {
        inputSession.GrantControl();
        var inputNow = DateTimeOffset.FromUnixTimeMilliseconds(1_800_000_000_000);
        inputSession.Dispatch(new RemoteInputEvent(
            1, inputNow.AddSeconds(1), RemoteInputEventType.MouseMove, X: 32_768, Y: 32_768), inputNow);
        var inputInfo = inputSession.GetInfo();
        Require(inputInfo.State == InputPermissionState.Controlling && inputInfo.EventsInjected == 1,
            "托管输入会话状态异常");
        inputSession.Revoke();
        Require(inputSession.GetInfo().State == InputPermissionState.Revoked, "托管输入撤销失败");
    }

    if (args.Contains("--capture", StringComparer.OrdinalIgnoreCase))
    {
        Require(displays.Count > 0, "没有可用于采集测试的显示器");
        using var capture = DesktopCaptureSession.Create(displays[0].DisplayIndex);
        CaptureFrameInfo? capturedFrame = null;
        for (var attemptIndex = 0; attemptIndex < 20 && capturedFrame is null; attemptIndex++)
        {
            var attempt = capture.AcquireNextFrame(TimeSpan.FromMilliseconds(250));
            if (attempt.Status == CaptureAttemptStatus.AccessLost)
            {
                throw new InvalidOperationException("采集测试期间显示模式发生变化");
            }

            capturedFrame = attempt.Frame;
        }

        var frame = capturedFrame ?? throw new InvalidOperationException("采集窗口内没有收到桌面帧");
        Require(frame.Width > 0 && frame.Height > 0, "采集帧尺寸无效");
        Console.WriteLine(
            $"Managed capture passed: frame={frame.Sequence}, " +
            $"size={frame.Width}x{frame.Height}");
    }

    Console.WriteLine(
        $"Managed/native smoke test passed: {info.ProductVersion} (ABI {info.AbiVersion}, {info.BuildId}), " +
        $"displays={displays.Count}");
    return 0;
}
catch (Exception exception)
{
    Console.Error.WriteLine(exception);
    return 1;
}

static void Require(bool condition, string message)
{
    if (!condition)
    {
        throw new InvalidOperationException(message);
    }
}
