using System.ComponentModel;
using System.Text.Json;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using K87SPanel.Core;

namespace K87SPanel.Views;

public sealed record Choice(string Label, int? Value)
{
    public override string ToString() => Label;
}

public sealed class ShortNameRow : INotifyPropertyChanged
{
    private string _short;
    public string EndpointId { get; }
    public string Name { get; }

    public ShortNameRow(string endpointId, string name, string shortName)
    {
        EndpointId = endpointId;
        Name = name;
        _short = shortName;
    }

    public string Short
    {
        get => _short;
        set
        {
            if (_short == value) return;
            _short = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Short)));
        }
    }

    public event PropertyChangedEventHandler? PropertyChanged;
}

public partial class SettingsPage : UserControl, IRefreshable
{
    private readonly DispatcherTimer _presenceDebounce;
    private bool _ready;
    private List<string> _ports = new();

    public SettingsPage()
    {
        InitializeComponent();
        _presenceDebounce = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(500) };
        _presenceDebounce.Tick += (_, _) =>
        {
            _presenceDebounce.Stop();
            if (!_ready) return;
            App.Controller.SetPresenceDelay((int)Math.Round(PresenceSlider.Value));
            PageStatus.Text = $"无人延时已设为 {(int)Math.Round(PresenceSlider.Value)} 秒";
        };

