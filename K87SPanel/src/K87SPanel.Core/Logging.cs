using System.Text;
using System.Text.Json.Serialization;

namespace K87SPanel.Core;

public sealed record LogEntry(
    DateTimeOffset At,
    string Level,
    string Area,
    string Message,
    [property: JsonIgnore] long Seq = 0)
{
    public string Line => $"{At:HH:mm:ss.fff} {Level,-5} {Area,-10} {Message}";

    /// <summary>界面用：带日期，跨天的缓冲也能分清是哪一天。不写进 jsonl（保持文件格式不变）。</summary>
    [JsonIgnore]
    public string DatedLine => $"{At:MM-dd HH:mm:ss.fff} {Level,-5} {Area,-10} {Message}";
}

/// <summary>
/// In-memory ring buffer for the log page plus an append-only JSONL file.
/// The app never logs secrets (the service token is not written).
/// </summary>
public static class Log
{
    private const int Capacity = 800;

    /// <summary>保留最近 7 天（含今天）的日志文件。</summary>
    private const int RetentionDays = 7;

    /// <summary>单个按天文件超过 5 MB 就轮转成 <c>.1</c>，避免一次长时间运行把当天文件撑得过大。</summary>
    private const long MaxFileBytes = 5L * 1024 * 1024;

    private static readonly object FileGate = new();
    private static readonly LogBuffer Buffer = new(Capacity);
    private static DateOnly _maintainedDay = DateOnly.MinValue;

    public static event Action<LogEntry>? Appended;

    /// <summary>累计写入条数；日志页用它判断“有没有新行”，缓冲填满后仍然会增长。</summary>
    public static long Sequence => Buffer.Sequence;

    public static IReadOnlyList<LogEntry> Snapshot() => Buffer.Snapshot();

    /// <summary>取序号大于 <paramref name="exclusiveSeq"/> 的条目，并原子返回当前序号（见 <see cref="LogBuffer"/>）。</summary>
    public static IReadOnlyList<LogEntry> SnapshotSince(long exclusiveSeq, out long sequence)
        => Buffer.SnapshotSince(exclusiveSeq, out sequence);

    public static void Info(string area, string message) => Write("INFO", area, message);
    public static void Warn(string area, string message) => Write("WARN", area, message);
    public static void Error(string area, string message) => Write("ERROR", area, message);

    private static void Write(string level, string area, string message)
    {
        var entry = Buffer.Add(DateTimeOffset.Now, level, area, message);

        try
        {
            AppPaths.EnsureCreated();
            Maintain();
            AppendToFile(entry);
        }
        catch
        {
            // Logging must never take the app down.
        }

        try { Appended?.Invoke(entry); } catch { /* listener fault */ }
    }

    /// <summary>
    /// Deletes daily files outside the retention window. Cheap: runs at most once per day
    /// (the first log line of the session, or the first line after midnight).
    /// </summary>
    public static void Maintain()
    {
        var today = DateOnly.FromDateTime(DateTime.Now);
        lock (FileGate)
        {
            if (_maintainedDay == today) return;
            _maintainedDay = today;
            try
            {
                var files = Directory.GetFiles(AppPaths.LogDirectory,
                    LogRetention.Prefix + "*" + LogRetention.Extension);
                foreach (var file in LogRetention.Expired(files, today, RetentionDays))
                {
                    try { File.Delete(file); } catch { /* in use / already gone */ }
                }
            }
            catch
            {
                // A retention failure must not break logging either.
            }
        }
    }

    private static void AppendToFile(LogEntry entry)
    {
        var now = DateTime.Now;
        var name = LogRetention.Prefix + now.ToString("yyyyMMdd");
        var file = Path.Combine(AppPaths.LogDirectory, name + LogRetention.Extension);
        var json = System.Text.Json.JsonSerializer.Serialize(entry);

        lock (FileGate)
        {
            // Rotate a single generation so one pathological day cannot grow forever.
            if (File.Exists(file) && new FileInfo(file).Length > MaxFileBytes)
            {
                var roll = Path.Combine(AppPaths.LogDirectory, name + ".1" + LogRetention.Extension);
                try { File.Move(file, roll, overwrite: true); } catch { /* keep appending */ }
            }
            File.AppendAllText(file, json + Environment.NewLine, Encoding.UTF8);
        }
    }

    public static string Tail(int count)
    {
        var snapshot = Snapshot();
        var take = snapshot.Skip(Math.Max(0, snapshot.Count - count));
        return string.Join(Environment.NewLine, take.Select(e => e.Line));
    }
}
