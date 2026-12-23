namespace K87SPanel.Core;

public enum KeyboardAction
{
    None,
    TurnOff,
    Restore,
}

/// <summary>
/// Pure decision table for "screen state → keyboard state". Kept free of device I/O so
/// the edge cases (game mode, pause, quick off/on, restart with a pending restore) are
/// unit-testable without a keyboard.
/// </summary>
public sealed class KeyboardSyncPolicy
{
    public bool Enabled { get; set; } = true;
    public bool GameMode { get; set; }
    public bool Paused { get; set; }

    /// <summary>True when this app turned the keyboard off and has not restored it.</summary>
    public bool OffPending { get; private set; }

    public void SeedPending(bool pending) => OffPending = pending;

    public KeyboardAction OnScreenOff()
    {
        if (!Enabled || GameMode || Paused) return KeyboardAction.None;
        if (OffPending) return KeyboardAction.None;
        OffPending = true;
        return KeyboardAction.TurnOff;
    }

    public KeyboardAction OnScreenOn()
    {
        if (!OffPending) return KeyboardAction.None;
        OffPending = false;
        return Enabled ? KeyboardAction.Restore : KeyboardAction.None;
    }

    /// <summary>Entering game mode must not leave the keyboard dark for the session.</summary>
    public KeyboardAction OnGameModeEntered()
    {
        GameMode = true;
        if (!OffPending) return KeyboardAction.None;
        OffPending = false;
        return KeyboardAction.Restore;
    }

    public void OnGameModeLeft()
    {
        GameMode = false;
    }

    public void MarkRestored() => OffPending = false;
    public void ClearPending() => OffPending = false;
    public void MarkFailed() => OffPending = true;
}

public enum KeepAwakeAction
{
    Hold,
    Release,
}

/// <summary>
/// Pure decision table for "someone is at the desk → keep the display awake".
///
/// Inputs are plain booleans so the edge cases (game mode, pause, stale presence data, screen
/// already off) are unit-testable without touching the power manager. The policy never wakes a
/// display that is already off — it only stops the idle timeout from firing.
/// </summary>
public sealed class KeepAwakePolicy
{
    public bool Enabled { get; set; } = true;

    /// <summary>Game mode releases the request (no intervention while a game owns the box).</summary>
    public bool SuppressInGameMode { get; set; } = true;

    /// <summary>How old the last <c>#H</c> may be before presence counts as unknown.</summary>
    public TimeSpan StaleAfter { get; set; } = TimeSpan.FromSeconds(15);

    /// <summary>
    /// 人在信号短暂抖动（实测 1–3 s）时不立刻放手：已到点的空闲超时会正好趁这个空隙把屏关掉。
    /// </summary>
    public TimeSpan HoldGrace { get; set; } = TimeSpan.FromSeconds(10);

    public KeepAwakeAction Decide(bool? present, TimeSpan presenceAge, TimeSpan absenceFor,
        bool displayStateKnown, bool displayOn, bool paused, bool gameActive)
    {
        // 1) explicit off switches and "don't intervene" states win over everything else
        if (!Enabled || paused) return KeepAwakeAction.Release;
        if (gameActive && SuppressInGameMode) return KeepAwakeAction.Release;

        // 2) a display that is already off is not ours to light up (software wake is proven
        //    unreliable on this machine); holding a request there would just fight the system.
        //    Unknown state is treated as "on": before the first power notification the default
        //    is on, and the request cannot wake anything anyway.
        if (displayStateKnown && !displayOn) return KeepAwakeAction.Release;

        // 3) no fresh presence report = treat as unknown, not as present
        if (present is null || presenceAge > StaleAfter) return KeepAwakeAction.Release;

        if (present.Value) return KeepAwakeAction.Hold;

        // 4) "present" just went false: hold through the grace window so a sensor glitch does
        //    not hand a nearly-expired idle timeout the chance to blank the screen.
        return absenceFor < HoldGrace ? KeepAwakeAction.Hold : KeepAwakeAction.Release;
    }
}

public sealed class PanelStatus
{
    public bool ServiceHealthy { get; init; }
    public bool KeyboardConnected { get; init; }
    public bool PanelConnected { get; init; }
    public string? PanelPort { get; init; }
    public string? PanelError { get; init; }

