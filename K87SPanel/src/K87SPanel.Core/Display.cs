using System.Runtime.InteropServices;

namespace K87SPanel.Core;

/// <summary>
/// Owns one hidden top-level window that services both DPMS requests and the
/// GUID_CONSOLE_DISPLAY_STATE power notification. The request is sent to this window
/// only (never broadcast), matching the verified bridge behaviour.
/// </summary>
public sealed class DisplayPower : IDisposable
{
    private const uint WM_SYSCOMMAND = 0x0112;
    private const int SC_MONITORPOWER = 0xF170;
    private const int MONITOR_OFF = 2;
    private const int MONITOR_ON = -1;
    private const uint WM_POWERBROADCAST = 0x0218;
    private const int PBT_APMSUSPEND = 0x0004;
    private const int PBT_APMRESUMEAUTOMATIC = 0x0012;
    private const int PBT_POWERSETTINGCHANGE = 0x8013;
    private const uint DEVICE_NOTIFY_WINDOW_HANDLE = 0;
    private const int WS_OVERLAPPED = 0x00000000;
    private const int WS_EX_TOOLWINDOW = 0x00000080;

    private const string ClassName = "K87SPanel.Display.Class";

    private static readonly Guid ConsoleDisplayState = new("6FE69556-704A-47A0-8F24-C28D936FDA47");
    private static readonly object ClassGate = new();
    private static readonly Dictionary<IntPtr, DisplayPower> Instances = new();
    private static ushort _classAtom;
    private static WndProcDelegate? _wndProcKeepAlive;

    private IntPtr _hwnd;
    private IntPtr _notification;
    private bool _registered;

    public bool MonitorOn { get; private set; } = true;
    public DateTimeOffset? LastChangedAt { get; private set; }

    /// <summary>
    /// True once a real power notification told us the console display state. Startup
    /// assumes "on" only as a default; pushing that guess to the panel after an MCU
    /// reconnect would blank a lit panel, so callers must gate on this flag.
    /// </summary>
    public bool StateKnown { get; private set; }

    public event Action<bool>? DisplayStateChanged;
    public event Action? SystemSuspending;
    public event Action? SystemResumed;

    public DisplayPower()
    {
        EnsureClass();
        _hwnd = CreateWindowEx(WS_EX_TOOLWINDOW, ClassName, "K87SPanel.Display", WS_OVERLAPPED,
            0, 0, 0, 0, IntPtr.Zero, IntPtr.Zero, GetModuleHandle(null), IntPtr.Zero);
        if (_hwnd == IntPtr.Zero)
        {
            Log.Error("display", $"创建显示窗口失败，错误码 {Marshal.GetLastWin32Error()}");
            return;
        }
        lock (ClassGate) Instances[_hwnd] = this;

        var guid = ConsoleDisplayState;
        _notification = RegisterPowerSettingNotification(_hwnd, ref guid, DEVICE_NOTIFY_WINDOW_HANDLE);
        _registered = _notification != IntPtr.Zero;
        if (!_registered) Log.Warn("display", "注册显示状态通知失败");
    }

    /// <summary>True when the harness owns a usable window (DPMS can be attempted).</summary>
    public bool Available => _hwnd != IntPtr.Zero;

    public void SetMonitor(bool on)
    {
        if (_hwnd == IntPtr.Zero)
        {
            Log.Warn("display", "没有显示窗口，跳过 DPMS");
            return;
        }
        SendMessage(_hwnd, WM_SYSCOMMAND, (IntPtr)SC_MONITORPOWER, (IntPtr)(on ? MONITOR_ON : MONITOR_OFF));
        MonitorOn = on;
        LastChangedAt = DateTimeOffset.Now;
        Log.Info("display", $"显示器电源请求 -> {(on ? "on" : "off")}");
    }

