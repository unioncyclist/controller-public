using System.Text.Json;
using System.Text.Json.Serialization;

namespace K87SPanel.Core;

/// <summary>Filesystem locations owned by the panel app (never inside the repo).</summary>
public static class AppPaths
{
    public static string Root { get; } = Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "K87SPanel");

    public static string ConfigFile => Path.Combine(Root, "config.json");
    public static string StateFile => Path.Combine(Root, "state.json");
    public static string LogDirectory => Path.Combine(Root, "logs");

    public static void EnsureCreated()
    {
        Directory.CreateDirectory(Root);
        Directory.CreateDirectory(LogDirectory);
    }
}

public static class JsonDefaults
{
    public static readonly JsonSerializerOptions Options = new()
    {
        PropertyNamingPolicy = JsonNamingPolicy.CamelCase,
        PropertyNameCaseInsensitive = true,
        WriteIndented = true,
        DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull,
        ReadCommentHandling = JsonCommentHandling.Skip,
        AllowTrailingCommas = true,
    };
}

/// <summary>Lighting fields written back after the screen wakes. Null = leave that field alone.</summary>
public sealed class LightingPreset
{
    public int? MainEffect { get; set; }
    public int? MainBrightness { get; set; } = 100;
    public int? MainSpeed { get; set; }
    public int? MainDirection { get; set; }
    public string? MainColor { get; set; }

    public int? SideEffect { get; set; } = 0;
    public int? SideBrightness { get; set; } = 100;
    public int? SideSpeed { get; set; } = 4;

    public JsonObjectPatch ToPayload()
    {
        var main = new Dictionary<string, object?>();
        if (MainEffect is int me) main["effect"] = $"light-{me}";
        if (MainBrightness is int mb) main["brightness"] = mb;
        if (MainSpeed is int ms) main["speed"] = ms;
        if (MainDirection is int md) main["direction"] = md;
        if (!string.IsNullOrWhiteSpace(MainColor)) main["color"] = MainColor;

        var side = new Dictionary<string, object?>();
        if (SideEffect is int se) side["effect"] = SideEffectName(se);
        if (SideBrightness is int sb) side["brightness"] = sb;
        if (SideSpeed is int ss) side["speed"] = ss;

        return new JsonObjectPatch(main, side);
    }

    public static string SideEffectName(int code) => code switch
    {
        0 => "flowing",
        1 => "neon",
        2 => "constant",
        3 => "breathing",
        4 => "off",
        _ => "flowing",
    };

    public static int SideEffectCode(string name) => name switch
    {
        "flowing" => 0,
        "neon" => 1,
        "constant" => 2,
        "breathing" => 3,
        "off" => 4,
        _ => 0,
    };
}

public sealed record JsonObjectPatch(Dictionary<string, object?> Main, Dictionary<string, object?> Side);

public sealed class KeyboardConfig
{
    public bool SyncScreen { get; set; } = true;
    /// <summary>Write the common preset when the keyboard (re)connects, e.g. after a power cycle.</summary>
    public bool ApplyPresetOnConnect { get; set; } = true;
    /// <summary>After a screen-off request, wait this long before sending keyboard HID writes.</summary>
    public int ScreenOffHidDelaySeconds { get; set; } = 5;
    public LightingPreset RestorePreset { get; set; } = new();
}

public sealed class GameModeConfig
{
    public bool SuppressDpms { get; set; } = true;
    public bool SuppressKeyboard { get; set; } = true;
    public bool SuppressHid { get; set; } = true;
    public bool KeepPanelOn { get; set; } = true;
    /// <summary>游戏期间不要用"人在"去阻止熄屏（默认开，与其它抑制项对称）。</summary>
    public bool SuppressKeepAwake { get; set; } = true;
    public int EnableDelaySeconds { get; set; } = 3;
    public int DisableDelaySeconds { get; set; } = 10;
}

public sealed class GameEntry
{
    public string Name { get; set; } = "";
    public string Source { get; set; } = "manual"; // steam | epic | manual | running
    public string? AppId { get; set; }
    public string? ExeName { get; set; }
    public string? InstallDir { get; set; }
    public string? ExePath { get; set; }
    public bool Enabled { get; set; } = true;

    public bool HasMatchTarget =>
        !string.IsNullOrWhiteSpace(ExePath) || !string.IsNullOrWhiteSpace(InstallDir);
}

public sealed class AppConfig
{
    public int Version { get; set; } = 1;
    public int PresenceOffSeconds { get; set; } = 10;
    public KeyboardConfig Keyboard { get; set; } = new();
    public Dictionary<string, string> ShortNames { get; set; } = new(StringComparer.OrdinalIgnoreCase);
    public List<GameEntry> Games { get; set; } = new();
    public GameModeConfig GameMode { get; set; } = new();
    public List<string> LibraryRoots { get; set; } = new();
    public bool Autostart { get; set; }
    /// <summary>默认关闭：手动启动时显示窗口；开机自启本来就走 --autostart 静默。</summary>
    public bool LaunchMinimized { get; set; }
    public string? PanelPort { get; set; }
    public string? PythonPath { get; set; }
    public string? ServiceScript { get; set; }
    public bool Paused { get; set; }

