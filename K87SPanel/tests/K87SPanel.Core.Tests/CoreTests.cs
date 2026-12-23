using System.Text.Json;
using K87SPanel.Core;
using Xunit;

namespace K87SPanel.Core.Tests;

public class PanelProtocolTests
{
    [Theory]
    [InlineData("#P", typeof(StateRequest))]
    [InlineData("#V,55", typeof(VolumeCommand))]
    [InlineData("#M,1", typeof(SpeakerMuteCommand))]
    [InlineData("#Q,0", typeof(MicMuteCommand))]
    [InlineData("#D,+2", typeof(DeviceStepCommand))]
    [InlineData("#S,0", typeof(ScreenCommand))]
    [InlineData("#H,1,0,1", typeof(HealthReport))]
    [InlineData("#H,1,1,0,3", typeof(HealthReport))]
    public void Parses_known_lines(string line, Type expected)
    {
        Assert.True(PanelProtocol.TryParse(line, out var message));
        Assert.IsType(expected, message);
    }

    [Theory]
    [InlineData("#V,101")]
    [InlineData("#M,2")]
    [InlineData("#D,0")]
    [InlineData("#D,+10")]
    [InlineData("#S,3")]
    [InlineData("#H,1,0")]
    [InlineData("#H,1,2,0")]
    [InlineData("#H,1,0,1,4")]
    [InlineData("#H,1,0,1,3,0")]
    [InlineData("#X,1")]
    [InlineData("garbage")]
    [InlineData("")]
    public void Rejects_bad_lines(string line)
    {
        Assert.False(PanelProtocol.TryParse(line, out _));
    }

    [Fact]
    public void Health_report_exposes_fields()
    {
        Assert.True(PanelProtocol.TryParse("#H,1,0,1", out var message));
        var health = Assert.IsType<HealthReport>(message);
        Assert.True(health.Present);
        Assert.False(health.ScreenOff);
        Assert.True(health.AutoOn);
        Assert.Equal(0, health.Cause);   // 旧固件的 3 字段 = 没有原因
    }

    [Fact]
    public void Health_report_exposes_off_cause()
    {
        Assert.True(PanelProtocol.TryParse("#H,0,1,1,3", out var message));
        var health = Assert.IsType<HealthReport>(message);
        Assert.False(health.Present);
        Assert.True(health.ScreenOff);
        Assert.True(health.AutoOn);
        Assert.Equal(3, health.Cause);   // 3 = PC 熄屏（!X,0）
    }

    [Fact]
    public void Formats_match_the_firmware_contract()
    {
        Assert.Equal("!T,10000", PanelProtocol.PresenceDelayLine(10_000));
        Assert.Equal("!T,600000", PanelProtocol.PresenceDelayLine(999_999));
        Assert.Equal("!G,1", PanelProtocol.GameModeLine(true));
        Assert.Equal("!W,1", PanelProtocol.WakeReportLine(true));
        Assert.Equal("!X,1", PanelProtocol.DisplayStateLine(true));
        Assert.Equal("!X,0", PanelProtocol.DisplayStateLine(false));
        Assert.Equal("!V,42,1", PanelProtocol.VolumeLine(42, true));
        Assert.Equal("!Q,1,3", PanelProtocol.MicLine(true, 3));
        Assert.Equal("!D,2,5,SPKR", PanelProtocol.DeviceLine(2, 5, "spkr"));
        Assert.Equal("!E,D,2", PanelProtocol.ErrorLine("D", 2));
        Assert.Equal("!S,50,0,1,4,HEAD,1,2", PanelProtocol.SnapshotLine(50, false, 1, 4, "head", true, 2));
    }

    [Fact]
    public void Perf_frame_is_eight_fields()
    {
        var frame = new PerfSample(55, 9, 40, 0, 49, 3, 16, 1).ToFrame();
        Assert.Equal("$55,9,40,0,49,3,16,1", frame);
    }
}