    public bool? Present { get; init; }
    public DateTimeOffset? PresenceAt { get; init; }
    public bool ScreenOff { get; init; }
    /// <summary>熄灭原因（#H 第 4 字段）：0 亮 / 1 B6 手动 / 2 自动无人 / 3 PC 熄屏。</summary>
    public int ScreenOffCause { get; init; }
    public bool AutoOn { get; init; }
    public DateTimeOffset? LastHealthAt { get; init; }

    /// <summary>Windows 显示状态是否已经收到过电源通知（否则 MonitorOn 只是默认值）。</summary>
    public bool DisplayKnown { get; init; }
    public bool DisplayOn { get; init; } = true;

    /// <summary>有人时正在阻止空闲熄屏（持有 Windows 显示请求）。</summary>
    public bool KeepAwakeHeld { get; init; }
    public string? KeepAwakeReason { get; init; }

    public bool LhmOnline { get; init; }
    public TimeSpan LhmAge { get; init; }
    public string? LhmError { get; init; }

    public GameState GameState { get; init; }
    public string? ActiveGame { get; init; }
    public bool Paused { get; init; }
    public bool KeyboardOffPending { get; init; }
    public string ModeText { get; init; } = "";
    public string? KeyboardError { get; init; }
}

/// <summary>
/// Wires the panel link, display power, keyboard service, audio and game detector
/// together. The UI observes <see cref="Status"/> and calls the few explicit actions.
/// </summary>
public sealed class PanelController : IAsyncDisposable
{
    private readonly ConfigStore _config;
    private readonly PanelLink _panel;
    private readonly KeyboardClient _keyboard;
    private readonly AudioService _audio;
    private readonly DisplayPower _display;
    private readonly LhmClient _lhm;
    private readonly GameDetector _games;
    private readonly KeyboardSyncPolicy _sync = new();
    private readonly KeepAwakePolicy _keepAwakePolicy = new();
    private readonly DisplayKeepAwake _keepAwake = new();
    private readonly SemaphoreSlim _screenGate = new(1, 1);
    private readonly SemaphoreSlim _keyboardGate = new(1, 1);
    private readonly AppState _state;
    private readonly object _statusGate = new();

    private DateTimeOffset? _presenceAt;
    private bool? _present;
    private bool _screenOff;
    private int _screenOffCause;
    private bool _autoOn = true;
    private DateTimeOffset? _lastHealthAt;
    private bool _serviceHealthy;
    private bool _keyboardConnected;
    private string? _keyboardError;
    private bool _lhmOnline;
    private bool _paused;
    private bool _displayOffRequested;
    private bool _gameModeActive;
    private bool _keyboardOnline;
    private DateTimeOffset _lastConnectPresetAt;
    private DateTimeOffset _lastRestoreAttemptAt;
    private DateTimeOffset? _pendingHidOffAt;
    private string _pendingHidOffReason = "";
    private DateTimeOffset? _lastPresentTrueAt;
    private string? _keepAwakeReason;
    private int _tick;
    private CancellationTokenSource? _cts;
    private Task? _loop;

    public PanelLink Panel => _panel;
    public GameDetector Games => _games;
    public LhmClient Lhm => _lhm;
    public AudioService Audio => _audio;
    public DisplayPower Display => _display;
    public KeyboardClient Keyboard => _keyboard;
    public ConfigStore Config => _config;

    public event Action? StatusChanged;

    public PanelController(ConfigStore config, PanelLink panel, KeyboardClient keyboard, AudioService audio,
        DisplayPower display, LhmClient lhm, GameDetector games, AppState state)
    {
        _config = config;
        _panel = panel;
        _keyboard = keyboard;
        _audio = audio;
        _display = display;
        _lhm = lhm;
        _games = games;
        _state = state;

        _panel.MessageReceived += OnPanelMessage;
        _panel.ConnectionChanged += OnPanelConnection;
        _display.DisplayStateChanged += OnDisplayState;
        _display.SystemSuspending += OnSuspend;
        _display.SystemResumed += OnResume;
        _games.Changed += OnGameStateChanged;
        _lhm.FrameArrived += OnPerfFrame;
    }

