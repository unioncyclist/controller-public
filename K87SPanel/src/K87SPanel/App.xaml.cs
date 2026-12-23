using System.IO;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Threading;
using K87SPanel.Core;

namespace K87SPanel;

public partial class App : Application
{
    public static AppConfig Config { get; private set; } = new();
    public static ConfigStore Store { get; private set; } = null!;
    public static PanelController Controller { get; private set; } = null!;
    public static MainWindow? Shell { get; private set; }
    public static bool SilentStart { get; private set; }
    public static bool DryRun { get; private set; }

    private static Mutex? _mutex;
    private static EventWaitHandle? _showEvent;
    private static Thread? _showThread;
    private TrayHost? _tray;

    protected override async void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        var args = e.Args.Select(a => a.ToLowerInvariant()).ToArray();
        DryRun = args.Contains("--dry-run");
        SilentStart = args.Contains("--autostart") || args.Contains("--minimized");

        if (args.Contains("--selftest") || args.Contains("--dryrun") || args.Contains("--dry-run"))
        {
            var report = await SelfTest.RunAsync().ConfigureAwait(true);
            SelfTest.Write(report);
            Shutdown(0);
            return;
        }

        _mutex = new Mutex(true, @"Global\K87SPanel.SingleInstance", out var isFirst);
        if (!isFirst)
        {
            try
            {
                if (EventWaitHandle.TryOpenExisting(@"Global\K87SPanel.Show", out var existing))
                {
                    existing.Set();
                    existing.Dispose();
                }
            }
            catch { /* best effort */ }
            Shutdown(0);
            return;
        }

        _showEvent = new EventWaitHandle(false, EventResetMode.AutoReset, @"Global\K87SPanel.Show");
        _showThread = new Thread(() =>
        {
            while (true)
            {
                try
                {
                    _showEvent.WaitOne();
                    Dispatcher.BeginInvoke(new Action(ShowWindow));
                }
                catch (ObjectDisposedException)
                {
                    return;
                }
            }
        }) { IsBackground = true, Name = "K87SPanel.SingleInstance" };
        _showThread.Start();

        AppPaths.EnsureCreated();
        AppIdentity.Apply();
        Log.Info("app", $"K87SPanel 启动（autostart={SilentStart}）");

        var firstRun = !File.Exists(AppPaths.ConfigFile);
        Store = new ConfigStore();
        Config = Store.Config;
        if (Config.LaunchMinimized && !firstRun) SilentStart = true;

        DispatcherUnhandledException += (_, args) =>
        {
            Log.Error("app", $"未处理异常：{args.Exception}");
            MessageBox.Show("K87S Panel 发生未处理异常，详情已写入日志。\n\n" + args.Exception.Message,
                "K87S Panel", MessageBoxButton.OK, MessageBoxImage.Error);
            args.Handled = true;
        };
        AppDomain.CurrentDomain.UnhandledException += (_, args) =>
            Log.Error("app", $"后台线程异常：{args.ExceptionObject}");

        // 任务里逃出来的异常默认没人看；串口重连循环如果这样死掉，日志必须留下痕迹。
        TaskScheduler.UnobservedTaskException += (_, args) =>
        {
            Log.Error("app", $"未观察的任务异常：{args.Exception}");
            args.SetObserved();
        };

        var panel = new PanelLink();
        var keyboard = new KeyboardClient();
        var audio = new AudioService(() => Config.ShortNames);
        var display = new DisplayPower();
        var lhm = new LhmClient();
        var games = new GameDetector(
            () => Config.Games,
            new SystemProcessSource())
        {
            EnableDelaySeconds = Config.GameMode.EnableDelaySeconds,
            DisableDelaySeconds = Config.GameMode.DisableDelaySeconds,
            Paused = Config.Paused,
        };
        var state = AppState.Load(AppPaths.StateFile);

        Controller = new PanelController(Store, panel, keyboard, audio, display, lhm, games, state);

        Shell = new MainWindow();
        _tray = new TrayHost(Shell);
        Shell.AttachTray(_tray);

        Controller.StatusChanged += () => Dispatcher.BeginInvoke(new Action(() =>
        {
            Shell?.UpdateStatus();
            _tray?.Update(Controller.Status());
        }));

        if (SilentStart)
        {
            Shell.ShowInTaskbar = false;
        }
        else
        {
            Shell.Show();
        }
        _tray.Visible = true;

        // 启动瞬间 Explorer 可能还没准备好接收图标，2 秒后再注册一次作为兜底。
        var reAdd = new DispatcherTimer { Interval = TimeSpan.FromSeconds(2) };
        reAdd.Tick += (_, _) =>
        {
            reAdd.Stop();
            _tray?.ReRegister();
        };
        reAdd.Start();

        _ = Controller.StartAsync();
        _ = Dispatcher.BeginInvoke(new Action(() => Shell?.UpdateStatus()), DispatcherPriority.Background);
    }

    public static void ShowWindow()
    {
        if (Shell is null) return;
        Shell.ShowInTaskbar = true;
        Shell.Show();
        if (Shell.WindowState == WindowState.Minimized) Shell.WindowState = WindowState.Normal;
        Shell.Activate();
        Shell.Topmost = true;
        Shell.Topmost = false;
    }

    public void ShutdownFromTray()
    {
        try
        {
            _tray?.Dispose();
            Controller?.DisposeAsync().AsTask().Wait(TimeSpan.FromSeconds(3));
        }
        catch (Exception ex)
        {
            Log.Warn("app", $"退出清理失败：{ex.Message}");
        }
        _showEvent?.Dispose();
        _mutex?.ReleaseMutex();
        Shutdown(0);
    }
}

public static class NativeConsole
{
    [DllImport("kernel32.dll")]
    public static extern bool AttachConsole(int processId);
}