public class ShortNameTests
{
    [Theory]
    [InlineData("扬声器 (Realtek)", "SPKR")]
    [InlineData("Headphones", "HEAD")]
    [InlineData("NVIDIA HDMI Output", "HDMI")]
    [InlineData("USB Audio Device", "USBC")]
    [InlineData("蓝牙耳机", "HEAD")]
    [InlineData("NAHIMIC", "NAHI")]
    public void Derives_known_names(string name, string expected)
    {
        Assert.Equal(expected, ShortNameMap.Derive(name));
    }

    [Theory]
    [InlineData(null, "????")]
    [InlineData("", "????")]
    [InlineData("!!!", "????")]
    [InlineData("ab", "AB  ")]
    [InlineData("my-device-name", "MYDE")]
    public void Sanitizes_to_four_chars(string? input, string expected)
    {
        Assert.Equal(expected, ShortNameMap.Sanitize(input));
    }

    [Fact]
    public void Overrides_win_by_endpoint_guid()
    {
        var overrides = new Dictionary<string, string> { ["{02effa0f-1111-2222-3333-444455556666}"] = "stud" };
        var id = "{0.0.0.00000000}.{02effa0f-1111-2222-3333-444455556666}";
        Assert.Equal("STUD", ShortNameMap.Resolve(id, "Speakers", overrides));
        Assert.Equal("SPKR", ShortNameMap.Resolve("{other}", "Speakers", overrides));
    }
}

public class ConfigTests
{
    [Fact]
    public void Normalize_clamps_and_cleans()
    {
        var cfg = new AppConfig
        {
            PresenceOffSeconds = 9999,
            ShortNames = new Dictionary<string, string> { ["{id}"] = "toolong" },
            GameMode = new GameModeConfig { EnableDelaySeconds = -5, DisableDelaySeconds = 9999 },
        };
        cfg.Normalize();
        Assert.Equal(600, cfg.PresenceOffSeconds);
        Assert.Equal("TOOL", cfg.ShortNames["{id}"]);
        Assert.Equal(0, cfg.GameMode.EnableDelaySeconds);
        Assert.Equal(600, cfg.GameMode.DisableDelaySeconds);
    }

    [Fact]
    public void Preset_payload_uses_service_names()
    {
        var preset = new LightingPreset { MainEffect = 6, MainColor = "#00ff00", SideEffect = 0, SideSpeed = 4 };
        var payload = preset.ToPayload();
        Assert.Equal("light-6", payload.Main["effect"]);
        Assert.Equal("#00ff00", payload.Main["color"]);
        Assert.Equal("flowing", payload.Side["effect"]);
        Assert.Equal(4, payload.Side["speed"]);
    }

    [Fact]
    public void Json_round_trip_keeps_settings()
    {
        var cfg = new AppConfig { PresenceOffSeconds = 42, Autostart = true };
        cfg.Normalize();
        var json = JsonSerializer.Serialize(cfg, JsonDefaults.Options);
        var back = JsonSerializer.Deserialize<AppConfig>(json, JsonDefaults.Options)!;
        Assert.Equal(42, back.PresenceOffSeconds);
        Assert.True(back.Autostart);
    }
}

public class GameMatcherTests
{
    private static GameEntry SteamGame() => new()
    {
        Name = "Truck",
        Source = "steam",
        InstallDir = @"C:\SteamLibrary\steamapps\common\Truck",
        ExeName = "truck.exe",
    };

    [Fact]
    public void Exact_path_beats_install_dir()
    {
        var entry = SteamGame();
        entry.ExePath = @"C:\SteamLibrary\steamapps\common\Truck\bin\truck.exe";
        var process = new ProcessInfo("truck", @"C:\SteamLibrary\steamapps\common\Truck\bin\truck.exe");
        Assert.Equal(4, GameMatcher.Score(entry, process));
    }

