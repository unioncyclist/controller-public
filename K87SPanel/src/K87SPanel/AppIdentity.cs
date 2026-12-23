using System.Runtime.InteropServices;
using Microsoft.Win32;
using K87SPanel.Core;

namespace K87SPanel;

/// <summary>
/// Gives the process a stable AppUserModelID and a display name so Windows
/// notifications/taskbar say "K87S Panel" instead of the hosting ".NET Host".
/// </summary>
public static class AppIdentity
{
    public const string AppUserModelId = "K87S.Panel";
    public const string DisplayName = "K87S Panel";

    public static void Apply()
    {
        try
        {
            _ = SetCurrentProcessExplicitAppUserModelID(AppUserModelId);
        }
        catch (Exception ex)
        {
            Log.Warn("app", $"设置 AppUserModelID 失败：{ex.Message}");
        }

        try
        {
            using var key = Registry.CurrentUser.CreateSubKey(
                @"Software\Classes\AppUserModelId\" + AppUserModelId, writable: true);
            key.SetValue("DisplayName", DisplayName);
            key.SetValue("ShowInSettings", 1, RegistryValueKind.DWord);
        }
        catch (Exception ex)
        {
            Log.Warn("app", $"注册通知显示名失败：{ex.Message}");
        }
    }

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, PreserveSig = true)]
    private static extern int SetCurrentProcessExplicitAppUserModelID(string appId);
}