    public async Task StartAsync(CancellationToken token = default)
    {
        _sync.Enabled = _config.Config.Keyboard.SyncScreen;
        _sync.SeedPending(_state.KeyboardOffPending);
        _paused = _config.Config.Paused;
        _keepAwakePolicy.Enabled = _config.Config.KeepAwakeEnabled;
        _keepAwakePolicy.SuppressInGameMode = _config.Config.GameMode.SuppressKeepAwake;
        _games.Paused = _paused;
        _games.EnableDelaySeconds = _config.Config.GameMode.EnableDelaySeconds;
        _games.DisableDelaySeconds = _config.Config.GameMode.DisableDelaySeconds;

        _cts = new CancellationTokenSource();
        _lhm.Start();
        _panel.Start(_config.Config.PanelPort);

        _serviceHealthy = await _keyboard.EnsureServiceAsync(_config.Config, token).ConfigureAwait(false);
        _keyboardConnected = _serviceHealthy && await _keyboard.IsDeviceConnectedAsync(token).ConfigureAwait(false);
        if (_serviceHealthy)
        {
            // The screen may already be on after a restart that left the keyboard dark.
            if (_sync.OffPending && _display.MonitorOn)
                await RestoreKeyboardAsync("启动恢复").ConfigureAwait(false);
        }
        else
        {
            _keyboardError = "键盘服务不可用";
        }

        _loop = Task.Run(() => LoopAsync(_cts.Token));
        RaiseStatus();
    }

    private async Task LoopAsync(CancellationToken token)
    {
        while (!token.IsCancellationRequested)
        {
            try
            {
                await Task.Delay(1000, token).ConfigureAwait(false);
                await PollAsync(++_tick).ConfigureAwait(false);
            }
            catch (OperationCanceledException)
            {
                return;
            }
            catch (Exception ex)
            {
                Log.Error("panel", $"状态轮询异常：{ex.Message}");
            }
        }
    }

    private async Task PollAsync(int tick)
    {
        // Process enumeration with full paths is not free; 2 s is plenty for a 3 s enable delay.
        if (tick % 2 == 0) _games.Tick();

        if (tick % 2 == 0 || !_serviceHealthy)
            _serviceHealthy = await _keyboard.HealthAsync().ConfigureAwait(false);
        if (_serviceHealthy)
        {
            _keyboardError = null;
            if (tick % 5 == 0)
                _keyboardConnected = await _keyboard.IsDeviceConnectedAsync().ConfigureAwait(false);
        }
        else
        {
            _keyboardError = "键盘服务不可用";
            _keyboardConnected = false;
        }

        _lhmOnline = _lhm.LastSuccess is { } last && DateTimeOffset.Now - last < TimeSpan.FromSeconds(8);
        CheckConnectPreset();
        CheckPendingHidOff();
        CheckPendingRestore();
        UpdateKeepAwake();
        RaiseStatus();
    }

    /// <summary>
    /// A screen-off attempt can land while the keyboard is already gone from USB (Modern
    /// Standby suspends it). The write fails and the pending flag stays set; once the
    /// device is back, restore it instead of waiting for another screen edge.
    /// </summary>
    /// <summary>
    /// After a screen-off request, do not send keyboard HID immediately: the USB stack and
    /// Modern Standby transition are still settling. If the screen returns before the delay
    /// expires, cancel the write entirely.
    /// </summary>
    private void CheckPendingHidOff()
    {
        if (_pendingHidOffAt is not { } due) return;
        if (DateTimeOffset.Now < due) return;

        var reason = _pendingHidOffReason;
        _pendingHidOffAt = null;
        if (_display.MonitorOn)
        {
            Log.Info("policy", "冷却结束时屏幕已亮，取消键盘熄灭写入");
            return;
        }
        if (_paused)
        {
            Log.Info("policy", "暂停自动化，取消键盘熄灭写入");
            return;
        }
        if (!_serviceHealthy || !_keyboardConnected)
        {
            Log.Info("policy", "键盘已随屏幕挂起，跳过熄灭写入（恢复时由连接预设补写）");
            return;
        }

        var action = _sync.OnScreenOff();
        if (action == KeyboardAction.TurnOff)
        {
            Log.Info("policy", $"{reason} -> 冷却结束，关闭键盘背光");
            _ = TurnOffKeyboardAsync(reason);
        }
    }

    private void CheckPendingRestore()
    {
        if (!_sync.OffPending || _paused) return;
        if (!_serviceHealthy || !_keyboardConnected) return;
        if (!_display.MonitorOn) return;
        if (DateTimeOffset.Now - _lastRestoreAttemptAt < TimeSpan.FromSeconds(15)) return;
        _lastRestoreAttemptAt = DateTimeOffset.Now;
        Log.Info("keyboard", "屏幕已亮但键盘仍是关闭状态，重试恢复");
        _ = RestoreKeyboardAsync("定时重试");
    }