    [Fact]
    public void Install_dir_prefix_scores_three()
    {
        var process = new ProcessInfo("truck", @"C:\SteamLibrary\steamapps\common\Truck\bin\other.exe");
        Assert.Equal(3, GameMatcher.Score(SteamGame(), process));
    }

    [Fact]
    public void Bare_name_scores_two_and_is_case_insensitive()
    {
        var process = new ProcessInfo("Truck", @"D:\Portable\truck.exe");
        Assert.Equal(2, GameMatcher.Score(SteamGame(), process));
    }

    [Fact]
    public void Disabled_or_unrelated_scores_zero()
    {
        var disabled = SteamGame();
        disabled.Enabled = false;
        Assert.Equal(0, GameMatcher.Score(disabled, new ProcessInfo("truck", @"C:\SteamLibrary\steamapps\common\Truck\a.exe")));
        Assert.Equal(0, GameMatcher.Score(SteamGame(), new ProcessInfo("chrome", @"C:\Chrome\chrome.exe")));
    }
}

public class GameDetectorTests
{
    private sealed class Clock
    {
        public DateTimeOffset Now = new(2026, 12, 5, 10, 0, 0, TimeSpan.FromHours(8));
        public void Advance(int seconds) => Now = Now.AddSeconds(seconds);
    }

    private sealed class Processes : IProcessSource
    {
        public List<ProcessInfo> Items = new();
        public IReadOnlyList<ProcessInfo> Snapshot() => Items.ToArray();
    }

    [Fact]
    public void Enables_after_delay_and_disables_after_delay()
    {
        var clock = new Clock();
        var processes = new Processes();
        var detector = new GameDetector(
            () => new[] { new GameEntry { Name = "Truck", ExeName = "truck.exe", Enabled = true } },
            processes, () => clock.Now)
        { EnableDelaySeconds = 3, DisableDelaySeconds = 10 };

        processes.Items = new() { new ProcessInfo("truck", null) };
        detector.Tick();
        Assert.Equal(GameState.PendingEnable, detector.State);
        clock.Advance(3);
        detector.Tick();
        Assert.Equal(GameState.Active, detector.State);

        processes.Items = new();
        detector.Tick();
        Assert.Equal(GameState.PendingDisable, detector.State);
        clock.Advance(10);
        detector.Tick();
        Assert.Equal(GameState.Idle, detector.State);
    }

    [Fact]
    public void Pending_enable_is_cancelled_if_game_closes()
    {
        var clock = new Clock();
        var processes = new Processes { Items = new() { new ProcessInfo("truck", null) } };
        var detector = new GameDetector(
            () => new[] { new GameEntry { Name = "Truck", ExeName = "truck.exe" } },
            processes, () => clock.Now) { EnableDelaySeconds = 5 };

        detector.Tick();
        processes.Items = new();
        detector.Tick();
        Assert.Equal(GameState.Idle, detector.State);
    }

    [Fact]
    public void Pending_disable_is_cancelled_if_game_returns()
    {
        var clock = new Clock();
        var processes = new Processes { Items = new() { new ProcessInfo("truck", null) } };
        var detector = new GameDetector(
            () => new[] { new GameEntry { Name = "Truck", ExeName = "truck.exe" } },
            processes, () => clock.Now) { EnableDelaySeconds = 0, DisableDelaySeconds = 10 };

        detector.Tick();
        Assert.Equal(GameState.Active, detector.State);
        processes.Items = new();
        detector.Tick();
        Assert.Equal(GameState.PendingDisable, detector.State);

        processes.Items = new() { new ProcessInfo("truck", null) };
        detector.Tick();
        Assert.Equal(GameState.Active, detector.State);
    }

    [Fact]
    public void Paused_detector_stays_idle()
    {
        var clock = new Clock();
        var processes = new Processes { Items = new() { new ProcessInfo("truck", null) } };
        var detector = new GameDetector(
            () => new[] { new GameEntry { Name = "Truck", ExeName = "truck.exe" } },
            processes, () => clock.Now) { Paused = true };

        detector.Tick();
        Assert.Equal(GameState.Idle, detector.State);
    }
}

