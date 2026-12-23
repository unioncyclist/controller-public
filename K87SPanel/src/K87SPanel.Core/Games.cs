using System.Diagnostics;
using System.Text.RegularExpressions;

namespace K87SPanel.Core;

public sealed record ProcessInfo(string Name, string? Path)
{
    public override string ToString() => Name;
}

public interface IProcessSource
{
    IReadOnlyList<ProcessInfo> Snapshot();
}

public sealed class SystemProcessSource : IProcessSource
{
    private readonly Dictionary<int, string?> _pathCache = new();

    public IReadOnlyList<ProcessInfo> Snapshot()
    {
        var list = new List<ProcessInfo>(256);
        var alive = new HashSet<int>();
        foreach (var process in Process.GetProcesses())
        {
            try
            {
                alive.Add(process.Id);
                if (!_pathCache.TryGetValue(process.Id, out var path))
                {
                    path = ProcessPaths.TryGet(process.Id);
                    _pathCache[process.Id] = path;
                }
                list.Add(new ProcessInfo(process.ProcessName, path));
            }
            catch
            {
                list.Add(new ProcessInfo(process.ProcessName, null));
            }
            finally
            {
                process.Dispose();
            }
        }

        if (_pathCache.Count > 600)
        {
            foreach (var dead in _pathCache.Keys.Where(id => !alive.Contains(id)).ToList())
                _pathCache.Remove(dead);
        }
        return list;
    }
}

public static class ProcessPaths
{
    public static string? TryGet(int pid)
    {
        try
        {
            using var process = Process.GetProcessById(pid);
            return process.MainModule?.FileName;
        }
        catch
        {
            return null;
        }
    }
}

public static class GameMatcher
{
    /// <summary>Full path beats install-directory prefix beats bare executable name.</summary>
    public static int Score(GameEntry entry, ProcessInfo process)
    {
        if (!entry.Enabled) return 0;

        if (!string.IsNullOrWhiteSpace(entry.ExePath) && process.Path is { Length: > 0 } path)
        {
            if (string.Equals(Normalize(path), Normalize(entry.ExePath), StringComparison.OrdinalIgnoreCase))
                return 4;
        }

        if (!string.IsNullOrWhiteSpace(entry.InstallDir) && process.Path is { Length: > 0 } installPath)
        {
            var dir = Normalize(entry.InstallDir).TrimEnd('\\') + "\\";
            if (Normalize(installPath).StartsWith(dir, StringComparison.OrdinalIgnoreCase))
                return 3;
        }

        if (!string.IsNullOrWhiteSpace(entry.ExeName))
        {
            var wanted = Path.GetFileNameWithoutExtension(entry.ExeName.Trim());
            if (string.Equals(process.Name, wanted, StringComparison.OrdinalIgnoreCase))
                return 2;
        }

        return 0;
    }

    public static (GameEntry? Entry, int Score) Best(IEnumerable<GameEntry> games, IReadOnlyList<ProcessInfo> processes)
    {
        GameEntry? best = null;
        var bestScore = 0;
        foreach (var game in games)
        {
            foreach (var process in processes)
            {
                var score = Score(game, process);
                if (score > bestScore)
                {
                    bestScore = score;
                    best = game;
                }
            }
        }
        return (best, bestScore);
    }

    private static string Normalize(string path)
    {
        try { return Path.GetFullPath(path); }
        catch { return path; }
    }
}

public enum GameState
{
    Idle,
    PendingEnable,
    Active,
    PendingDisable,
}

/// <summary>
/// ReplayMate-style four-state detector: a game must stay matched for the enable
/// delay before activating, and stay gone for the disable delay before clearing.
/// Any change of mind cancels the pending transition.
/// </summary>
public sealed class GameDetector
{
    private readonly Func<IEnumerable<GameEntry>> _games;
    private readonly IProcessSource _processes;
    private readonly Func<DateTimeOffset> _clock;

    private DateTimeOffset _pendingSince;
    private int _pollCount;

    public GameState State { get; private set; } = GameState.Idle;
    public GameEntry? ActiveGame { get; private set; }
    public int EnableDelaySeconds { get; set; } = 3;
    public int DisableDelaySeconds { get; set; } = 10;
    public bool Paused { get; set; }
    public IReadOnlyList<ProcessInfo> LastProcesses { get; private set; } = Array.Empty<ProcessInfo>();

    public event Action? Changed;

    public GameDetector(Func<IEnumerable<GameEntry>> games, IProcessSource processes, Func<DateTimeOffset>? clock = null)
    {
        _games = games;
        _processes = processes;
        _clock = clock ?? (() => DateTimeOffset.Now);
    }