    // ----------------------------------------------------------- keep awake

    /// <summary>
    /// Someone is at the desk → hold a Windows display request so the idle timeout does not
    /// blank the screen. Driven only by the firmware's debounced presence (<c>#H</c>); no
    /// input polling, no hooks, no injected HID. Game mode / pause / a display that is already
    /// off all release it.
    /// </summary>
    private void UpdateKeepAwake()
    {
        var now = DateTimeOffset.Now;
        if (_present == true) _lastPresentTrueAt = now;
        var age = _lastHealthAt is { } at ? now - at : TimeSpan.MaxValue;
        var absence = _lastPresentTrueAt is { } seen ? now - seen : TimeSpan.MaxValue;
        var action = _keepAwakePolicy.Decide(_present, age, absence, _display.StateKnown,
            _display.MonitorOn, _paused, _games.State == GameState.Active);

        if (action == KeepAwakeAction.Hold)
        {
            _keepAwakeReason = "有人，保持亮屏中";
            if (_keepAwake.Held) return;
            if (!_keepAwake.Acquire())
            {
                _keepAwakeReason = "持有显示请求失败";
                Log.Warn("keepawake", $"持有显示请求失败：{_keepAwake.LastError}");
                return;
            }
            Log.Info("keepawake", "有人：持有显示请求，阻止 Windows 空闲熄屏");
            return;
        }

        var reason = KeepAwakeReason(age);
        _keepAwakeReason = reason;
        if (_keepAwake.Held) ReleaseKeepAwake(reason);
    }

    private void ReleaseKeepAwake(string reason)
    {
        if (!_keepAwake.Held) return;
        _keepAwake.Release();
        Log.Info("keepawake", $"释放显示请求（{reason}）");
    }

    private string KeepAwakeReason(TimeSpan age)
    {
        if (!_config.Config.KeepAwakeEnabled) return "开关已关闭";
        if (_paused) return "已暂停";
        if (_games.State == GameState.Active) return "游戏模式";
        if (_display.StateKnown && !_display.MonitorOn) return "显示器已熄灭";
        if (_present is null) return "没有人在状态";
        if (age > _keepAwakePolicy.StaleAfter) return $"人在数据过期（{age.TotalSeconds:F0} s）";
        return "无人";
    }

    /// <summary>
    /// The keyboard boots into its own stored profile; after a power cycle that is not
    /// the user's common mode. On every false→true device transition, write the preset once.
    /// </summary>
    private void CheckConnectPreset()
    {
        var online = _serviceHealthy && _keyboardConnected;
        if (!online)
        {
            _keyboardOnline = false;
            return;
        }
        if (_keyboardOnline) return;
        _keyboardOnline = true;

        if (!_config.Config.Keyboard.ApplyPresetOnConnect || _paused) return;
        if (_sync.OffPending)
        {
            // The keyboard disappeared before the screen-on restore could reach it.
            // Do not run the off→preset show; just bring the lights back.
            if (_display.MonitorOn)
            {
                _lastRestoreAttemptAt = DateTimeOffset.Now;
                Log.Info("keyboard", "键盘重新连接，补写常用预设");
                _ = RestoreKeyboardAsync("键盘重新连接");
            }
            return;
        }
        if (_config.Config.GameMode.SuppressKeyboard && _games.State == GameState.Active)
        {
            Log.Info("keyboard", "键盘已连接，但游戏模式抑制写入，跳过常用预设");
            return;
        }
        if (DateTimeOffset.Now - _lastConnectPresetAt < TimeSpan.FromSeconds(5)) return;
        _ = ApplyConnectPresetAsync();
    }