public class KeyboardSyncPolicyTests
{
    [Fact]
    public void Off_then_on_restores()
    {
        var policy = new KeyboardSyncPolicy { Enabled = true };
        Assert.Equal(KeyboardAction.TurnOff, policy.OnScreenOff());
        Assert.True(policy.OffPending);
        Assert.Equal(KeyboardAction.None, policy.OnScreenOff());
        Assert.Equal(KeyboardAction.Restore, policy.OnScreenOn());
        Assert.False(policy.OffPending);
    }

    [Fact]
    public void Game_mode_blocks_turn_off_and_restores_on_entry()
    {
        var policy = new KeyboardSyncPolicy { Enabled = true };
        policy.OnScreenOff();
        Assert.Equal(KeyboardAction.Restore, policy.OnGameModeEntered());
        policy.OnScreenOff();
        Assert.Equal(KeyboardAction.None, policy.OnScreenOff());
    }

    [Fact]
    public void Paused_or_disabled_does_nothing()
    {
        Assert.Equal(KeyboardAction.None, new KeyboardSyncPolicy { Paused = true }.OnScreenOff());
        Assert.Equal(KeyboardAction.None, new KeyboardSyncPolicy { Enabled = false }.OnScreenOff());
    }

    [Fact]
    public void Failed_restore_keeps_pending_for_retry()
    {
        var policy = new KeyboardSyncPolicy();
        policy.OnScreenOff();
        policy.MarkFailed();
        Assert.True(policy.OffPending);
    }
}

public class GameLibraryTests
{
    [Fact]
    public void Parses_each_library_path()
    {
        const string vdf = """
        "libraryfolders"
        {
            "0" { "path" "C:\\Program Files (x86)\\Steam" }
            "1" { "path" "D:\\SteamLibrary" }
        }
        """;
        var paths = GameLibrary.ParseLibraryPaths(vdf);
        Assert.Equal(new[] { @"C:\Program Files (x86)\Steam", @"D:\SteamLibrary" }, paths);
    }

    [Fact]
    public void Parses_an_epic_manifest()
    {
        const string json = """
        { "DisplayName": "Rocket League", "InstallLocation": "D:\\Epic\\RocketLeague",
          "LaunchExecutable": "Binaries\\Win64\\RocketLeague.exe", "AppName": "Sugar" }
        """;
        var entry = GameLibrary.ParseEpicManifest(json);
        Assert.NotNull(entry);
        Assert.Equal("Rocket League", entry!.Name);
        Assert.Equal("RocketLeague.exe", entry.ExeName);
        Assert.Equal("epic", entry.Source);
    }
}

public class LhmParserTests
{
    private const string Sample = """
    {
      "Text": "Sensor",
      "Children": [
        { "Text": "PC", "Children": [
          { "Text": "AMD Ryzen 7 5800H", "Children": [
            { "Text": "Temperatures", "Children": [ { "Text": "Core (Tctl/Tdie)", "Value": "54.1 °C" } ] },
            { "Text": "Load", "Children": [ { "Text": "CPU Total", "Value": "14.8 %" } ] },
            { "Text": "Powers", "Children": [ { "Text": "Package", "Value": "28.0 W" } ] }
          ] },
          { "Text": "NVIDIA GeForce RTX 3060", "Children": [
            { "Text": "Temperatures", "Children": [ { "Text": "GPU Core", "Value": "61.0 °C" } ] },
            { "Text": "Load", "Children": [
              { "Text": "GPU Core", "Value": "37.0 %" },
              { "Text": "GPU Memory", "Value": "22.5 %" }
            ] },
            { "Text": "Powers", "Children": [ { "Text": "GPU Package", "Value": "70.0 W" } ] },
            { "Text": "Data", "Children": [
              { "Text": "GPU Memory Used", "Value": "3000.0 MB" },
              { "Text": "GPU Memory Total", "Value": "12000.0 MB" }
            ] }
          ] },
          { "Text": "Total Memory", "Children": [
            { "Text": "Load", "Children": [ { "Text": "Memory", "Value": "63.0 %" } ] }
          ] }
        ] }
      ]
    }
    """;

