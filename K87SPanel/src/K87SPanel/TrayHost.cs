using System.IO;
using System.Drawing;
using K87SPanel.Core;
using WinForms = System.Windows.Forms;

namespace K87SPanel;

public sealed class TrayHost : IDisposable
{
    private readonly WinForms.NotifyIcon _icon;
    private readonly WinForms.ContextMenuStrip _menu;
    private readonly WinForms.ToolStripMenuItem _statusItem;
    private readonly WinForms.ToolStripMenuItem _pauseItem;
    private readonly MainWindow _window;
    private bool _hintedHidden;

    public TrayHost(MainWindow window)
    {
        _window = window;
        _menu = new WinForms.ContextMenuStrip();
        _statusItem = new WinForms.ToolStripMenuItem("状态：启动中") { Enabled = false };
        _pauseItem = new WinForms.ToolStripMenuItem("暂停自动化");
        _pauseItem.Click += (_, _) =>
        {
            var paused = !App.Config.Paused;
            App.Controller.SetPaused(paused);
            _pauseItem.Checked = paused;
            _pauseItem.Text = paused ? "恢复自动化" : "暂停自动化";
        };

        var lights = new WinForms.ToolStripMenuItem("写入常用灯光");
        lights.Click += async (_, _) => await App.Controller.RestoreKeyboardManualAsync();
        var open = new WinForms.ToolStripMenuItem("打开面板");
        open.Click += (_, _) => App.ShowWindow();
        var logs = new WinForms.ToolStripMenuItem("打开日志目录");
        logs.Click += (_, _) => OpenFolder(AppPaths.LogDirectory);
        var exit = new WinForms.ToolStripMenuItem("退出");
        exit.Click += (_, _) => ((App)System.Windows.Application.Current).ShutdownFromTray();

        _menu.Items.Add(_statusItem);
        _menu.Items.Add(new WinForms.ToolStripSeparator());
        _menu.Items.Add(_pauseItem);
        _menu.Items.Add(new WinForms.ToolStripSeparator());
        _menu.Items.Add(lights);
        _menu.Items.Add(open);
        _menu.Items.Add(logs);
        _menu.Items.Add(new WinForms.ToolStripSeparator());
        _menu.Items.Add(exit);

        _icon = new WinForms.NotifyIcon
        {
            Icon = AppIcon.CreateTrayIcon(),
            Text = "K87S Panel",
            ContextMenuStrip = _menu,
            Visible = false,
        };
        Log.Info("tray", $"NotifyIcon 已创建：icon={(_icon.Icon is null ? "null" : "ok")}");
        _icon.DoubleClick += (_, _) => App.ShowWindow();
    }

    public bool Visible
    {
        get => _icon.Visible;
        set
        {
            try
            {
                _icon.Visible = value;
                Log.Info("tray", $"托盘可见={value}（读回 {_icon.Visible}）");
            }
            catch (Exception ex)
            {
                Log.Error("tray", $"设置托盘可见失败：{ex}");
            }
        }
    }

    /// <summary>Tray icons added while the shell is still starting up can be dropped; re-add once.</summary>
    public void ReRegister()
    {
        try
        {
            _icon.Visible = false;
            _icon.Visible = true;
            Log.Info("tray", $"重新注册托盘图标：Visible={_icon.Visible}");
        }
        catch (Exception ex)
        {
            Log.Error("tray", $"重新注册托盘图标失败：{ex.Message}");
        }
    }

    public void Update(PanelStatus status)
    {
        var keyboard = status.KeyboardConnected ? "键盘在线" : status.ServiceHealthy ? "键盘离线" : "服务离线";
        var panel = status.PanelConnected ? $"面板 {status.PanelPort}" : "面板离线";
        var lhm = status.LhmOnline ? "LHM 在线" : "LHM 离线";
        var text = $"{status.ModeText} · {keyboard} · {panel} · {lhm}";
        if (text.Length > 63) text = text[..63];
        _icon.Text = text;
        _statusItem.Text = "状态：" + text;
        _pauseItem.Checked = status.Paused;
        _pauseItem.Text = status.Paused ? "恢复自动化" : "暂停自动化";
    }

    private static void OpenFolder(string path)
    {
        try
        {
            Directory.CreateDirectory(path);
            System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo
            {
                FileName = path,
                UseShellExecute = true,
            });
        }
        catch (Exception ex)
        {
            Log.Warn("tray", $"打开目录失败：{ex.Message}");
        }
    }

    public void HintHidden()
    {
        if (_hintedHidden) return;
        _hintedHidden = true;
        try
        {
            _icon.ShowBalloonTip(5000, "K87S Panel 仍在后台运行",
                "托盘图标可能在任务栏 ^ 的隐藏图标里；拖到任务栏即可固定。再次启动本程序也会唤出窗口。",
                WinForms.ToolTipIcon.Info);
        }
        catch
        {
            // A failed hint must not break hiding to the tray.
        }
    }

    public void Dispose()
    {
        _icon.Visible = false;
        _icon.Dispose();
        _menu.Dispose();
    }
}
