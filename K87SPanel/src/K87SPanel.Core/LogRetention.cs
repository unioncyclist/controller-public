namespace K87SPanel.Core;

/// <summary>
/// Retention rules for the daily JSONL logs. Kept free of file I/O so the "which files are
/// older than N days" decision is unit-testable without touching the disk.
/// </summary>
public static class LogRetention
{
    public const string Prefix = "panel-";
    public const string Extension = ".jsonl";

    /// <summary>Parses <c>panel-yyyyMMdd.jsonl</c> / <c>panel-yyyyMMdd.1.jsonl</c>.</summary>
    public static bool TryParseDate(string fileName, out DateOnly date)
    {
        date = default;
        if (string.IsNullOrEmpty(fileName)) return false;
        var name = Path.GetFileName(fileName);
        if (!name.StartsWith(Prefix, StringComparison.OrdinalIgnoreCase)) return false;
        if (!name.EndsWith(Extension, StringComparison.OrdinalIgnoreCase)) return false;

        // panel-20261205.jsonl or panel-20261205.1.jsonl (only one rotation generation)
        var core = name[Prefix.Length..^Extension.Length];
        var dot = core.IndexOf('.');
        var digits = dot >= 0 ? core[..dot] : core;
        if (dot >= 0 && core[(dot + 1)..] != "1") return false;
        if (digits.Length != 8 || !digits.All(char.IsAsciiDigit)) return false;

        return DateOnly.TryParseExact(digits, "yyyyMMdd", out date);
    }

    /// <summary>
    /// Files that fall outside the retention window. <paramref name="keepDays"/> counts today,
    /// so 7 keeps today plus the previous six days.
    /// </summary>
    public static IReadOnlyList<string> Expired(IEnumerable<string> fileNames, DateOnly today, int keepDays)
    {
        var keep = Math.Max(1, keepDays);
        var oldest = today.AddDays(-(keep - 1));
        var expired = new List<string>();
        foreach (var file in fileNames)
        {
            if (!TryParseDate(file, out var date)) continue;
            if (date < oldest) expired.Add(file);
        }
        return expired;
    }
}
