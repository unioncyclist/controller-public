using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using K87SPanel.Core;

namespace K87SPanel.Views;

public partial class LogsPage : UserControl, IRefreshable
{
    /// <summary>已渲染到的写入序号（-1 = 强制重画）。</summary>
    private long _renderedSequence = -1;

    /// <summary>“清空视图”隐藏到此序号；只影响显示，内存缓冲与磁盘文件都不动。</summary>
    private long _hiddenThrough;

    public LogsPage() => InitializeComponent();

    public void Refresh()
    {
        // 用写入序号判断有没有新行：缓冲满了以后行数恒为 800，按行数比较会让页面永远不再刷新。
        var entries = Log.SnapshotSince(_hiddenThrough, out var sequence);
        if (sequence == _renderedSequence) return;
        _renderedSequence = sequence;

        LogText.Text = string.Join(Environment.NewLine, entries.Select(e => e.DatedLine));
        ShowRange(entries);
        if (AutoScroll.IsChecked == true) ScrollToEndDeferred();
    }

    private void ShowRange(IReadOnlyList<LogEntry> entries)
    {
        if (entries.Count > 0)
        {
            RangeText.Text = $"显示 {entries.Count} 行：{entries[0].At:MM-dd HH:mm:ss} → {entries[^1].At:MM-dd HH:mm:ss}";
            return;
        }

        RangeText.Text = Log.Sequence == 0
            ? "暂无日志"
            : "视图已清空（内存缓冲与磁盘日志未删，点“刷新”可重新显示）";
    }

    private void ScrollToEndDeferred()
    {
        // 整段替换 Text 之后布局还没走完，同步 ScrollToEnd 会滚不动；等这一拍结束再滚。
        Dispatcher.BeginInvoke(DispatcherPriority.Background, new Action(() =>
        {
            LogText.CaretIndex = LogText.Text.Length;
            LogText.ScrollToEnd();
        }));
    }

    private void OnRefreshClick(object sender, RoutedEventArgs e)
    {
        _hiddenThrough = 0;
        _renderedSequence = -1;
        Refresh();
    }

    private void OnClear(object sender, RoutedEventArgs e)
    {
        var sequence = Log.Sequence;
        _hiddenThrough = sequence;
        _renderedSequence = sequence;
        LogText.Text = "";
        ShowRange(Array.Empty<LogEntry>());
    }

    private void OnOpenFolder(object sender, RoutedEventArgs e)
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
            MessageBox.Show(ex.Message, "打开日志目录", MessageBoxButton.OK, MessageBoxImage.Warning);
        }
    }
}