    /// <summary>
    /// 台式机：核显（AMD Radeon(TM) Graphics）在 data.json 里排在独显前面。
    /// 旧实现逐项找“第一个匹配”，会拿到“独显温度 + 核显占用/功耗”的混搭数据。
    /// </summary>
    private const string DesktopSample = """
    {
      "Text": "Sensor",
      "Children": [
        { "Text": "PC", "Children": [
          { "Text": "AMD Ryzen 7 9700X", "Children": [
            { "Text": "Temperatures", "Children": [ { "Text": "Core (Tctl/Tdie)", "Value": "78.6 °C" } ] },
            { "Text": "Load", "Children": [ { "Text": "CPU Total", "Value": "34.5 %" } ] },
            { "Text": "Powers", "Children": [ { "Text": "Package", "Value": "106.1 W" } ] }
          ] },
          { "Text": "AMD Radeon(TM) Graphics", "Children": [
            { "Text": "Temperatures", "Children": [ { "Text": "GPU VR SoC", "Value": "52.0 °C" } ] },
            { "Text": "Load", "Children": [ { "Text": "GPU Core", "Value": "0.0 %" } ] },
            { "Text": "Powers", "Children": [ { "Text": "GPU Core", "Value": "6.0 W" } ] },
            { "Text": "Data", "Children": [
              { "Text": "GPU Memory Used", "Value": "41.0 MB" },
              { "Text": "GPU Memory Total", "Value": "512.0 MB" }
            ] }
          ] },
          { "Text": "AMD Radeon RX 9070 XT", "Children": [
            { "Text": "Temperatures", "Children": [
              { "Text": "GPU Core", "Value": "58.0 °C" },
              { "Text": "GPU Hot Spot", "Value": "84.0 °C" }
            ] },
            { "Text": "Load", "Children": [
              { "Text": "GPU Core", "Value": "100.0 %" },
              { "Text": "GPU Memory", "Value": "24.0 %" }
            ] },
            { "Text": "Powers", "Children": [ { "Text": "GPU Package", "Value": "327.0 W" } ] },
            { "Text": "Data", "Children": [
              { "Text": "GPU Memory Used", "Value": "5843.0 MB" },
              { "Text": "GPU Memory Total", "Value": "16304.0 MB" },
              { "Text": "D3D Dedicated Memory Used", "Value": "12143.6 MB" },
              { "Text": "D3D Dedicated Memory Total", "Value": "16191.5 MB" }
            ] }
          ] },
          { "Text": "Total Memory", "Children": [
            { "Text": "Load", "Children": [ { "Text": "Memory", "Value": "44.1 %" } ] }
          ] }
        ] }
      ]
    }
    """;

    [Fact]
    public void Prefers_the_discrete_gpu_for_every_metric()
    {
        var frame = LhmParser.Parse(DesktopSample);

        Assert.Equal(new PerfSample(79, 35, 58, 100, 44, 75, 106, 327), frame.Sample);
        Assert.Equal("AMD Radeon RX 9070 XT", frame.Sensors["gpuHardware"]);
        Assert.Contains("AMD Radeon RX 9070 XT", frame.Sensors["gpuLoad"]);
        Assert.Contains("AMD Radeon RX 9070 XT", frame.Sensors["gpuPower"]);
        // 显存取的是专用显存（D3D Dedicated），不是 Load/GPU Memory（显存控制器活动率）。
        Assert.Contains("D3D Dedicated Memory Used", frame.Sensors["vramLoad"]);
    }

