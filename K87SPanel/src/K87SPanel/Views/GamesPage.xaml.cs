using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Windows;
using System.Windows.Controls;
using K87SPanel.Core;

namespace K87SPanel.Views;

public sealed class GameRow : INotifyPropertyChanged
{
    public GameEntry Entry { get; }
    public event PropertyChangedEventHandler? PropertyChanged;

    public GameRow(GameEntry entry) => Entry = entry;

    public bool Enabled
    {
        get => Entry.Enabled;
        set
        {
            if (Entry.Enabled == value) return;
            Entry.Enabled = value;
            PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(nameof(Enabled)));
        }
    }

    public string Name => string.IsNullOrWhiteSpace(Entry.Name) ? "(未命名)" : Entry.Name;

    public string SourceLabel => Entry.Source switch
    {
        "steam" => "Steam",
        "epic" => "Epic",
        "custom" => "自定义库",
        "running" => "运行中",
        _ => "手动",
    };

    public string MatchText =>
        Entry.ExePath ?? Entry.InstallDir ?? Entry.ExeName ?? "未指定匹配目标";
}

public partial class GamesPage : UserControl, IRefreshable
{
    public GamesPage()
    {
        InitializeComponent();
        Reload();
    }

    public void Refresh()
    {
        // Rows are only rebuilt on mutation; this keeps the list from flickering each second.
        EmptyHint.Visibility = GameList.Items.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
    }

    private void Reload()
    {
        GameList.ItemsSource = App.Config.Games.Select(g => new GameRow(g)).ToList();
        EmptyHint.Visibility = App.Config.Games.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        ScanStatus.Text = $"共 {App.Config.Games.Count} 个游戏";
    }

    private void OnToggleEnabled(object sender, RoutedEventArgs e)
    {
        App.Store.Save();
    }

    private void OnRemoveRow(object sender, RoutedEventArgs e)
    {
        if (sender is Button { Tag: GameRow row })
        {
            App.Config.Games.Remove(row.Entry);
            App.Store.Save();
            Reload();
        }
    }

    private void OnRemoveSelected(object sender, RoutedEventArgs e)
    {
        if (GameList.SelectedItem is GameRow row)
        {
            App.Config.Games.Remove(row.Entry);
            App.Store.Save();
            Reload();
        }
    }

    private void OnAddRunning(object sender, RoutedEventArgs e)
    {
        var dialog = new RunningProcessDialog { Owner = Window.GetWindow(this) };
        if (dialog.ShowDialog() != true || dialog.Selected is not { } process) return;

        var path = process.Path;
        if (string.IsNullOrWhiteSpace(path))
        {
            MessageBox.Show("这个进程拿不到完整路径，请改用“添加 exe”。", "K87S Panel",
                MessageBoxButton.OK, MessageBoxImage.Information);
            return;
        }

        if (App.Config.Games.Any(g => string.Equals(g.ExePath, path, StringComparison.OrdinalIgnoreCase)))
        {
            ScanStatus.Text = "已经在列表里了";
            return;
        }

        var name = FileVersionInfo.GetVersionInfo(path).FileDescription;
        App.Config.Games.Add(new GameEntry
        {
            Name = string.IsNullOrWhiteSpace(name) ? process.Name : name,
            Source = "running",
            ExeName = Path.GetFileName(path),
            ExePath = path,
        });
        App.Store.Save();
        Reload();
    }

    private void OnAddExe(object sender, RoutedEventArgs e)
    {
        var dialog = new Microsoft.Win32.OpenFileDialog
        {
            Title = "选择游戏可执行文件",
            Filter = "可执行文件 (*.exe)|*.exe|所有文件 (*.*)|*.*",
        };
        if (dialog.ShowDialog() != true) return;

        var path = dialog.FileName;
        if (App.Config.Games.Any(g => string.Equals(g.ExePath, path, StringComparison.OrdinalIgnoreCase)))
        {
            ScanStatus.Text = "已经在列表里了";
            return;
        }

        var description = FileVersionInfo.GetVersionInfo(path).FileDescription;
        App.Config.Games.Add(new GameEntry
        {
            Name = string.IsNullOrWhiteSpace(description) ? Path.GetFileNameWithoutExtension(path) : description,
            Source = "manual",
            ExeName = Path.GetFileName(path),
            ExePath = path,
        });
        App.Store.Save();
        Reload();
    }

    private void OnScan(object sender, RoutedEventArgs e)
    {
        try
        {
            var library = new GameLibrary(() => App.Config);
            var scanned = new List<GameEntry>();
            scanned.AddRange(library.ScanSteam());
            scanned.AddRange(library.ScanEpic());
            scanned.AddRange(library.ScanCustomRoots());
            var added = GameLibrary.Merge(App.Config.Games, scanned);
            App.Store.Save();
            Reload();
            ScanStatus.Text = added == 0 ? "没有发现新游戏" : $"新增 {added} 个（共 {App.Config.Games.Count}）";
        }
        catch (Exception ex)
        {
            Log.Error("games", $"扫描失败：{ex.Message}");
            ScanStatus.Text = "扫描失败，见日志";
        }
    }
}