    private async Task ApplyConnectPresetAsync()
    {
        await _keyboardGate.WaitAsync().ConfigureAwait(false);
        try
        {
            // The keyboard comes up with its own boot profile. Close both zones first (single
            // verified packet), give the firmware 0.5 s, then write the user's common mode so
            // the transition does not leave a mixed effect/colour state.
            var off = await _keyboard.PresetAsync("off").ConfigureAwait(false);
            if (off.Ok)
            {
                Log.Info("keyboard", "键盘连接：先关闭背光与指示灯");
                await Task.Delay(500).ConfigureAwait(false);
            }
            else
            {
                Log.Warn("keyboard", $"键盘连接后关闭灯光失败：{off.Code} {off.Message}");
            }

            if (_sync.OffPending || _paused)
            {
                Log.Info("keyboard", "键盘连接：屏幕处于熄灭流程，跳过常用预设");
                return;
            }

            var result = await _keyboard.ApplyPresetAsync(_config.Config.Keyboard.RestorePreset).ConfigureAwait(false);
            if (result.Ok)
            {
                _lastConnectPresetAt = DateTimeOffset.Now;
                Log.Info("keyboard", "键盘已连接，写入常用预设");
            }
            else
            {
                Log.Warn("keyboard", $"键盘连接后写预设失败：{result.Code} {result.Message}");
            }
        }
        finally
        {
            _keyboardGate.Release();
        }
        RaiseStatus();
    }

    // ------------------------------------------------------------- panel events

    private void OnPerfFrame(LhmFrame frame)
    {
        // Perf frames are read-only for the keyboard/HID path, so they keep flowing in game mode.
        if (_panel.Connected) _panel.Send(frame.Sample.ToFrame());
    }

    private void OnPanelConnection(bool connected)
    {
        if (connected)
        {
            // The delay lives in the firmware; push the current preference on every connect.
            _panel.Send(PanelProtocol.PresenceDelayLine(_config.Config.PresenceOffSeconds * 1000));
            _panel.Send(PanelProtocol.GameModeLine(_games.State == GameState.Active));
            _panel.Send(_audio.SnapshotLine());
            // 熄屏时面板串口掉线/板子复位：重连后补一次显示状态，否则面板会一直亮着。
            // 只在真的收到过电源通知后才推（启动时的 MonitorOn 只是默认值）。
            if (_display.StateKnown)
                _panel.Send(PanelProtocol.DisplayStateLine(_display.MonitorOn));
        }
        RaiseStatus();
    }

    private void OnPanelMessage(McuMessage message)
    {
        try
        {
            switch (message)
            {
                case StateRequest:
                    _panel.Send(_audio.SnapshotLine());
                    break;

                case VolumeCommand volume:
                {
                    _audio.SetRenderVolume(volume.Volume);
                    var state = _audio.GetRenderVolume();
                    _panel.Send(PanelProtocol.VolumeLine(state.Volume, state.Mute));
                    break;
                }

                case SpeakerMuteCommand mute:
                {
                    _audio.SetRenderMute(mute.Mute);
                    var state = _audio.GetRenderVolume();
                    _panel.Send(PanelProtocol.VolumeLine(state.Volume, state.Mute));
                    break;
                }

                case MicMuteCommand mic:
                {
                    _audio.SetAllCaptureMute(mic.Mute);
                    var state = _audio.GetMicState();
                    _panel.Send(PanelProtocol.MicLine(state.AllMuted, state.Muted));
                    break;
                }

                case DeviceStepCommand step:
                {
                    try
                    {
                        var (index, count, device) = _audio.StepDevice(step.Steps);
                        // Acknowledge first: switching all three roles can exceed the 500 ms echo window.
                        _panel.Send(PanelProtocol.DeviceLine(index, count, device.Short));
                        _audio.SetDefaultEndpoint(device.Id);
                        var state = _audio.GetRenderVolume();
                        _panel.Send(PanelProtocol.VolumeLine(state.Volume, state.Mute));
                        Log.Info("audio", $"输出设备 -> {device.Name} ({device.Short})");
                    }
                    catch (Exception ex)
                    {
                        Log.Error("audio", $"切换输出设备失败：{ex.Message}");
                        _panel.Send(PanelProtocol.ErrorLine("D", 2));
                    }
                    break;
                }

                case ScreenCommand screen:
                    _ = HandleScreenCommandAsync(screen.On);
                    break;

                case HealthReport health:
                    _present = health.Present;
                    _presenceAt = DateTimeOffset.Now;
                    _lastHealthAt = DateTimeOffset.Now;
                    _screenOff = health.ScreenOff;
                    _screenOffCause = health.Cause;
                    _autoOn = health.AutoOn;
                    RaiseStatus();
                    break;
            }
        }
        catch (Exception ex)
        {
            Log.Error("panel", $"处理 MCU 消息失败：{ex.Message}");
            _panel.Send(PanelProtocol.ErrorLine("?", 2));
        }
    }

