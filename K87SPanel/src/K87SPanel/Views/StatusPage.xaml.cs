using System.Windows.Controls;
using System.Windows.Media;
using K87SPanel.Core;

namespace K87SPanel.Views;

public partial class StatusPage : UserControl, IRefreshable
{
    public StatusPage() => InitializeComponent();

    public void Refresh()
    {
        var status = App.Controller.Status();

        var good = (Brush)FindResource("Good");
        var warn = (Brush)FindResource("Warn");
        var bad = (Brush)FindResource("Bad");
        var muted = (Brush)FindResource("Muted");

        if (status.ServiceHealthy && status.KeyboardConnected)
        {
            KbDot.Fill = good;
            KbText.Text = "服务在线，键盘已连接";
        }
        else if (status.ServiceHealthy)
        {
            KbDot.Fill = warn;
            KbText.Text = "服务在线，键盘未连接";
        }
        else
        {
            KbDot.Fill = bad;
            KbText.Text = status.KeyboardError ?? "服务离线";
        }
        KbDetail.Text = status.KeyboardOffPending ? "灯光已关（等待恢复）" : "";

        if (status.PanelConnected)
        {
            PanelDot.Fill = good;
            PanelText.Text = "已连接";
            PanelDetail.Text = status.PanelPort ?? "";
        }
        else
        {
            PanelDot.Fill = bad;
            PanelText.Text = status.PanelError ?? "未连接";
            PanelDetail.Text = status.PanelPort ?? "";
        }

        // Windows 电源通知 → 面板跟随（2026-12-05）。启动后还没收到通知时状态是"未知"，
        // 不要拿默认值假装知道。
        if (!status.DisplayKnown)
        {
            ScreenDot.Fill = warn;
            ScreenText.Text = "未知（等第一次电源通知）";
            ScreenDetail.Text = "";
        }
        else if (status.DisplayOn)
        {
            ScreenDot.Fill = good;
            ScreenText.Text = "亮";
            ScreenDetail.Text = status.ScreenOff ? $"面板仍黑（{CauseText(status.ScreenOffCause)}）" : "";
        }
        else
        {
            ScreenDot.Fill = muted;
            ScreenText.Text = "已熄灭";
            ScreenDetail.Text = status.ScreenOff
                ? $"面板已跟随（{CauseText(status.ScreenOffCause)}）"
                : "面板未确认";
        }

        // 有人保持亮屏：只显示"是否持有显示请求"，不暴露 Win32 细节。
        if (status.KeepAwakeHeld)
            ScreenDetail.Text = string.IsNullOrEmpty(ScreenDetail.Text)
                ? "有人，保持亮屏中"
                : ScreenDetail.Text + " · 有人，保持亮屏中";

        if (status.LhmOnline)
        {
            LhmDot.Fill = good;
            LhmText.Text = "在线，正在刷新数据";
            LhmDetail.Text = FormatAge(status.LhmAge);
        }
        else
        {
            LhmDot.Fill = status.LhmError is null ? warn : bad;
            LhmText.Text = status.LhmError is null ? "未运行（面板显示 ----）" : "读取失败";
            LhmDetail.Text = status.LhmError ?? "";
        }

        if (status.Present is true)
        {
            PresenceDot.Fill = good;
            PresenceText.Text = "有人";
        }
        else if (status.Present is false)
        {
            PresenceDot.Fill = muted;
            PresenceText.Text = "无人";
        }
        else
        {
            PresenceDot.Fill = warn;
            PresenceText.Text = "未知";
        }
        PresenceDetail.Text = status.PresenceAt is { } at
            ? $"{DateTimeOffset.Now - at:hh\\:mm\\:ss} 前"
            : "固件未上报";

        AutoDot.Fill = status.Paused ? warn : status.GameState == GameState.Active ? (Brush)FindResource("Accent") : good;
        AutoText.Text = status.ModeText;
        AutoDetail.Text = status.GameState == GameState.Active ? "正在抑制自动动作" : "";

        RecentEvents.Text = string.Join(Environment.NewLine,
            Log.Snapshot().TakeLast(8).Select(e => Truncate(e.DatedLine, 124)));
    }

    private static string FormatAge(TimeSpan age)
    {
        if (age == TimeSpan.MaxValue) return "无数据";
        return age.TotalSeconds < 2 ? "刚刚" : $"{(int)age.TotalSeconds}s 前";
    }

    private static string CauseText(int cause) => cause switch
    {
        1 => "B6 手动",
        2 => "自动无人",
        3 => "PC 熄屏",
        _ => "无",
    };

    private static string Truncate(string text, int max) =>
        text.Length <= max ? text : text[..max] + "…";
}