    /// <summary>
    /// LHM 的 <c>Load / GPU Memory</c> 是显存控制器活动率（待机长期 0 %），不是占用率。
    /// 即使它存在，也必须用 D3D Dedicated Used/Total 算专用显存占用。
    /// </summary>
    [Fact]
    public void Vram_is_dedicated_memory_not_the_memory_controller_load()
    {
        var frame = LhmParser.Parse(DesktopSample);

        // Load/GPU Memory 写的是 24 %，厂商 GPU Memory 是 5843/16304 ≈ 36 %，
        // 只有 D3D Dedicated 12143.6/16191.5 = 75 % 才是任务管理器口径的专用显存占用。
        Assert.Equal(75, frame.Sample.VramLoad);
    }

    /// <summary>没有 D3D Dedicated 时退回厂商上报的专用 VRAM Used/Total（不是共享内存）。</summary>
    [Fact]
    public void Vram_falls_back_to_the_vendor_dedicated_memory_pair()
    {
        // 把两个 D3D 叶节点改名，模拟“LHM 没有 D3D 计数器”的机器（JSON 仍合法）。
        var sample = DesktopSample
            .Replace("\"D3D Dedicated Memory Used\"", "\"Dedicated Used (disabled)\"")
            .Replace("\"D3D Dedicated Memory Total\"", "\"Dedicated Total (disabled)\"");
        var frame = LhmParser.Parse(sample);

        Assert.Equal(36, frame.Sample.VramLoad);
        Assert.Contains("GPU Memory Used", frame.Sensors["vramLoad"]);
        Assert.DoesNotContain("D3D Dedicated", frame.Sensors["vramLoad"]);
    }

    /// <summary>只有显存控制器活动率、没有任何专用显存数据时必须报缺传感器，不能拿活动率冒充占用率。</summary>
    [Fact]
    public void Vram_is_missing_when_only_the_memory_controller_load_exists()
    {
        var sample = Sample.Replace("\"Text\": \"Data\"", "\"Text\": \"NotData\"");
        var ex = Assert.Throws<InvalidOperationException>(() => LhmParser.Parse(sample));
        Assert.Contains("显存占用（专用）", ex.Message);
    }

    [Fact]
    public void Uses_the_only_gpu_when_there_is_no_discrete_one()
    {
        // 只留核显的最小样本。
        const string sample = """
        {
          "Text": "Sensor",
          "Children": [
            { "Text": "PC", "Children": [
              { "Text": "AMD Ryzen 7 9700X", "Children": [
                { "Text": "Temperatures", "Children": [ { "Text": "Core (Tctl/Tdie)", "Value": "78.6 °C" } ] },
                { "Text": "Load", "Children": [ { "Text": "CPU Total", "Value": "34.5 %" } ] },
                { "Text": "Powers", "Children": [ { "Text": "Package", "Value": "106.1 W" } ] }
              ] },
              { "Text": "AMD Radeon(TM) Graphics", "Children": [
                { "Text": "Temperatures", "Children": [ { "Text": "GPU VR SoC", "Value": "52.0 °C" } ] },
                { "Text": "Load", "Children": [ { "Text": "GPU Core", "Value": "0.0 %" } ] },
                { "Text": "Powers", "Children": [ { "Text": "GPU Core", "Value": "6.0 W" } ] },
                { "Text": "Data", "Children": [
                  { "Text": "GPU Memory Used", "Value": "41.0 MB" },
                  { "Text": "GPU Memory Total", "Value": "512.0 MB" }
                ] }
              ] },
              { "Text": "Total Memory", "Children": [
                { "Text": "Load", "Children": [ { "Text": "Memory", "Value": "44.1 %" } ] }
              ] }
            ] }
          ]
        }
        """;

        var frame = LhmParser.Parse(sample);

        Assert.Equal(new PerfSample(79, 35, 52, 0, 44, 8, 106, 6), frame.Sample);
        Assert.Equal("AMD Radeon(TM) Graphics", frame.Sensors["gpuHardware"]);
    }