    private IntPtr WindowProc(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam)
    {
        if (msg == WM_POWERBROADCAST)
        {
            var evt = wParam.ToInt32();
            if (evt == PBT_POWERSETTINGCHANGE)
            {
                var setting = Marshal.PtrToStructure<PowerBroadcastSetting>(lParam);
                if (setting.PowerSetting == ConsoleDisplayState)
                {
                    // dwData: 0 = off, 1 = on, 2 = dimmed.
                    var on = setting.Data != 0;
                    StateKnown = true;   // 第一条真实通知之后才允许把状态推给面板
                    if (on != MonitorOn || LastChangedAt is null)
                    {
                        MonitorOn = on;
                        LastChangedAt = DateTimeOffset.Now;
                        Log.Info("display", $"系统显示状态 -> {(on ? "on" : "off")}");
                        try { DisplayStateChanged?.Invoke(on); } catch (Exception ex) { Log.Error("display", ex.Message); }
                    }
                }
            }
            else if (evt == PBT_APMSUSPEND)
            {
                Log.Info("display", "系统进入睡眠");
                try { SystemSuspending?.Invoke(); } catch { /* ignore */ }
            }
            else if (evt == PBT_APMRESUMEAUTOMATIC)
            {
                Log.Info("display", "系统从睡眠恢复");
                try { SystemResumed?.Invoke(); } catch { /* ignore */ }
            }
            return IntPtr.Zero;
        }

        return DefWindowProc(hwnd, msg, wParam, lParam);
    }

    private static void EnsureClass()
    {
        lock (ClassGate)
        {
            if (_classAtom != 0) return;
            _wndProcKeepAlive = StaticWindowProc;
            var wc = new WndClassEx
            {
                cbSize = (uint)Marshal.SizeOf<WndClassEx>(),
                style = 0,
                lpfnWndProc = Marshal.GetFunctionPointerForDelegate(_wndProcKeepAlive),
                cbClsExtra = 0,
                cbWndExtra = 0,
                hInstance = GetModuleHandle(null),
                lpszClassName = ClassName,
            };
            _classAtom = RegisterClassEx(ref wc);
            if (_classAtom == 0) Log.Error("display", $"注册窗口类失败，错误码 {Marshal.GetLastWin32Error()}");
        }
    }

    private static IntPtr StaticWindowProc(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam)
    {
        DisplayPower? target;
        lock (ClassGate) Instances.TryGetValue(hwnd, out target);
        return target is null
            ? DefWindowProc(hwnd, msg, wParam, lParam)
            : target.WindowProc(hwnd, msg, wParam, lParam);
    }

    public void Dispose()
    {
        if (_notification != IntPtr.Zero && _hwnd != IntPtr.Zero)
        {
            UnregisterPowerSettingNotification(_notification);
            _notification = IntPtr.Zero;
        }
        if (_hwnd != IntPtr.Zero)
        {
            lock (ClassGate) Instances.Remove(_hwnd);
            DestroyWindow(_hwnd);
            _hwnd = IntPtr.Zero;
        }
    }

    // ------------------------------------------------------------------ native

    private delegate IntPtr WndProcDelegate(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam);

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
    private struct WndClassEx
    {
        public uint cbSize;
        public uint style;
        public IntPtr lpfnWndProc;
        public int cbClsExtra;
        public int cbWndExtra;
        public IntPtr hInstance;
        public IntPtr hIcon;
        public IntPtr hCursor;
        public IntPtr hbrBackground;
        [MarshalAs(UnmanagedType.LPWStr)] public string? lpszMenuName;
        [MarshalAs(UnmanagedType.LPWStr)] public string? lpszClassName;
        public IntPtr hIconSm;
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct PowerBroadcastSetting
    {
        public Guid PowerSetting;
        public uint DataLength;
        public byte Data;
    }

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern ushort RegisterClassEx(ref WndClassEx wndClass);

    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateWindowEx(uint exStyle, string className, string windowName,
        int style, int x, int y, int width, int height, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr param);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool DestroyWindow(IntPtr hwnd);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr DefWindowProc(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr SendMessage(IntPtr hwnd, uint msg, IntPtr wParam, IntPtr lParam);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern IntPtr RegisterPowerSettingNotification(IntPtr recipient, ref Guid settingGuid, uint flags);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool UnregisterPowerSettingNotification(IntPtr handle);

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr GetModuleHandle(string? moduleName);
}
