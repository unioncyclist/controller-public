using Microsoft.Win32;

namespace K87SPanel.Core;

/// <summary>
/// Current-user Run key entry. Works both for a published K87SPanel.exe and for
/// `dotnet K87SPanel.dll` during development (the host needs the dll argument).
/// </summary>
public static class AutoStart
{
    public const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run";
    public const string ValueName = "K87SPanel";

    public static bool IsEnabled()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(RunKey);
            return key?.GetValue(ValueName) is string;
        }
        catch
        {
            return false;
        }
    }

    public static string? CurrentCommand()
    {
        try
        {
            using var key = Registry.CurrentUser.OpenSubKey(RunKey);
            return key?.GetValue(ValueName) as string;
        }
        catch
        {
            return null;
        }
    }

    public static void Set(bool enabled)
    {
        using var key = Registry.CurrentUser.CreateSubKey(RunKey, writable: true)
                        ?? throw new InvalidOperationException("无法打开 HKCU Run 键");
        if (enabled)
        {
            var processPath = Environment.ProcessPath
                              ?? throw new InvalidOperationException("拿不到当前进程路径");
            var entryAssembly = System.Reflection.Assembly.GetEntryAssembly()?.Location;
            var command = BuildCommand(processPath, entryAssembly);
            key.SetValue(ValueName, command);
            Log.Info("startup", $"已写入开机自启：{command}");
        }
        else
        {
            key.DeleteValue(ValueName, throwOnMissingValue: false);
            Log.Info("startup", "已移除开机自启");
        }
    }

    /// <summary>Quoted command line stored in HKCU Run.</summary>
    public static string BuildCommand(string processPath, string? entryAssembly)
    {
        var isDotnetHost = string.Equals(Path.GetFileNameWithoutExtension(processPath), "dotnet",
            StringComparison.OrdinalIgnoreCase);
        return isDotnetHost && !string.IsNullOrWhiteSpace(entryAssembly)
            ? $"\"{processPath}\" \"{entryAssembly}\" --autostart"
            : $"\"{processPath}\" --autostart";
    }
}