    [Fact]
    public void Falls_back_to_the_igpu_when_the_discrete_gpu_reports_no_temperature()
    {
        // 笔记本独显被省电关掉时 LHM 会给 "-"；此时整块退回核显，不与独显拼数据。
        var sample = DesktopSample.Replace("58.0 °C", "-");
        var frame = LhmParser.Parse(sample);

        Assert.Equal(52, frame.Sample.GpuTemp);
        Assert.Equal(0, frame.Sample.GpuLoad);
        Assert.Equal("AMD Radeon(TM) Graphics", frame.Sensors["gpuHardware"]);
    }

    [Fact]
    public void Produces_the_eight_field_frame()
    {
        var frame = LhmParser.Parse(Sample);
        Assert.Equal(new PerfSample(54, 15, 61, 37, 63, 25, 28, 70), frame.Sample);
        Assert.Equal("$54,15,61,37,63,25,28,70", frame.Sample.ToFrame());
        Assert.Contains("Tctl", frame.Sensors["cpuTemp"]);
    }

    [Fact]
    public void Reports_missing_sensors()
    {
        var broken = Sample.Replace("GPU Core", "Something Else");
        Assert.Throws<InvalidOperationException>(() => LhmParser.Parse(broken));
    }

    [Fact]
    public void Rounds_away_from_zero()
    {
        Assert.Equal(23, LhmParser.Metric("22.5 %"));
        Assert.Equal(-3, LhmParser.Metric("-2.5 W"));
    }
}

public class AutoStartTests
{
    [Fact]
    public void Published_exe_uses_its_own_path()
    {
        Assert.Equal("\"C:\\Apps\\K87SPanel.exe\" --autostart",
            AutoStart.BuildCommand(@"C:\Apps\K87SPanel.exe", @"C:\Apps\K87SPanel.dll"));
    }

    [Fact]
    public void Dotnet_host_keeps_the_assembly_argument()
    {
        Assert.Equal("\"C:\\dotnet\\dotnet.exe\" \"C:\\Apps\\K87SPanel.dll\" --autostart",
            AutoStart.BuildCommand(@"C:\dotnet\dotnet.exe", @"C:\Apps\K87SPanel.dll"));
    }
}

public class KeepAwakePolicyTests
{
    private static KeepAwakeAction Decide(
        bool? present = true,
        double ageSeconds = 1,
        double absenceSeconds = 3600,
        bool displayKnown = true,
        bool displayOn = true,
        bool paused = false,
        bool game = false,
        bool enabled = true,
        bool suppressInGame = true)
    {
        var policy = new KeepAwakePolicy { Enabled = enabled, SuppressInGameMode = suppressInGame };
        return policy.Decide(present, TimeSpan.FromSeconds(ageSeconds),
            TimeSpan.FromSeconds(absenceSeconds), displayKnown, displayOn, paused, game);
    }

    [Fact]
    public void Someone_present_holds_the_display_on()
    {
        Assert.Equal(KeepAwakeAction.Hold, Decide());
    }

    [Fact]
    public void No_presence_report_releases()
    {
        Assert.Equal(KeepAwakeAction.Release, Decide(present: null));
    }

    [Fact]
    public void Empty_room_releases()
    {
        Assert.Equal(KeepAwakeAction.Release, Decide(present: false));
    }

    [Theory]
    [InlineData(5, KeepAwakeAction.Hold)]      // 人在信号短暂抖动：还留在宽限里
    [InlineData(12, KeepAwakeAction.Release)]  // 超过 10 s 宽限才算真的走了
    public void Brief_presence_drop_is_tolerated(double absenceSeconds, KeepAwakeAction expected)
    {
        Assert.Equal(expected, Decide(present: false, absenceSeconds: absenceSeconds));
    }

