using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Runtime.CompilerServices;
using System.Windows.Input;
using EzDesk.Client.Core.Capture;
using EzDesk.Client.Core.Native;
using EzDesk.Client.Core.Input;

namespace EzDesk.Controller.ViewModels;

public sealed class MainWindowViewModel : INotifyPropertyChanged, IDisposable
{
    private readonly AsyncDelegateCommand captureFrameCommand;
    private string runtimeState = "尚未检测";
    private string productVersion = "—";
    private string abiVersion = "—";
    private string buildId = "—";
    private string diagnosticMessage = "等待加载原生运行时。";
    private string displayState = "尚未枚举";
    private string captureState = "选择显示器后可验证单帧采集。";
    private DisplayInfo? selectedDisplay;
    private bool isCapturing;
    private RemoteInputSession? inputSession;
    private InputPermissionState? inputPermission;
    private ulong inputSequence;
    private string inputSessionId = "—";
    private string inputState = "未创建会话";
    private string inputStatistics = "输入权限必须由被控端本地用户明确授予。";
    private readonly DelegateCommand grantViewOnlyCommand;
    private readonly DelegateCommand grantControlCommand;
    private readonly DelegateCommand sendPreviewInputCommand;
    private readonly DelegateCommand revokeInputCommand;

    public MainWindowViewModel()
    {
        RefreshCommand = new DelegateCommand(RefreshAll);
        captureFrameCommand = new AsyncDelegateCommand(CaptureSelectedFrameAsync, () => SelectedDisplay is not null);
        CaptureFrameCommand = captureFrameCommand;
        StartInputSessionCommand = new DelegateCommand(StartInputSession);
        grantViewOnlyCommand = new DelegateCommand(GrantViewOnly, () => inputPermission == InputPermissionState.AwaitingConsent);
        grantControlCommand = new DelegateCommand(GrantControl, () => inputPermission == InputPermissionState.AwaitingConsent);
        sendPreviewInputCommand = new DelegateCommand(SendPreviewInput, () => inputPermission == InputPermissionState.Controlling);
        revokeInputCommand = new DelegateCommand(RevokeInput, () => inputPermission is InputPermissionState.ViewOnly or InputPermissionState.Controlling);
        GrantViewOnlyCommand = grantViewOnlyCommand;
        GrantControlCommand = grantControlCommand;
        SendPreviewInputCommand = sendPreviewInputCommand;
        RevokeInputCommand = revokeInputCommand;
    }

    public event PropertyChangedEventHandler? PropertyChanged;

    public ICommand RefreshCommand { get; }

    public ICommand CaptureFrameCommand { get; }
    public ICommand StartInputSessionCommand { get; }
    public ICommand GrantViewOnlyCommand { get; }
    public ICommand GrantControlCommand { get; }
    public ICommand SendPreviewInputCommand { get; }
    public ICommand RevokeInputCommand { get; }

    public string InputSessionId { get => inputSessionId; private set => SetField(ref inputSessionId, value); }
    public string InputState { get => inputState; private set => SetField(ref inputState, value); }
    public string InputStatistics { get => inputStatistics; private set => SetField(ref inputStatistics, value); }

    public ObservableCollection<DisplayInfo> Displays { get; } = [];

    public DisplayInfo? SelectedDisplay
    {
        get => selectedDisplay;
        set
        {
            if (ReferenceEquals(selectedDisplay, value))
            {
                return;
            }

            selectedDisplay = value;
            OnPropertyChanged();
            captureFrameCommand.RaiseCanExecuteChanged();
        }
    }

    public string RuntimeState
    {
        get => runtimeState;
        private set => SetField(ref runtimeState, value);
    }

    public string ProductVersion
    {
        get => productVersion;
        private set => SetField(ref productVersion, value);
    }

    public string AbiVersion
    {
        get => abiVersion;
        private set => SetField(ref abiVersion, value);
    }