    private async Task HandleScreenCommandAsync(bool on)
    {
        await _screenGate.WaitAsync().ConfigureAwait(false);
        try
        {
            if (_games.State == GameState.Active)
                Log.Info("policy", $"游戏模式收到 #S,{(on ? 1 : 0)}（视为手动按钮）");

            if (on)
            {
                _displayOffRequested = false;
                _display.SetMonitor(true);
                await HandleScreenOnAsync("面板 #S,1").ConfigureAwait(false);
            }
            else
            {
                _displayOffRequested = true;
                // 先放开"保持亮屏"请求，否则它会和显式关屏互相拉扯（见 docs 的 G1b 实验）。
                ReleaseKeepAwake("面板 #S,0 要求关屏");
                _display.SetMonitor(false);
                await HandleScreenOffAsync("面板 #S,0").ConfigureAwait(false);
            }
        }
        finally
        {
            _screenGate.Release();
        }
    }

    // ----------------------------------------------------------- display events

    private void OnDisplayState(bool on)
    {
        _ = Task.Run(async () =>
        {
            await _screenGate.WaitAsync().ConfigureAwait(false);
            try
            {
                if (on)
                {
                    if (_displayOffRequested)
                    {
                        // The MCU asked for the display off; tell it the user woke it so the
                        // panel leaves its screen-off state without a reverse #S,1.
                        _displayOffRequested = false;
                        _panel.Send(PanelProtocol.WakeReportLine(true));
                    }
                    // 状态行（幂等）：面板据此解除"PC 熄屏"黑屏，旧固件会把它当未知行忽略。
                    _panel.Send(PanelProtocol.DisplayStateLine(true));
                    await HandleScreenOnAsync("系统显示状态 on").ConfigureAwait(false);
                }
                else
                {
                    // 先让面板跟着黑（这条不经过键盘/冷却，立刻下发），再走键盘的既有路径。
                    ReleaseKeepAwake("显示器已熄灭");
                    _panel.Send(PanelProtocol.DisplayStateLine(false));
                    await HandleScreenOffAsync("系统显示状态 off").ConfigureAwait(false);
                }
            }
            finally
            {
                _screenGate.Release();
            }
        });
    }

    private async Task HandleScreenOffAsync(string reason)
    {
        var delay = Math.Clamp(_config.Config.Keyboard.ScreenOffHidDelaySeconds, 0, 30);
        if (delay > 0)
        {
            if (_pendingHidOffAt is null)
            {
                _pendingHidOffAt = DateTimeOffset.Now.AddSeconds(delay);
                _pendingHidOffReason = reason;
                Log.Info("policy", $"{reason} -> {delay} 秒后再写键盘熄灭（HID 冷却）");
            }
            return;
        }

        var action = _sync.OnScreenOff();
        if (action == KeyboardAction.TurnOff)
        {
            Log.Info("policy", $"{reason} -> 关闭键盘背光");
            await TurnOffKeyboardAsync(reason).ConfigureAwait(false);
        }
        RaiseStatus();
    }

    private async Task HandleScreenOnAsync(string reason)
    {
        if (_pendingHidOffAt is not null)
        {
            _pendingHidOffAt = null;
            Log.Info("policy", $"{reason} -> 冷却期内恢复，取消键盘熄灭写入");
            RaiseStatus();
            return;
        }

        var action = _sync.OnScreenOn();
        if (action == KeyboardAction.Restore)
        {
            Log.Info("policy", $"{reason} -> 恢复键盘预设");
            await RestoreKeyboardAsync(reason).ConfigureAwait(false);
        }
        RaiseStatus();
    }

    private void OnSuspend()
    {
        _ = Task.Run(async () =>
        {
            if (!_config.Config.GameMode.SuppressKeyboard || _games.State != GameState.Active)
                await TurnOffKeyboardAsync("系统睡眠").ConfigureAwait(false);
        });
    }

    private void OnResume()
    {
        _ = Task.Run(async () =>
        {
            if (_sync.OffPending) await RestoreKeyboardAsync("系统唤醒").ConfigureAwait(false);
        });
    }

    // --------------------------------------------------------------- game mode