    /// <summary>Returns the running process list so the UI can offer a "add running game" picker.</summary>
    public IReadOnlyList<ProcessInfo> Tick()
    {
        var now = _clock();
        var processes = _processes.Snapshot();
        LastProcesses = processes;
        _pollCount++;

        var (best, score) = GameMatcher.Best(_games(), processes);
        var matched = score > 0;

        switch (State)
        {
            case GameState.Idle:
                if (Paused) break;
                if (matched)
                {
                    if (Math.Max(0, EnableDelaySeconds) == 0) Transition(GameState.Active, now, best);
                    else Transition(GameState.PendingEnable, now, best);
                }
                break;

            case GameState.PendingEnable:
                if (Paused || !matched) Transition(GameState.Idle, now, null);
                else if ((now - _pendingSince).TotalSeconds >= Math.Max(0, EnableDelaySeconds))
                    Transition(GameState.Active, now, best);
                else if (best != ActiveGame) ActiveGame = best;
                break;

            case GameState.Active:
                if (Paused) Transition(GameState.Idle, now, null);
                else if (!matched)
                {
                    if (Math.Max(0, DisableDelaySeconds) == 0) Transition(GameState.Idle, now, null);
                    else Transition(GameState.PendingDisable, now, ActiveGame);
                }
                else if (best != ActiveGame) { ActiveGame = best; Changed?.Invoke(); }
                break;

            case GameState.PendingDisable:
                if (Paused) Transition(GameState.Idle, now, null);
                else if (matched) Transition(GameState.Active, now, best);
                else if ((now - _pendingSince).TotalSeconds >= Math.Max(0, DisableDelaySeconds))
                    Transition(GameState.Idle, now, null);
                break;
        }

        return processes;
    }

    /// <summary>Forces the detector back to idle, e.g. when the user pauses automation.</summary>
    public void Reset()
    {
        if (State == GameState.Idle && ActiveGame is null) return;
        Transition(GameState.Idle, _clock(), null);
    }

    private void Transition(GameState state, DateTimeOffset now, GameEntry? game)
    {
        State = state;
        ActiveGame = game;
        _pendingSince = now;
        Changed?.Invoke();
    }

    public int PollCount => _pollCount;
}

public sealed class GameLibrary
{
    private readonly Func<AppConfig> _config;

    public GameLibrary(Func<AppConfig> config) => _config = config;

    /// <summary>Steam libraries discovered from the registry and every libraryfolders.vdf.</summary>
    public static IReadOnlyList<string> FindSteamLibraries()
    {
        var roots = new List<string>();
        var steamPath = SteamInstallPath();
        if (steamPath is null) return roots;
        roots.Add(steamPath);

        var vdf = Path.Combine(steamPath, "steamapps", "libraryfolders.vdf");
        if (!File.Exists(vdf)) return roots;
        try
        {
            roots.AddRange(ParseLibraryPaths(File.ReadAllText(vdf)));
        }
        catch (Exception ex)
        {
            Log.Warn("games", $"Steam libraryfolders 读取失败：{ex.Message}");
        }
        return roots.Distinct(StringComparer.OrdinalIgnoreCase).ToList();
    }

    /// <summary>libraryfolders.vdf: every "path" value is another Steam library root.</summary>
    public static IReadOnlyList<string> ParseLibraryPaths(string vdf)
    {
        var paths = new List<string>();
        foreach (Match match in Regex.Matches(vdf, "\"path\"\\s+\"([^\"]+)\""))
        {
            var path = match.Groups[1].Value.Replace("\\\\", "\\");
            if (!string.IsNullOrWhiteSpace(path)) paths.Add(path);
        }
        return paths;
    }

    public static string? SteamInstallPath()
    {
        try
        {
            using var key = Microsoft.Win32.Registry.CurrentUser.OpenSubKey(@"Software\Valve\Steam");
            var path = key?.GetValue("SteamPath") as string;
            if (!string.IsNullOrWhiteSpace(path) && Directory.Exists(path))
                return Path.GetFullPath(path);
        }
        catch { /* registry missing */ }
        return null;
    }