    /// <summary>有人在时阻止 Windows 空闲熄屏（持有显示请求；不是输入模拟）。</summary>
    public bool KeepAwakeEnabled { get; set; } = true;

    public void Normalize()
    {
        Version = 1;
        PresenceOffSeconds = Math.Clamp(PresenceOffSeconds, 1, 600);
        Keyboard ??= new KeyboardConfig();
        Keyboard.RestorePreset ??= new LightingPreset();
        Keyboard.ScreenOffHidDelaySeconds = Math.Clamp(Keyboard.ScreenOffHidDelaySeconds, 0, 30);
        var p = Keyboard.RestorePreset;
        p.MainBrightness = p.MainBrightness is int mb ? Math.Clamp(mb, 0, 100) : null;
        p.MainSpeed = p.MainSpeed is int ms ? Math.Clamp(ms, 0, 4) : null;
        p.MainDirection = p.MainDirection is int md ? Math.Clamp(md, 0, 1) : null;
        p.MainEffect = p.MainEffect is int me ? Math.Clamp(me, 0, 22) : null;
        if (p.MainColor is string c && !IsHexColor(c)) p.MainColor = null;
        p.SideBrightness = p.SideBrightness is int sb ? Math.Clamp(sb, 0, 100) : null;
        p.SideSpeed = p.SideSpeed is int ss ? Math.Clamp(ss, 0, 4) : null;
        p.SideEffect = p.SideEffect is int se ? Math.Clamp(se, 0, 4) : null;

        GameMode ??= new GameModeConfig();
        GameMode.EnableDelaySeconds = Math.Clamp(GameMode.EnableDelaySeconds, 0, 300);
        GameMode.DisableDelaySeconds = Math.Clamp(GameMode.DisableDelaySeconds, 0, 600);

        ShortNames = new Dictionary<string, string>(
            (ShortNames ?? new()).Where(kv => !string.IsNullOrWhiteSpace(kv.Key))
                .Select(kv => new KeyValuePair<string, string>(kv.Key, ShortNameMap.Sanitize(kv.Value))),
            StringComparer.OrdinalIgnoreCase);

        Games ??= new List<GameEntry>();
        foreach (var g in Games)
        {
            g.Name = (g.Name ?? "").Trim();
            g.Source = string.IsNullOrWhiteSpace(g.Source) ? "manual" : g.Source.Trim().ToLowerInvariant();
            g.ExeName = string.IsNullOrWhiteSpace(g.ExeName) ? null : g.ExeName.Trim();
            g.InstallDir = string.IsNullOrWhiteSpace(g.InstallDir) ?null : g.InstallDir.Trim();
            g.ExePath = string.IsNullOrWhiteSpace(g.ExePath) ? null : g.ExePath.Trim();
        }

        LibraryRoots = (LibraryRoots ?? new())
            .Where(r => !string.IsNullOrWhiteSpace(r))
            .Select(r => r.Trim().TrimEnd('\\'))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .ToList();
    }

    private static bool IsHexColor(string value) =>
        System.Text.RegularExpressions.Regex.IsMatch(value, "^#[0-9a-fA-F]{6}$");
}

public sealed class AppState
{
    /// <summary>True when the app turned the keyboard off and has not restored it yet.</summary>
    public bool KeyboardOffPending { get; set; }
    public DateTimeOffset? KeyboardOffAt { get; set; }
    public DateTimeOffset? LastExit { get; set; }

    public static AppState Load(string path)
    {
        try
        {
            if (!File.Exists(path)) return new AppState();
            var json = File.ReadAllText(path);
            return JsonSerializer.Deserialize<AppState>(json, JsonDefaults.Options) ?? new AppState();
        }
        catch
        {
            return new AppState();
        }
    }

    public void Save(string path)
    {
        StateStore.WriteAtomic(path, JsonSerializer.Serialize(this, JsonDefaults.Options));
    }
}

public sealed class ConfigStore
{
    public AppConfig Config { get; private set; }
    public string Path { get; }
    public event Action? Changed;

    public ConfigStore(string? path = null)
    {
        Path = path ?? AppPaths.ConfigFile;
        Config = Load();
    }

    private AppConfig Load()
    {
        try
        {
            if (File.Exists(Path))
            {
                var json = File.ReadAllText(Path);
                var cfg = JsonSerializer.Deserialize<AppConfig>(json, JsonDefaults.Options) ?? new AppConfig();
                cfg.Normalize();
                return cfg;
            }
        }
        catch (Exception ex)
        {
            Log.Warn("config", $"配置读取失败，使用默认值：{ex.Message}");
        }

        var fresh = new AppConfig();
        fresh.Normalize();
        return fresh;
    }

    public void Save()
    {
        Config.Normalize();
        StateStore.WriteAtomic(Path, JsonSerializer.Serialize(Config, JsonDefaults.Options));
        Changed?.Invoke();
    }
}

public static class StateStore
{
    public static void WriteAtomic(string path, string content)
    {
        var dir = Path.GetDirectoryName(path);
        if (!string.IsNullOrEmpty(dir)) Directory.CreateDirectory(dir);
        var tmp = path + ".tmp";
        File.WriteAllText(tmp, content);
        File.Move(tmp, path, overwrite: true);
    }
}