    [Theory]
    [InlineData(14, KeepAwakeAction.Hold)]     // 3 个 #H 心跳之内
    [InlineData(16, KeepAwakeAction.Release)]  // 超过 15 s = 过期
    public void Stale_presence_releases(double ageSeconds, KeepAwakeAction expected)
    {
        Assert.Equal(expected, Decide(ageSeconds: ageSeconds));
    }

    [Fact]
    public void Disabled_switch_releases()
    {
        Assert.Equal(KeepAwakeAction.Release, Decide(enabled: false));
    }

    [Fact]
    public void Paused_releases()
    {
        Assert.Equal(KeepAwakeAction.Release, Decide(paused: true));
    }

    [Fact]
    public void Game_mode_releases()
    {
        Assert.Equal(KeepAwakeAction.Release, Decide(game: true));
    }

    [Fact]
    public void Game_mode_can_be_allowed_by_config()
    {
        Assert.Equal(KeepAwakeAction.Hold, Decide(game: true, suppressInGame: false));
    }

    [Fact]
    public void Display_already_off_releases()
    {
        Assert.Equal(KeepAwakeAction.Release, Decide(displayKnown: true, displayOn: false));
    }

    [Fact]
    public void Unknown_display_state_is_treated_as_on()
    {
        // 启动后、第一条电源通知之前：默认是亮，且这个请求也叫不醒已经黑掉的屏。
        Assert.Equal(KeepAwakeAction.Hold, Decide(displayKnown: false, displayOn: true));
    }

    [Fact]
    public void Explicit_off_switches_win_over_presence()
    {
        Assert.Equal(KeepAwakeAction.Release, Decide(paused: true, game: true, present: true));
        Assert.Equal(KeepAwakeAction.Release, Decide(enabled: false, present: true));
    }
}

public class LogRetentionTests
{
    [Theory]
    [InlineData("panel-20261205.jsonl", 2026, 12, 5)]
    [InlineData("panel-20261205.1.jsonl", 2026, 12, 5)]
    [InlineData(@"C:\logs\panel-20260101.jsonl", 2026, 1, 1)]
    public void Parses_daily_log_names(string name, int y, int m, int d)
    {
        Assert.True(LogRetention.TryParseDate(name, out var date));
        Assert.Equal(new DateOnly(y, m, d), date);
    }

    [Theory]
    [InlineData("panel-2026125.jsonl")]      // 7 位
    [InlineData("panel-20261205.log")]       // 别的扩展名
    [InlineData("other-20261205.jsonl")]     // 别的前缀
    [InlineData("panel-20261205.2.jsonl")]   // 只认一代轮转
    [InlineData("panel-abcdefgh.jsonl")]
    [InlineData("")]
    public void Rejects_foreign_names(string name)
    {
        Assert.False(LogRetention.TryParseDate(name, out _));
    }

    [Fact]
    public void Keeps_seven_days_including_today()
    {
        var today = new DateOnly(2026, 12, 5);
        var files = new[]
        {
            "panel-20261127.jsonl",          // 8 天前 -> 删
            "panel-20261128.jsonl",          // 8 天前 -> 删
            "panel-20261129.jsonl",          // 第 7 天边界 -> 留
            "panel-20261204.jsonl",
            "panel-20261205.jsonl",
            "panel-20261205.1.jsonl",        // 轮转文件跟着当天一起留
            "notes.txt",                     // 非日志文件不动
        };

        var expired = LogRetention.Expired(files, today, 7);

        Assert.Equal(new[] { "panel-20261127.jsonl", "panel-20261128.jsonl" }, expired);
    }

    [Fact]
    public void Keep_days_is_clamped_to_one()
    {
        var today = new DateOnly(2026, 12, 5);
        var expired = LogRetention.Expired(
            new[] { "panel-20261204.jsonl", "panel-20261205.jsonl" }, today, 0);

        Assert.Equal(new[] { "panel-20261204.jsonl" }, expired);
    }
}
