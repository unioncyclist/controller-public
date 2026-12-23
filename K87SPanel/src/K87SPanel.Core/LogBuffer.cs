namespace K87SPanel.Core;

/// <summary>
/// 内存日志环形缓冲：只保留最新 <see cref="Capacity"/> 条，同时维护**单调递增**的写入序号。
///
/// 序号不会因为裁剪而回退，界面用它判断“有没有新行”。旧实现比较快照行数，缓冲填满后
/// 行数恒等于容量，日志页从此不再重绘（表现为页面停在填满那一刻的 800 行）。
/// </summary>
public sealed class LogBuffer
{
    private readonly object _gate = new();
    private readonly Queue<LogEntry> _entries = new();
    private long _sequence;

    public LogBuffer(int capacity)
    {
        if (capacity < 1) throw new ArgumentOutOfRangeException(nameof(capacity), "容量至少为 1");
        Capacity = capacity;
    }

    public int Capacity { get; }

    /// <summary>累计写入条数（不随裁剪回退，单调递增）。</summary>
    public long Sequence
    {
        get { lock (_gate) return _sequence; }
    }

    public LogEntry Add(DateTimeOffset at, string level, string area, string message)
    {
        lock (_gate)
        {
            var entry = new LogEntry(at, level, area, message, ++_sequence);
            _entries.Enqueue(entry);
            while (_entries.Count > Capacity) _entries.Dequeue();
            return entry;
        }
    }

    public IReadOnlyList<LogEntry> Snapshot() => SnapshotSince(0, out _);

    /// <summary>
    /// 取序号大于 <paramref name="exclusiveSeq"/> 的条目（旧 → 新），并**原子地**返回当前序号。
    /// 两件事在同一把锁里完成，避免“拿到新序号却读到旧快照”而漏掉一行。
    /// </summary>
    public IReadOnlyList<LogEntry> SnapshotSince(long exclusiveSeq, out long sequence)
    {
        lock (_gate)
        {
            sequence = _sequence;
            return exclusiveSeq <= 0
                ? _entries.ToArray()
                : _entries.Where(e => e.Seq > exclusiveSeq).ToArray();
        }
    }
}