        Load();
    }

    private void Load()
    {
        _ready = false;
        var config = App.Config;

        PresenceSlider.Value = config.PresenceOffSeconds;
        PresenceValue.Text = $"{config.PresenceOffSeconds} s";

        SyncSwitch.IsChecked = config.Keyboard.SyncScreen;
        KeepAwakeSwitch.IsChecked = config.KeepAwakeEnabled;
        ConnectPresetSwitch.IsChecked = config.Keyboard.ApplyPresetOnConnect;
        ScreenOffDelayBox.Text = config.Keyboard.ScreenOffHidDelaySeconds.ToString();
        var preset = config.Keyboard.RestorePreset;

        MainEffectCombo.ItemsSource = new List<Choice>
        {
            new("不指定", null),
        }.Concat(Enumerable.Range(0, 23).Select(i => new Choice($"light-{i}", i))).ToList();
        MainEffectCombo.SelectedIndex = IndexOf(MainEffectCombo, preset.MainEffect);

        SideEffectCombo.ItemsSource = new List<Choice>
        {
            new("不指定", null),
            new("流动", 0),
            new("霓虹", 1),
            new("常亮", 2),
            new("呼吸", 3),
            new("关闭", 4),
        };
        SideEffectCombo.SelectedIndex = IndexOf(SideEffectCombo, preset.SideEffect);

        MainDirectionCombo.ItemsSource = new List<Choice>
        {
            new("不指定", null),
            new("正向", 0),
            new("反向", 1),
        };
        MainDirectionCombo.SelectedIndex = IndexOf(MainDirectionCombo, preset.MainDirection);

        MainBrightnessSlider.Value = preset.MainBrightness ?? 100;
        SideBrightnessSlider.Value = preset.SideBrightness ?? 100;
        MainSpeedSlider.Value = preset.MainSpeed ?? 2;
        SideSpeedSlider.Value = preset.SideSpeed ?? 4;
        MainColorBox.Text = preset.MainColor ?? "";

        SuppressKeyboardSwitch.IsChecked = config.GameMode.SuppressKeyboard;
        SuppressDpmsSwitch.IsChecked = config.GameMode.SuppressDpms;
        SuppressHidSwitch.IsChecked = config.GameMode.SuppressHid;
        KeepPanelSwitch.IsChecked = config.GameMode.KeepPanelOn;
        SuppressKeepAwakeSwitch.IsChecked = config.GameMode.SuppressKeepAwake;
        EnableDelayBox.Text = config.GameMode.EnableDelaySeconds.ToString();
        DisableDelayBox.Text = config.GameMode.DisableDelaySeconds.ToString();

        AutostartSwitch.IsChecked = AutoStart.IsEnabled();
        config.Autostart = AutostartSwitch.IsChecked == true;
        LaunchMinimizedSwitch.IsChecked = config.LaunchMinimized;

        ServiceScriptBox.Text = config.ServiceScript ?? "";
        PythonPathBox.Text = config.PythonPath ?? "";
        ServiceScriptBox.Tag = "自动：" + (KeyboardClient.ResolveServiceScript(config) ?? "未找到 k87s.py");
        PythonPathBox.Tag = "自动：" + (KeyboardClient.ResolvePython(config) ?? "未找到 pythonw / python");

        RefreshPorts();
        RefreshDevices();
        _ready = true;
    }

    public void Refresh()
    {
        var status = App.Controller.Status();
        var keyboard = status.ServiceHealthy
            ? status.KeyboardConnected ? "键盘在线" : "键盘服务在线，设备未连接"
            : "键盘服务离线";
        var panel = status.PanelConnected ? $"面板 {status.PanelPort}" : "面板离线";
        PageStatus.Text = $"{keyboard} · {panel} · {(status.LhmOnline ? "LHM 在线" : "LHM 离线")}";
    }

    private static int IndexOf(ComboBox box, int? value)
    {
        if (box.ItemsSource is not IEnumerable<Choice> choices) return 0;
        var index = 0;
        foreach (var choice in choices)
        {
            if (choice.Value == value) return index;
            index++;
        }
        return 0;
    }

    private static int? SelectedValue(ComboBox box) =>
        (box.SelectedItem as Choice)?.Value;

    // ------------------------------------------------------------------ presence

    private void OnPresenceChanged(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        // XAML sets Minimum/Maximum before the TextBlock that mirrors the value exists.
        if (PresenceValue is null) return;
        PresenceValue.Text = $"{(int)Math.Round(e.NewValue)} s";
        if (!_ready || _presenceDebounce is null) return;
        _presenceDebounce.Stop();
        _presenceDebounce.Start();
    }

    // ------------------------------------------------------------------ keyboard

    private void OnPresetChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        var preset = App.Config.Keyboard.RestorePreset;
        preset.MainEffect = SelectedValue(MainEffectCombo);
        preset.MainBrightness = (int)Math.Round(MainBrightnessSlider.Value);
        preset.MainSpeed = (int)Math.Round(MainSpeedSlider.Value);
        preset.MainDirection = SelectedValue(MainDirectionCombo);
        preset.SideEffect = SelectedValue(SideEffectCombo);
        preset.SideBrightness = (int)Math.Round(SideBrightnessSlider.Value);
        preset.SideSpeed = (int)Math.Round(SideSpeedSlider.Value);
        App.Store.Save();
        PageStatus.Text = "键盘恢复预设已保存";
    }

    private void OnColorChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        var text = MainColorBox.Text.Trim();
        if (text.Length == 0)
        {
            App.Config.Keyboard.RestorePreset.MainColor = null;
            App.Store.Save();
            return;
        }
        if (!System.Text.RegularExpressions.Regex.IsMatch(text, "^#[0-9a-fA-F]{6}$"))
        {
            PageStatus.Text = "颜色格式应为 #rrggbb，已忽略这次输入";
            MainColorBox.Text = App.Config.Keyboard.RestorePreset.MainColor ?? "";
            return;
        }
        App.Config.Keyboard.RestorePreset.MainColor = text.ToLowerInvariant();
        App.Store.Save();
    }

    private void OnSyncChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        App.Controller.SetSyncEnabled(SyncSwitch.IsChecked == true);
        PageStatus.Text = SyncSwitch.IsChecked == true ? "键盘联动已开启" : "键盘联动已关闭";
    }

    private void OnKeepAwakeChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        App.Controller.SetKeepAwakeEnabled(KeepAwakeSwitch.IsChecked == true);
        PageStatus.Text = KeepAwakeSwitch.IsChecked == true
            ? "有人在时不再自动熄屏"
            : "已关闭：交给 Windows 自己的息屏超时";
    }

    private void OnScreenOffDelayChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        var seconds = ParseInt(ScreenOffDelayBox.Text, App.Config.Keyboard.ScreenOffHidDelaySeconds, 0, 30);
        App.Config.Keyboard.ScreenOffHidDelaySeconds = seconds;
        ScreenOffDelayBox.Text = seconds.ToString();
        App.Store.Save();
        PageStatus.Text = seconds == 0 ? "熄屏后立即写键盘" : $"熄屏后 {seconds} 秒再写键盘";
    }

    private void OnConnectPresetChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        App.Config.Keyboard.ApplyPresetOnConnect = ConnectPresetSwitch.IsChecked == true;
        App.Store.Save();
        PageStatus.Text = App.Config.Keyboard.ApplyPresetOnConnect ? "连接键盘时会写入常用预设" : "连接键盘时不再自动写入";
    }

    private async void OnReadKeyboard(object sender, RoutedEventArgs e)
    {
        try
        {
            KeyboardReadStatus.Text = "读取中…";
            var state = await App.Controller.Keyboard.GetAsync("/v1/state");
            if (state is null)
            {
                KeyboardReadStatus.Text = "读不到键盘状态（服务/设备离线）";
                return;
            }
            if (!state.Value.TryGetProperty("lighting", out var lighting))
            {
                KeyboardReadStatus.Text = "响应里没有 lighting";
                return;
            }

            _ready = false;
            var preset = App.Config.Keyboard.RestorePreset;
            if (lighting.TryGetProperty("main", out var main))
            {
                preset.MainEffect = Int(main, "effect") ?? preset.MainEffect;
                preset.MainBrightness = Int(main, "brightness") ?? preset.MainBrightness;
                preset.MainSpeed = Int(main, "speed") ?? preset.MainSpeed;
                preset.MainDirection = Int(main, "direction") ?? preset.MainDirection;
                preset.MainColor = Str(main, "color") ?? preset.MainColor;

                MainEffectCombo.SelectedIndex = IndexOf(MainEffectCombo, preset.MainEffect);
                MainBrightnessSlider.Value = preset.MainBrightness ?? 100;
                MainSpeedSlider.Value = preset.MainSpeed ?? 2;
                MainDirectionCombo.SelectedIndex = IndexOf(MainDirectionCombo, preset.MainDirection);
                MainColorBox.Text = preset.MainColor ?? "";
            }
            if (lighting.TryGetProperty("side", out var side))
            {
                preset.SideEffect = Int(side, "effect") ?? preset.SideEffect;
                preset.SideBrightness = Int(side, "brightness") ?? preset.SideBrightness;
                preset.SideSpeed = Int(side, "speed") ?? preset.SideSpeed;
                SideEffectCombo.SelectedIndex = IndexOf(SideEffectCombo, preset.SideEffect);
                SideBrightnessSlider.Value = preset.SideBrightness ?? 100;
                SideSpeedSlider.Value = preset.SideSpeed ?? 4;
            }
            _ready = true;
            App.Store.Save();
            KeyboardReadStatus.Text = "已从键盘读入";
        }
        catch (Exception ex)
        {
            KeyboardReadStatus.Text = "读取失败";
            Log.Warn("settings", $"读取键盘状态失败：{ex.Message}");
        }
    }

    private static int? Int(JsonElement element, string property) =>
        element.TryGetProperty(property, out var value) && value.ValueKind == JsonValueKind.Number
            ? value.GetInt32()
            : null;

    private static string? Str(JsonElement element, string property) =>
        element.TryGetProperty(property, out var value) && value.ValueKind == JsonValueKind.String
            ? value.GetString()
            : null;

    // ------------------------------------------------------------------- devices

    private void OnRefreshDevices(object sender, RoutedEventArgs e) => RefreshDevices();

    private void RefreshDevices()
    {
        try
        {
            var rows = new List<ShortNameRow>();
            foreach (var device in App.Controller.Audio.GetRenderDevices())
            {
                var shortName = ShortNameMap.Resolve(device.Id, device.Name, App.Config.ShortNames);
                rows.Add(new ShortNameRow(ShortNameMap.EndpointGuid(device.Id), device.Name, shortName));
            }
            ShortNameList.ItemsSource = rows;
        }
        catch (Exception ex)
        {
            Log.Warn("settings", $"枚举音频设备失败：{ex.Message}");
        }
    }

    private void OnShortNameChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready || sender is not TextBox { DataContext: ShortNameRow row }) return;
        var text = row.Short ?? "";
        if (string.IsNullOrWhiteSpace(text))
        {
            App.Config.ShortNames.Remove(row.EndpointId);
        }
        else
        {
            var sanitized = ShortNameMap.Sanitize(text);
            row.Short = sanitized;
            App.Config.ShortNames[row.EndpointId] = sanitized;
        }
        App.Store.Save();
        App.Controller.SendAudioSnapshot();
        PageStatus.Text = "短名已保存";
    }

    // ---------------------------------------------------------------------- game

    private void OnGameOptionChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        var mode = App.Config.GameMode;
        mode.SuppressKeyboard = SuppressKeyboardSwitch.IsChecked == true;
        mode.SuppressDpms = SuppressDpmsSwitch.IsChecked == true;
        mode.SuppressHid = SuppressHidSwitch.IsChecked == true;
        mode.KeepPanelOn = KeepPanelSwitch.IsChecked == true;
        mode.SuppressKeepAwake = SuppressKeepAwakeSwitch.IsChecked == true;
        App.Store.Save();
        PageStatus.Text = "游戏模式选项已保存";
    }

    private void OnGameDelayChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        var mode = App.Config.GameMode;
        mode.EnableDelaySeconds = ParseInt(EnableDelayBox.Text, mode.EnableDelaySeconds, 0, 300);
        mode.DisableDelaySeconds = ParseInt(DisableDelayBox.Text, mode.DisableDelaySeconds, 0, 600);
        EnableDelayBox.Text = mode.EnableDelaySeconds.ToString();
        DisableDelayBox.Text = mode.DisableDelaySeconds.ToString();
        App.Controller.Games.EnableDelaySeconds = mode.EnableDelaySeconds;
        App.Controller.Games.DisableDelaySeconds = mode.DisableDelaySeconds;
        App.Store.Save();
    }

    private static int ParseInt(string text, int fallback, int min, int max) =>
        int.TryParse(text.Trim(), out var value) ? Math.Clamp(value, min, max) : fallback;

    // ------------------------------------------------------------------- startup

    private void OnAutostartChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        var enabled = AutostartSwitch.IsChecked == true;
        try
        {
            AutoStart.Set(enabled);
            App.Config.Autostart = enabled;
            App.Store.Save();
            PageStatus.Text = enabled ? "已设置开机自启" : "已取消开机自启";
        }
        catch (Exception ex)
        {
            PageStatus.Text = "写注册表失败：" + ex.Message;
        }
    }

    private void OnLaunchMinimizedChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        App.Config.LaunchMinimized = LaunchMinimizedSwitch.IsChecked == true;
        App.Store.Save();
    }

    // ------------------------------------------------------------------ connection

    private void OnRefreshPorts(object sender, RoutedEventArgs e) => RefreshPorts();

    private void RefreshPorts()
    {
        _ready = false;
        _ports = PanelPortFinder.AllPorts().ToList();
        var items = new List<string> { "自动（按 VID/PID 识别）" };
        items.AddRange(_ports);
        PortCombo.ItemsSource = items;
        var current = App.Config.PanelPort;
        var index = current is null ? 0 : _ports.FindIndex(p => string.Equals(p, current, StringComparison.OrdinalIgnoreCase)) + 1;
        PortCombo.SelectedIndex = index < 0 ? 0 : index;
        _ready = true;
    }

    private async void OnPortChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!_ready) return;
        var index = PortCombo.SelectedIndex;
        var port = index <= 0 || index - 1 >= _ports.Count ? null : _ports[index - 1];
        await App.Controller.RestartPanelAsync(port);
        PageStatus.Text = port is null ? "面板串口：自动" : $"面板串口：{port}";
    }

    private void OnServicePathChanged(object sender, RoutedEventArgs e)
    {
        if (!_ready) return;
        App.Config.ServiceScript = ServiceScriptBox.Text.Trim();
        App.Config.PythonPath = PythonPathBox.Text.Trim();
        App.Store.Save();
    }

    // ---------------------------------------------------------------------- test

    private async void OnTestScreenOff(object sender, RoutedEventArgs e)
    {
        var result = MessageBox.Show(
            "这会请求 Windows 关闭显示器，在这台笔记本上软件点不亮屏幕，需要用真实鼠标/键盘唤醒。继续？",
            "测试关屏", MessageBoxButton.OKCancel, MessageBoxImage.Warning);
        if (result != MessageBoxResult.OK) return;
        await App.Controller.TestScreenOffAsync();
        PageStatus.Text = "已发送关屏请求";
    }

    private async void OnTestRestore(object sender, RoutedEventArgs e)
    {
        var result = await App.Controller.Keyboard.ApplyPresetAsync(App.Config.Keyboard.RestorePreset);
        PageStatus.Text = result.Ok ? "已写回键盘预设" : $"恢复失败：{result.Code} {result.Message}";
    }

    private async void OnTestKeyboardOff(object sender, RoutedEventArgs e)
    {
        var result = await App.Controller.Keyboard.SwitchAsync(false);
        PageStatus.Text = result.Ok ? "已关闭键盘" : $"关闭失败：{result.Code} {result.Message}";
    }

    private void OnOpenLogs(object sender, RoutedEventArgs e)
    {
        try
        {
            Directory.CreateDirectory(AppPaths.LogDirectory);
            System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
            {
                FileName = AppPaths.LogDirectory,
                UseShellExecute = true,
            });
        }
        catch (Exception ex)
        {
            PageStatus.Text = "打开目录失败：" + ex.Message;
        }
    }
}
