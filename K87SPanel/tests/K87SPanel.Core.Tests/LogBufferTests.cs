using System.Text.Json;
using K87SPanel.Core;
using Xunit;

namespace K87SPanel.Core.Tests;

public class LogBufferTests
{
    private static readonly DateTimeOffset At = new(2026, 12, 14, 1, 0, 0, TimeSpan.FromHours(8));

    [Fact]
    public void Keeps_only_the_newest_entries_but_sequence_keeps_growing()
    {
        var buffer = new LogBuffer(3);
        for (var i = 1; i <= 5; i++) buffer.Add(At.AddSeconds(i), "INFO", "app", $"m{i}");

        Assert.Equal(5, buffer.Sequence);
        Assert.Equal(new[] { "m3", "m4", "m5" }, buffer.Snapshot().Select(e => e.Message));
        Assert.Equal(new long[] { 3, 4, 5 }, buffer.Snapshot().Select(e => e.Seq));
    }

    [Fact]
    public void Count_is_stable_after_full_while_sequence_still_advances()
    {
        // 日志页冻结的回归测试：旧判据比较 Snapshot().Count，缓冲填满后它不再变化。
        var buffer = new LogBuffer(2);
        buffer.Add(At, "INFO", "app", "a");
        buffer.Add(At, "INFO", "app", "b");

        var count = buffer.Snapshot().Count;
        var sequence = buffer.Sequence;
        buffer.Add(At, "INFO", "app", "c");

        Assert.Equal(count, buffer.Snapshot().Count);
        Assert.NotEqual(sequence, buffer.Sequence);
    }

    [Fact]
    public void Snapshot_since_returns_only_newer_entries_with_the_current_sequence()
    {
        var buffer = new LogBuffer(4);
        buffer.Add(At, "INFO", "app", "a");
        buffer.Add(At, "INFO", "app", "b");

        var entries = buffer.SnapshotSince(1, out var sequence);

        Assert.Equal(2, sequence);
        Assert.Equal(new[] { "b" }, entries.Select(e => e.Message));
    }

    [Fact]
    public void Snapshot_since_zero_returns_everything_in_order()
    {
        var buffer = new LogBuffer(8);
        buffer.Add(At, "INFO", "app", "a");
        buffer.Add(At, "WARN", "panel", "b");

        var entries = buffer.SnapshotSince(0, out var sequence);

        Assert.Equal(2, sequence);
        Assert.Equal(new[] { "a", "b" }, entries.Select(e => e.Message));
        Assert.Equal(new[] { "INFO", "WARN" }, entries.Select(e => e.Level));
    }

    [Fact]
    public void Snapshot_since_beyond_the_newest_returns_nothing()
    {
        var buffer = new LogBuffer(4);
        buffer.Add(At, "INFO", "app", "a");

        var entries = buffer.SnapshotSince(buffer.Sequence, out var sequence);

        Assert.Empty(entries);
        Assert.Equal(1, sequence);
    }

    [Theory]
    [InlineData(0)]
    [InlineData(-1)]
    public void Rejects_non_positive_capacity(int capacity)
    {
        Assert.Throws<ArgumentOutOfRangeException>(() => new LogBuffer(capacity));
    }

    [Fact]
    public void Entry_json_keeps_the_existing_fields_only()
    {
        var entry = new LogEntry(At, "INFO", "app", "hi", 7);

        var json = JsonSerializer.Serialize(entry);

        Assert.Contains("\"Message\":\"hi\"", json);
        Assert.Contains("\"Line\":", json);
        Assert.DoesNotContain("\"Seq\"", json);
        Assert.DoesNotContain("\"DatedLine\"", json);
    }

    [Fact]
    public void Old_jsonl_lines_still_deserialize()
    {
        const string line = "{\"At\":\"2026-12-14T01:00:00+08:00\",\"Level\":\"INFO\",\"Area\":\"app\"," +
                            "\"Message\":\"old\",\"Line\":\"01:00:00.000 INFO  app        old\"}";

        var entry = JsonSerializer.Deserialize<LogEntry>(line);

        Assert.NotNull(entry);
        Assert.Equal(0, entry!.Seq);
        Assert.Equal("old", entry.Message);
    }

    [Fact]
    public void Dated_line_carries_the_day()
    {
        var entry = new LogEntry(At, "INFO", "app", "hi");

        Assert.StartsWith("12-14 01:00:00.000 INFO  app", entry.DatedLine);
    }
}