    public List<GameEntry> ScanSteam()
    {
        var result = new List<GameEntry>();
        foreach (var library in FindSteamLibraries())
        {
            var apps = Path.Combine(library, "steamapps");
            if (!Directory.Exists(apps)) continue;
            foreach (var manifest in Directory.EnumerateFiles(apps, "appmanifest_*.acf"))
            {
                try
                {
                    var text = File.ReadAllText(manifest);
                    var name = Match(text, "\"name\"\\s+\"([^\"]*)\"");
                    var installDir = Match(text, "\"installdir\"\\s+\"([^\"]*)\"");
                    var appId = Regex.Match(Path.GetFileNameWithoutExtension(manifest), @"appmanifest_(\d+)").Groups[1].Value;
                    if (string.IsNullOrWhiteSpace(name) || string.IsNullOrWhiteSpace(installDir)) continue;
                    var full = Path.Combine(apps, "common", installDir);
                    if (!Directory.Exists(full)) continue;
                    result.Add(new GameEntry
                    {
                        Name = name,
                        Source = "steam",
                        AppId = appId,
                        InstallDir = full,
                    });
                }
                catch (Exception ex)
                {
                    Log.Warn("games", $"Steam manifest 读取失败 {Path.GetFileName(manifest)}：{ex.Message}");
                }
            }
        }
        return result.OrderBy(g => g.Name, StringComparer.OrdinalIgnoreCase).ToList();
    }

    public List<GameEntry> ScanEpic()
    {
        var result = new List<GameEntry>();
        var manifests = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData),
            "Epic", "EpicGamesLauncher", "Data", "Manifests");
        if (!Directory.Exists(manifests)) return result;

        foreach (var file in Directory.EnumerateFiles(manifests, "*.item"))
        {
            try
            {
                var entry = ParseEpicManifest(File.ReadAllText(file));
                if (entry is not null) result.Add(entry);
            }
            catch (Exception ex)
            {
                Log.Warn("games", $"Epic manifest 读取失败 {Path.GetFileName(file)}：{ex.Message}");
            }
        }
        return result.OrderBy(g => g.Name, StringComparer.OrdinalIgnoreCase).ToList();
    }

    /// <summary>An Epic .item manifest is JSON with DisplayName/InstallLocation/LaunchExecutable.</summary>
    public static GameEntry? ParseEpicManifest(string json)
    {
        using var doc = System.Text.Json.JsonDocument.Parse(json);
        var root = doc.RootElement;
        var name = Str(root, "DisplayName");
        var location = Str(root, "InstallLocation");
        if (string.IsNullOrWhiteSpace(name) || string.IsNullOrWhiteSpace(location)) return null;
        var executable = Str(root, "LaunchExecutable");
        return new GameEntry
        {
            Name = name!,
            Source = "epic",
            AppId = Str(root, "AppName"),
            InstallDir = location,
            ExeName = string.IsNullOrWhiteSpace(executable) ? null : Path.GetFileName(executable),
        };
    }

    /// <summary>Custom roots: a Steam-style library (has steamapps) is scanned as such.</summary>
    public List<GameEntry> ScanCustomRoots()
    {
        var result = new List<GameEntry>();
        foreach (var root in _config().LibraryRoots)
        {
            var apps = Path.Combine(root, "steamapps");
            if (!Directory.Exists(apps)) continue;
            foreach (var manifest in Directory.EnumerateFiles(apps, "appmanifest_*.acf"))
            {
                try
                {
                    var text = File.ReadAllText(manifest);
                    var name = Match(text, "\"name\"\\s+\"([^\"]*)\"");
                    var installDir = Match(text, "\"installdir\"\\s+\"([^\"]*)\"");
                    var full = Path.Combine(apps, "common", installDir);
                    if (string.IsNullOrWhiteSpace(name) || !Directory.Exists(full)) continue;
                    result.Add(new GameEntry { Name = name, Source = "custom", InstallDir = full });
                }
                catch { /* skip broken manifest */ }
            }
        }
        return result;
    }

    /// <summary>Adds new entries and refreshes disappearances without duplicating by (source, appid/path).</summary>
    public static int Merge(List<GameEntry> target, IEnumerable<GameEntry> scanned)
    {
        var added = 0;
        foreach (var entry in scanned)
        {
            var key = Key(entry);
            if (target.Any(existing => Key(existing) == key)) continue;
            target.Add(entry);
            added++;
        }
        return added;
    }

    private static string Key(GameEntry entry) =>
        (entry.Source + "|" + (entry.AppId ?? entry.InstallDir ?? entry.ExePath ?? entry.Name)).ToLowerInvariant();

    private static string Match(string text, string pattern)
    {
        var m = Regex.Match(text, pattern, RegexOptions.IgnoreCase);
        return m.Success ? m.Groups[1].Value : "";
    }

    private static string? Str(System.Text.Json.JsonElement element, string property) =>
        element.TryGetProperty(property, out var value) && value.ValueKind == System.Text.Json.JsonValueKind.String
            ? value.GetString()
            : null;
}