    private void OnGameStateChanged()
    {
        var active = _games.State == GameState.Active;
        if (_gameModeActive != active)
        {
            _gameModeActive = active;
            _panel.Send(PanelProtocol.GameModeLine(active));

            if (active)
            {
                var action = _sync.OnGameModeEntered();
                Log.Info("game", $"进入游戏模式：{_games.ActiveGame?.Name ?? "未知"}（抑制 HID/息屏/键盘写入）");
                if (!_display.MonitorOn)
                {
                    _display.SetMonitor(true);
                    _panel.Send(PanelProtocol.WakeReportLine(true));
                }
                if (action == KeyboardAction.Restore)
                    _ = RestoreKeyboardAsync("进入游戏");
            }
            else
            {
                _sync.OnGameModeLeft();
                Log.Info("game", "退出游戏模式");
            }
        }
        RaiseStatus();
    }

    // ---------------------------------------------------------------- keyboard

    private async Task<bool> TurnOffKeyboardAsync(string reason)
    {
        if (_config.Config.GameMode.SuppressKeyboard && _games.State == GameState.Active)
        {
            Log.Info("policy", $"{reason}: 游戏模式抑制键盘写入");
            _sync.MarkFailed();
            return false;
        }

        await _keyboardGate.WaitAsync().ConfigureAwait(false);
        try
        {
            for (var attempt = 1; attempt <= 3; attempt++)
            {
                var result = await _keyboard.SwitchAsync(false).ConfigureAwait(false);
                if (result.Ok)
                {
                    _state.KeyboardOffPending = true;
                    _state.KeyboardOffAt = DateTimeOffset.Now;
                    SaveState();
                    _sync.SeedPending(true);
                    Log.Info("keyboard", $"键盘已熄灭（{reason}）");
                    RaiseStatus();
                    return true;
                }
                Log.Warn("keyboard", $"熄灭键盘失败（第 {attempt} 次）：{result.Code} {result.Message}");
                await Task.Delay(1500).ConfigureAwait(false);
            }
            _keyboardError = "键盘熄灭失败";
            _sync.ClearPending();
            RaiseStatus();
            return false;
        }
        finally
        {
            _keyboardGate.Release();
        }
    }

    private async Task<bool> RestoreKeyboardAsync(string reason)
    {
        if (_config.Config.GameMode.SuppressKeyboard && _games.State == GameState.Active)
        {
            Log.Info("policy", $"{reason}: 游戏模式抑制键盘写入");
            return false;
        }

        await _keyboardGate.WaitAsync().ConfigureAwait(false);
        try
        {
            for (var attempt = 1; attempt <= 3; attempt++)
            {
                var result = await _keyboard.ApplyPresetAsync(_config.Config.Keyboard.RestorePreset).ConfigureAwait(false);
                if (result.Ok)
                {
                    _state.KeyboardOffPending = false;
                    SaveState();
                    _sync.MarkRestored();
                    Log.Info("keyboard", $"键盘已恢复预设（{reason}）");
                    RaiseStatus();
                    return true;
                }
                Log.Warn("keyboard", $"恢复键盘失败（第 {attempt} 次）：{result.Code} {result.Message}");
                await Task.Delay(1500).ConfigureAwait(false);
            }
            _keyboardError = "键盘恢复失败";
            _sync.MarkFailed();
            RaiseStatus();
            return false;
        }
        finally
        {
            _keyboardGate.Release();
        }
    }

    // ----------------------------------------------------------------- public

    public void SetPresenceDelay(int seconds)
    {
        _config.Config.PresenceOffSeconds = Math.Clamp(seconds, 1, 600);
        _config.Save();
        _panel.Send(PanelProtocol.PresenceDelayLine(_config.Config.PresenceOffSeconds * 1000));
        RaiseStatus();
    }

    public void SendAudioSnapshot()
    {
        if (_panel.Connected) _panel.Send(_audio.SnapshotLine());
    }

    public async Task RestartPanelAsync(string? port)
    {
        _config.Config.PanelPort = string.IsNullOrWhiteSpace(port) ? null : port;
        _config.Save();
        await _panel.StopAsync().ConfigureAwait(false);
        _panel.Start(_config.Config.PanelPort);
        RaiseStatus();
    }

    public void SetPaused(bool paused)
    {
        _paused = paused;
        _config.Config.Paused = paused;
        _config.Save();
        _games.Paused = paused;
        if (paused)
        {
            _games.Reset();
            _panel.Send(PanelProtocol.GameModeLine(false));
        }
        _keepAwakePolicy.Enabled = _config.Config.KeepAwakeEnabled;
        UpdateKeepAwake();
        RaiseStatus();
    }