    public string BuildId
    {
        get => buildId;
        private set => SetField(ref buildId, value);
    }

    public string DiagnosticMessage
    {
        get => diagnosticMessage;
        private set => SetField(ref diagnosticMessage, value);
    }

    public string DisplayState
    {
        get => displayState;
        private set => SetField(ref displayState, value);
    }

    public string CaptureState
    {
        get => captureState;
        private set => SetField(ref captureState, value);
    }

    public void RefreshAll()
    {
        RefreshNativeRuntime();
        RefreshDisplays();
    }

    private void RefreshNativeRuntime()
    {
        try
        {
            var info = NativeRuntime.Query();
            RuntimeState = "已连接";
            ProductVersion = info.ProductVersion;
            AbiVersion = info.AbiVersion.ToString();
            BuildId = info.BuildId;
            DiagnosticMessage = "C# 已通过版本化 C ABI 成功调用 C++23 运行时。";
        }
        catch (NativeRuntimeException exception)
        {
            RuntimeState = "不可用";
            ProductVersion = "—";
            AbiVersion = "—";
            BuildId = "—";
            DiagnosticMessage = exception.Message;
        }
    }

    private void RefreshDisplays()
    {
        try
        {
            var displays = DisplayCatalog.Enumerate();
            Displays.Clear();
            foreach (var display in displays)
            {
                Displays.Add(display);
            }

            SelectedDisplay = Displays.FirstOrDefault();
            DisplayState = Displays.Count == 0 ? "无活动显示器" : $"{Displays.Count} 台活动显示器";
            CaptureState = Displays.Count == 0
                ? "当前会话没有可供 Desktop Duplication 使用的活动输出。"
                : "已获得显示器快照，可进行单帧采集。";
        }
        catch (NativeRuntimeException exception)
        {
            Displays.Clear();
            SelectedDisplay = null;
            DisplayState = "枚举失败";
            CaptureState = exception.Message;
        }
    }

    private async Task CaptureSelectedFrameAsync()
    {
        var display = SelectedDisplay;
        if (display is null || isCapturing)
        {
            return;
        }

        isCapturing = true;
        captureFrameCommand.RaiseCanExecuteChanged();
        CaptureState = "正在创建 D3D11 设备并等待桌面更新…";

        try
        {
            // D3D11 设备、Duplication 和 Acquire 调用都在同一个工作线程完成，保持采集对象线程约束。
            var attempt = await Task.Run(() => CaptureOneFrame(display.DisplayIndex));
            CaptureState = attempt.Status switch
            {
                CaptureAttemptStatus.Frame when attempt.Frame is { } frame =>
                    $"帧 #{frame.Sequence} · {frame.Width} × {frame.Height}\n" +
                    $"累积帧 {frame.AccumulatedFrames} · 脏区域 {frame.DirtyRectCount} · 移动区域 {frame.MoveRectCount}\n" +
                    $"Present→Acquire {frame.PresentToAcquireMilliseconds:F2} ms · 指针 {(frame.PointerVisible ? "可见" : "隐藏")}",
                CaptureAttemptStatus.AccessLost => "显示模式发生变化，DXGI 访问已失效；重新枚举后即可恢复。",
                _ => "等待期间桌面没有产生新帧。移动鼠标或切换窗口后重试。",
            };
        }
        catch (NativeRuntimeException exception)
        {
            CaptureState = exception.Message;
        }
        finally
        {
            isCapturing = false;
            captureFrameCommand.RaiseCanExecuteChanged();
        }
    }

    private static CaptureAttempt CaptureOneFrame(uint displayIndex)
    {
        using var capture = DesktopCaptureSession.Create(displayIndex);
        for (var attemptIndex = 0; attemptIndex < 10; attemptIndex++)
        {
            var attempt = capture.AcquireNextFrame(TimeSpan.FromMilliseconds(250));
            if (attempt.Status != CaptureAttemptStatus.Timeout)
            {
                return attempt;
            }
        }

        return new CaptureAttempt(CaptureAttemptStatus.Timeout, null);
    }

