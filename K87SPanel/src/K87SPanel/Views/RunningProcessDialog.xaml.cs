using System.Windows;
using System.Windows.Input;
using K87SPanel.Core;

namespace K87SPanel.Views;

public partial class RunningProcessDialog : Window
{
    private readonly List<ProcessInfo> _all;

    public ProcessInfo? Selected { get; private set; }

    public RunningProcessDialog()
    {
        InitializeComponent();
        Icon = AppIcon.GetWindowIcon();
        SourceInitialized += (_, _) => WindowTheme.UseDarkTitleBar(this);
        _all = new SystemProcessSource().Snapshot()
            .Where(p => !string.IsNullOrWhiteSpace(p.Path))
            .OrderBy(p => p.Name, StringComparer.OrdinalIgnoreCase)
            .ToList();
        ProcessList.ItemsSource = _all;
    }

    private void OnFilterChanged(object sender, System.Windows.Controls.TextChangedEventArgs e)
    {
        var text = FilterBox.Text.Trim();
        ProcessList.ItemsSource = text.Length == 0
            ? _all
            : _all.Where(p =>
                p.Name.Contains(text, StringComparison.OrdinalIgnoreCase) ||
                (p.Path?.Contains(text, StringComparison.OrdinalIgnoreCase) ?? false)).ToList();
    }

    private void OnDoubleClick(object sender, MouseButtonEventArgs e)
    {
        if (ProcessList.SelectedItem is ProcessInfo) OnOk(sender, e);
    }

    private void OnOk(object sender, RoutedEventArgs e)
    {
        if (ProcessList.SelectedItem is not ProcessInfo info) return;
        Selected = info;
        DialogResult = true;
    }

    private void OnCancel(object sender, RoutedEventArgs e) => DialogResult = false;
}