    public void SetSyncEnabled(bool enabled)
    {
        _config.Config.Keyboard.SyncScreen = enabled;
        _sync.Enabled = enabled;
        if (!enabled && _sync.OffPending)
            _ = RestoreKeyboardAsync("关闭键盘联动");
        _config.Save();
        RaiseStatus();
    }

    /// <summary>Toggle "keep the display awake while someone is present" and apply it now.</summary>
    public void SetKeepAwakeEnabled(bool enabled)
    {
        _config.Config.KeepAwakeEnabled = enabled;
        _keepAwakePolicy.Enabled = enabled;
        _config.Save();
        UpdateKeepAwake();
        RaiseStatus();
    }

    public async Task TestScreenOffAsync()
    {
        ReleaseKeepAwake("手动测试关屏");
        _display.SetMonitor(false);
        await HandleScreenOffAsync("手动测试").ConfigureAwait(false);
    }

    public async Task TestScreenOnAsync()
    {
        _display.SetMonitor(true);
        await HandleScreenOnAsync("手动测试").ConfigureAwait(false);
    }

    /// <summary>Manual restore from the tray menu; ignores pause/game suppression.</summary>
    public async Task<ServiceResult> RestoreKeyboardManualAsync()
    {
        await _keyboardGate.WaitAsync().ConfigureAwait(false);
        try
        {
            var result = await _keyboard.ApplyPresetAsync(_config.Config.Keyboard.RestorePreset).ConfigureAwait(false);
            if (result.Ok)
            {
                _state.KeyboardOffPending = false;
                SaveState();
                _sync.MarkRestored();
                _lastRestoreAttemptAt = DateTimeOffset.Now;
                Log.Info("keyboard", "手动写入常用灯光");
            }
            else
            {
                Log.Warn("keyboard", $"手动写灯失败：{result.Code} {result.Message}");
            }
            RaiseStatus();
            return result;
        }
        finally
        {
            _keyboardGate.Release();
        }
    }

    public PanelStatus Status()    {
        lock (_statusGate)
        {
            var gameMode = _config.Config.GameMode;
            var mode = _paused
                ? "已暂停"
                : _games.State switch
                {
                    GameState.Active => $"游戏中：{_games.ActiveGame?.Name ?? "未知"}",
                    GameState.PendingEnable => $"等待进入游戏：{_games.ActiveGame?.Name ?? ""}",
                    GameState.PendingDisable => $"等待退出游戏：{_games.ActiveGame?.Name ?? ""}",
                    _ => "空闲",
                };

            return new PanelStatus
            {
                ServiceHealthy = _serviceHealthy,
                KeyboardConnected = _keyboardConnected,
                PanelConnected = _panel.Connected,
                PanelPort = _panel.PortName,
                PanelError = _panel.LastError,
                Present = _present,
                PresenceAt = _presenceAt,
                ScreenOff = _screenOff,
                ScreenOffCause = _screenOffCause,
                AutoOn = _autoOn,
                LastHealthAt = _lastHealthAt,
                DisplayKnown = _display.StateKnown,
                DisplayOn = _display.MonitorOn,
                KeepAwakeHeld = _keepAwake.Held,
                KeepAwakeReason = _keepAwakeReason,
                LhmOnline = _lhmOnline,
                LhmAge = _lhm.DataAge,
                LhmError = _lhm.LastError,
                GameState = _games.State,
                ActiveGame = _games.ActiveGame?.Name,
                Paused = _paused,
                KeyboardOffPending = _sync.OffPending,
                ModeText = mode,
                KeyboardError = _keyboardError,
            };
        }
    }

    private void SaveState()
    {
        _state.LastExit = DateTimeOffset.Now;
        try { _state.Save(AppPaths.StateFile); } catch (Exception ex) { Log.Warn("state", ex.Message); }
    }

    private void RaiseStatus()
    {
        try { StatusChanged?.Invoke(); } catch { /* listener fault */ }
    }

    public async ValueTask DisposeAsync()
    {
        _cts?.Cancel();
        if (_loop is not null)
        {
            try { await _loop.ConfigureAwait(false); } catch { /* cancelled */ }
        }
        await _panel.StopAsync().ConfigureAwait(false);
        await _lhm.StopAsync().ConfigureAwait(false);
        SaveState();
        _panel.Dispose();
        _display.Dispose();
        _keepAwake.Dispose();
        _lhm.Dispose();
        _keyboard.Dispose();
        _screenGate.Dispose();
        _keyboardGate.Dispose();
        _cts?.Dispose();
    }
}
