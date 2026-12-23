using System.IO;
using System.Net.Http;
using System.Text;
using K87SPanel.Core;

namespace K87SPanel;

/// <summary>
/// Read-only diagnostics: no COM port is opened, no keyboard write, no DPMS.
/// `--selftest` prints nothing to the console (WinExe), so the report is written to
/// %LOCALAPPDATA%\K87SPanel\selftest.txt and also shown in the log.
/// </summary>
public static class SelfTest
{
    public static async Task<string> RunAsync()
    {
        var sb = new StringBuilder();
        void Line(string text) => sb.AppendLine(text);

        Line($"K87S Panel 自检  {DateTimeOffset.Now:yyyy-MM-dd HH:mm:ss zzz}");
        Line(new string('-', 60));

        Line("[配置]");
        try
        {
            var config = new ConfigStore().Config;
            Line($"  文件: {AppPaths.ConfigFile}（{(File.Exists(AppPaths.ConfigFile) ? "存在" : "不存在，将用默认值")}）");
            Line($"  无人延时: {config.PresenceOffSeconds} s；游戏: {config.Games.Count} 条；短名覆盖: {config.ShortNames.Count} 条");
        }
        catch (Exception ex)
        {
            Line($"  读取失败: {ex.Message}");
        }

        Line("[串口]");
        var ports = PanelPortFinder.AllPorts();
        Line($"  可用串口: {(ports.Count == 0 ? "无" : string.Join(", ", ports))}");
        var panelPort = PanelPortFinder.Find();
        Line($"  面板 VID_1209&PID_0001&MI_00: {panelPort ?? "未找到（检查 USB 与驱动）"}");

        Line("[键盘服务]");
        try
        {
            using var keyboard = new KeyboardClient();
            var healthy = await keyboard.HealthAsync().ConfigureAwait(false);
            Line($"  /v1/health: {(healthy ? "在线" : "离线（启动应用会自动拉起）")}");
            Line($"  token: {(keyboard.ReadToken() is null ? "缺失" : "存在")}");
            if (healthy)
            {
                var connected = await keyboard.IsDeviceConnectedAsync().ConfigureAwait(false);
                Line($"  键盘设备: {(connected ? "在线" : "未连接")}");
            }
        }
        catch (Exception ex)
        {
            Line($"  检查失败: {ex.Message}");
        }

        Line("[LHM]");
        try
        {
            using var http = new HttpClient { Timeout = TimeSpan.FromSeconds(3) };
            var json = await http.GetStringAsync("http://localhost:8085/data.json").ConfigureAwait(false);
            var frame = LhmParser.Parse(json);
            Line($"  data.json: 在线");
            Line($"  帧: {frame.Sample.ToFrame()}");
            Line($"  CPU 温度来源: {frame.Sensors["cpuTemp"]}");
            Line($"  GPU（已选）: {frame.Sensors["gpuHardware"]}");
            Line($"  GPU 温度来源: {frame.Sensors["gpuTemp"]}");
            Line($"  GPU 占用来源: {frame.Sensors["gpuLoad"]}");
            Line($"  GPU 功耗来源: {frame.Sensors["gpuPower"]}");
            Line($"  显存来源: {frame.Sensors["vramLoad"]}");
        }
        catch (Exception ex)
        {
            Line($"  data.json: 失败（{ex.Message}）");
        }

        Line("[Steam / Epic]");
        try
        {
            var libs = GameLibrary.FindSteamLibraries();
            Line($"  Steam 库: {(libs.Count == 0 ? "未发现" : string.Join(" | ", libs))}");
            var library = new GameLibrary(() => new AppConfig());
            var steam = library.ScanSteam();
            Line($"  Steam 游戏: {steam.Count} 个");
            foreach (var game in steam.Take(5)) Line($"    - {game.Name}");
            var epic = library.ScanEpic();
            Line($"  Epic 游戏: {epic.Count} 个");
        }
        catch (Exception ex)
        {
            Line($"  扫描失败: {ex.Message}");
        }

        Line("[音频]");
        try
        {
            var audio = new AudioService(() => new Dictionary<string, string>());
            var devices = audio.GetRenderDevices();
            Line($"  输出设备: {devices.Count} 个");
            foreach (var device in devices)
                Line($"    {device.Index}: [{device.Short}] {device.Name}{(device.IsDefault ? "  (默认)" : "")}");
            var volume = audio.GetRenderVolume();
            Line($"  当前音量: {volume.Volume}%{(volume.Mute ? "（静音）" : "")}");
        }
        catch (Exception ex)
        {
            Line($"  音频检查失败: {ex.Message}");
        }

        Line("[显示]");
        try
        {
            using var display = new DisplayPower();
            Line($"  消息窗口: {(display.Available ? "可用" : "不可用")}");
        }
        catch (Exception ex)
        {
            Line($"  检查失败: {ex.Message}");
        }

        Line(new string('-', 60));
        return sb.ToString();
    }

    public static void Write(string report)
    {
        try
        {
            AppPaths.EnsureCreated();
            var path = Path.Combine(AppPaths.Root, "selftest.txt");
            File.WriteAllText(path, report, Encoding.UTF8);
            Log.Info("selftest", $"自检报告写入 {path}");
        }
        catch (Exception ex)
        {
            Log.Error("selftest", $"写自检报告失败：{ex.Message}");
        }
    }
}