    private void StartInputSession()
    {
        inputSession?.Dispose();
        var id = Guid.NewGuid();
        inputSession = RemoteInputSession.CreatePreview(id);
        inputPermission = InputPermissionState.AwaitingConsent;
        inputSequence = 0;
        InputSessionId = id.ToString("N");
        InputState = "等待本地用户授权";
        InputStatistics = "安全预览模式：所有通过校验的事件由 NullInputSink 接收，不注入当前电脑。";
        RefreshInputCommands();
    }

    private void GrantViewOnly()
    {
        inputSession!.GrantViewOnly();
        inputPermission = InputPermissionState.ViewOnly;
        InputState = "仅查看（输入已阻止）";
        UpdateInputStatistics();
    }

    private void GrantControl()
    {
        inputSession!.GrantControl();
        inputPermission = InputPermissionState.Controlling;
        InputState = "允许控制（可随时撤销）";
        UpdateInputStatistics();
    }

    private void SendPreviewInput()
    {
        var now = DateTimeOffset.UtcNow;
        inputSession!.Dispatch(new RemoteInputEvent(
            ++inputSequence, now.AddSeconds(2), RemoteInputEventType.MouseMove,
            X: 32_768, Y: 32_768), now);
        UpdateInputStatistics();
    }

    private void RevokeInput()
    {
        inputSession!.Revoke();
        inputPermission = InputPermissionState.Revoked;
        InputState = "控制已撤销";
        UpdateInputStatistics();
    }

    private void UpdateInputStatistics()
    {
        var info = inputSession!.GetInfo();
        InputStatistics = $"接收 {info.EventsReceived} · 接受 {info.EventsInjected} · 拒绝 {info.EventsRejected} · " +
                          $"重放 {info.ReplayedEvents} · 过期 {info.ExpiredEvents}";
        RefreshInputCommands();
    }

    private void RefreshInputCommands()
    {
        grantViewOnlyCommand.RaiseCanExecuteChanged();
        grantControlCommand.RaiseCanExecuteChanged();
        sendPreviewInputCommand.RaiseCanExecuteChanged();
        revokeInputCommand.RaiseCanExecuteChanged();
    }

    public void Dispose()
    {
        inputSession?.Dispose();
        inputSession = null;
        inputPermission = InputPermissionState.Closed;
    }

    private void SetField(ref string field, string value, [CallerMemberName] string? propertyName = null)
    {
        if (field == value)
        {
            return;
        }

        field = value;
        OnPropertyChanged(propertyName);
    }

    private void OnPropertyChanged([CallerMemberName] string? propertyName = null) =>
        PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(propertyName));

    private sealed class DelegateCommand(Action execute, Func<bool>? canExecute = null) : ICommand
    {
        public event EventHandler? CanExecuteChanged;

        public bool CanExecute(object? parameter) => canExecute?.Invoke() ?? true;

        public void Execute(object? parameter) => execute();

        public void RaiseCanExecuteChanged() => CanExecuteChanged?.Invoke(this, EventArgs.Empty);
    }

    private sealed class AsyncDelegateCommand(Func<Task> execute, Func<bool> canExecute) : ICommand
    {
        private bool executing;

        public event EventHandler? CanExecuteChanged;

        public bool CanExecute(object? parameter) => !executing && canExecute();

        public async void Execute(object? parameter)
        {
            if (!CanExecute(parameter))
            {
                return;
            }

            executing = true;
            RaiseCanExecuteChanged();
            try
            {
                await execute();
            }
            finally
            {
                executing = false;
                RaiseCanExecuteChanged();
            }
        }

        public void RaiseCanExecuteChanged() => CanExecuteChanged?.Invoke(this, EventArgs.Empty);
    }
}
