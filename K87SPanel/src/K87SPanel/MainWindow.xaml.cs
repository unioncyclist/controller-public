using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;
using K87SPanel.Core;
using K87SPanel.Views;

namespace K87SPanel;

public interface IRefreshable
{
    void Refresh();
}

public partial class MainWindow : Window
{
    private readonly Dictionary<string, FrameworkElement> _pages = new();
    private readonly DispatcherTimer _timer;
    private TrayHost? _tray;
    private bool _reallyClosing;

    public MainWindow()
    {
        InitializeComponent();
        Icon = AppIcon.GetWindowIcon();
        SourceInitialized += (_, _) => WindowTheme.UseRoundedCorners(this);

        _pages["status"] = new StatusPage();
        _pages["games"] = new GamesPage();
        _pages["settings"] = new SettingsPage();
        _pages["logs"] = new LogsPage();
        PageHost.Content = _pages["status"];

        _timer = new DispatcherTimer { Interval = TimeSpan.FromSeconds(1) };
        _timer.Tick += (_, _) => UpdateStatus();
        _timer.Start();
    }

    public void AttachTray(TrayHost tray) => _tray = tray;

    private void OnNav(object sender, RoutedEventArgs e)
    {
        if (sender is not RadioButton { Tag: string key }) return;
        if (!_pages.TryGetValue(key, out var page)) return;
        PageHost.Content = page;
        (page as IRefreshable)?.Refresh();
    }

    private void OnMinimize(object sender, RoutedEventArgs e) => WindowState = WindowState.Minimized;

    private void OnCloseToTray(object sender, RoutedEventArgs e) => Close();

    private void OnPause(object sender, RoutedEventArgs e)
    {
        var status = App.Controller.Status();
        App.Controller.SetPaused(!status.Paused);
        UpdateStatus();
    }

    protected override void OnClosing(System.ComponentModel.CancelEventArgs e)
    {
        if (!_reallyClosing)
        {
            e.Cancel = true;
            Hide();
            ShowInTaskbar = false;
            _tray?.HintHidden();
            return;
        }
        base.OnClosing(e);
    }

    public void CloseForShutdown()
    {
        _reallyClosing = true;
        Close();
    }

    public void UpdateStatus()
    {
        try
        {
            var status = App.Controller.Status();
            var (text, brush) = Summarize(status);
            FooterText.Text = text;
            FooterDot.Fill = brush;
            TitleState.Text = status.ModeText;
            PauseButton.Content = status.Paused ? "恢复自动化" : "暂停自动化";
            (PageHost.Content as IRefreshable)?.Refresh();
            _tray?.Update(status);
        }
        catch (Exception ex)
        {
            FooterText.Text = "状态读取失败：" + ex.Message;
        }
    }

    private (string Text, Brush Brush) Summarize(PanelStatus status)
    {
        var parts = new List<string>();
        if (!status.ServiceHealthy) parts.Add("键盘服务离线");
        else if (!status.KeyboardConnected) parts.Add("键盘未连接");
        else parts.Add("键盘在线");

        parts.Add(status.PanelConnected ? $"面板 {status.PanelPort}" : "面板离线");
        parts.Add(status.LhmOnline ? $"LHM {FormatAge(status.LhmAge)}" : "LHM 离线");

        var green = (Brush)FindResource("Good");
        var yellow = (Brush)FindResource("Warn");
        var red = (Brush)FindResource("Bad");
        var brush = status.ServiceHealthy && status.PanelConnected && status.LhmOnline
            ? green
            : status.PanelConnected || status.ServiceHealthy ? yellow : red;
        return (string.Join(" · ", parts), brush);
    }

    private static string FormatAge(TimeSpan age)
    {
        if (age == TimeSpan.MaxValue) return "无数据";
        if (age.TotalSeconds < 2) return "刚刚";
        return $"{(int)age.TotalSeconds}s";
    }
}
