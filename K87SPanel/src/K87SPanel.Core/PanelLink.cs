using System.IO.Ports;
using System.Text;
using Microsoft.Win32;

namespace K87SPanel.Core;

public static class PanelPortFinder
{
    private const string EnumPath = @"SYSTEM\CurrentControlSet\Enum\USB\VID_1209&PID_0001&MI_00";

    /// <summary>
    /// Finds the CDC interface of the panel. The COM number is not stable, so this
    /// asks the USB enumeration key for the PortName instead of hardcoding COM8.
    /// After a replug the registry can still hold ghost instances of the same VID/PID,
    /// therefore every candidate is intersected with the ports the OS reports as live.
    /// </summary>
    public static string? Find(string? overridePort = null)
    {
        if (!string.IsNullOrWhiteSpace(overridePort)) return overridePort.Trim();

        var candidates = new List<string>();
        try
        {
            using var root = Registry.LocalMachine.OpenSubKey(EnumPath);
            if (root is not null)
            {
                foreach (var instance in root.GetSubKeyNames())
                {
                    using var parameters = root.OpenSubKey(instance + @"\Device Parameters");
                    if (parameters?.GetValue("PortName") is string port && !string.IsNullOrWhiteSpace(port))
                        candidates.Add(port);
                }
            }
        }
        catch (Exception ex)
        {
            Log.Warn("panel", $"枚举面板串口失败：{ex.Message}");
        }

        var present = AllPorts();
        var chosen = ChoosePort(candidates, present);
        if (chosen is not null) return chosen;

        if (candidates.Count == 0 && present.Count == 1)
        {
            // 枚举键整体缺失时（换了固件/驱动的 VID-PID）最后兜底：只有一个串口就试它。
            Log.Warn("panel", $"没有找到面板的 USB 枚举节点，退回唯一串口 {present[0]}（不保证是面板）");
            return present[0];
        }

        return null;
    }

    /// <summary>
    /// Picks the candidate PortName that the OS currently reports as present. Ghost
    /// instances (already unplugged) still carry a stale PortName in the registry, so
    /// returning the first registry hit would open a port that no longer exists.
    /// </summary>
    public static string? ChoosePort(IEnumerable<string> candidates, IReadOnlyCollection<string> present)
    {
        var live = candidates
            .Where(port => !string.IsNullOrWhiteSpace(port))
            .Select(port => port.Trim())
            .Where(port => present.Contains(port, StringComparer.OrdinalIgnoreCase))
            .Distinct(StringComparer.OrdinalIgnoreCase)
            .OrderBy(PortNumber)
            .ToArray();
        return live.Length == 0 ? null : live[0];
    }

    private static int PortNumber(string port)
    {
        var digits = new string(port.SkipWhile(c => !char.IsDigit(c)).TakeWhile(char.IsDigit).ToArray());
        return int.TryParse(digits, out var number) ? number : int.MaxValue;
    }

    public static IReadOnlyList<string> AllPorts() => SerialPort.GetPortNames().OrderBy(p => p).ToArray();
}

/// <summary>
/// One serial connection to the panel, behind an interface so the reconnect
/// supervisor below can be exercised without hardware.
/// </summary>
public interface IPanelTransport : IDisposable
{
    void Open(string portName);

    /// <summary>
    /// Reads at most <c>buffer.Length</c> bytes. "No data within the read timeout" must
    /// surface as <see cref="TimeoutException"/> (what SerialPort does) or as 0.
    /// </summary>
    int Read(byte[] buffer);

    void Write(string text);

    void Close();
}

/// <summary>The real USB CDC port: 115200 8N1, DTR/RTS asserted.</summary>
public sealed class SerialPanelTransport : IPanelTransport
{
    private const int ReadTimeoutMs = 200;
    private SerialPort? _port;

    public void Open(string portName)
    {
        var serial = new SerialPort(portName, 115200, Parity.None, 8, StopBits.One)
        {
            ReadTimeout = ReadTimeoutMs,
            WriteTimeout = 500,
            DtrEnable = true,
            RtsEnable = true,
            NewLine = "\n",
        };
        serial.Open();
        _port = serial;
    }

    public int Read(byte[] buffer)
    {
        var port = _port ?? throw new InvalidOperationException("面板串口未打开");
        return port.BaseStream.Read(buffer, 0, buffer.Length);
    }

    public void Write(string text)
    {
        var port = _port ?? throw new InvalidOperationException("面板串口未打开");
        port.Write(text);
    }

    public void Close()
    {
        var port = _port;
        _port = null;
        if (port is null) return;
        try { port.Close(); } catch { /* the device is usually already gone */ }
    }

    public void Dispose() => Close();
}

/// <summary>
/// Keeps one background supervisor loop that owns the panel serial port.
///
/// The loop must survive a USB unplug. Windows ends a pending read on a removed CDC
/// device with an I/O error (the exact exception type varies: IOException /
/// ObjectDisposedException / OperationCanceledException), and the previous version
/// treated a cancellation as "we were asked to stop", returned, and never retried.
/// Every failure now closes the transport, records <see cref="LastError"/> and retries
/// after <see cref="RetryDelay"/>; only <see cref="StopAsync"/> ends the loop.
/// </summary>
public sealed class PanelLink : IDisposable
{
    private const int WriteFailureLimit = 3;
    private const int RetryLogEvery = 15;
    private const int MaxLineBuffer = 8192;

    private readonly Func<string?, string?> _findPort;
    private readonly Func<IPanelTransport> _createTransport;
    private readonly object _gate = new();
    private readonly object _startGate = new();
    private readonly StringBuilder _buffer = new(256);

    private IPanelTransport? _transport;
    private CancellationTokenSource? _cts;
    private Task? _loop;
    private string? _portName;
    private volatile bool _connected;
    private volatile string? _lastError;
    private volatile bool _reopenRequested;
    private int _writeFailures;
    private int _failStreak;
    private int _attempt;
    private bool _disposed;

    public PanelLink() : this(null, null)
    {
    }

    /// <param name="findPort">端口查找（默认走 USB 枚举键）；测试可替换。</param>
    /// <param name="createTransport">传输层工厂；测试可替换。</param>
    public PanelLink(
        Func<string?, string?>? findPort,
        Func<IPanelTransport>? createTransport,
        TimeSpan? retryDelay = null,
        TimeSpan? silenceTimeout = null,
        TimeSpan? firstByteTimeout = null)
    {
        _findPort = findPort ?? (port => PanelPortFinder.Find(port));
        _createTransport = createTransport ?? (() => new SerialPanelTransport());
        RetryDelay = Clamp(retryDelay, TimeSpan.FromSeconds(2), TimeSpan.FromMilliseconds(10));
        _silenceTimeout = Clamp(silenceTimeout, TimeSpan.FromSeconds(6), TimeSpan.FromMilliseconds(10));
        _firstByteTimeout = Clamp(firstByteTimeout, TimeSpan.FromSeconds(15), TimeSpan.FromMilliseconds(10));
    }

    /// <summary>断开后到下一次尝试的间隔。</summary>
    public TimeSpan RetryDelay { get; }

    /// <summary>已建立连接后，连续多久收不到任何字节就判定掉线并重开串口。</summary>
    private readonly TimeSpan _silenceTimeout;

    /// <summary>刚打开、还没收到任何字节时最多等多久。</summary>
    private readonly TimeSpan _firstByteTimeout;

    public bool Connected => _connected;
    public string? LastError => _lastError;
    public string? PortName => _portName;
    public DateTimeOffset? LastMessageAt { get; private set; }

    /// <summary>循环跑了几轮（每轮 = 一次"找端口 + 尝试连接"）。用于日志与测试。</summary>
    public int AttemptCount => Volatile.Read(ref _attempt);

    /// <summary>连续失败次数；连上后清零。</summary>
    public int FailedAttempts => Volatile.Read(ref _failStreak);

    public event Action<McuMessage>? MessageReceived;
    public event Action<bool>? ConnectionChanged;

    private static TimeSpan Clamp(TimeSpan? value, TimeSpan fallback, TimeSpan minimum)
    {
        var result = value ?? fallback;
        return result < minimum ? minimum : result;
    }

    public void Start(string? overridePort = null)
    {
        lock (_startGate)
        {
            if (_disposed) return;
            if (_loop is not null) return;
            _failStreak = 0;
            _attempt = 0;
            _cts = new CancellationTokenSource();
            var token = _cts.Token;
            _loop = Task.Run(() => LoopAsync(overridePort, token), token);
        }
    }

    /// <summary>
    /// Stops the loop and releases the port. The link can be started again afterwards
    /// (the settings page changes the port this way).
    /// </summary>
    public async Task StopAsync()
    {
        Task? loop;
        lock (_startGate) loop = _loop;

        try { _cts?.Cancel(); } catch (ObjectDisposedException) { /* already stopped */ }

        if (loop is not null)
        {
            try { await loop.ConfigureAwait(false); }
            catch (Exception ex) { Log.Warn("panel", $"等待面板串口循环退出：{ex.Message}"); }
        }

        lock (_startGate)
        {
            _cts?.Dispose();
            _cts = null;
            _loop = null;
        }

        CloseTransport();
        if (_connected)
        {
            _connected = false;
            RaiseConnectionChanged(false);
        }
    }

    private async Task LoopAsync(string? overridePort, CancellationToken token)
    {
        Log.Info("panel", "面板串口循环已启动（插拔/掉线自动重连）");
        try
        {
            while (!token.IsCancellationRequested)
            {
                Interlocked.Increment(ref _attempt);

                string? failure;
                try
                {
                    var port = _findPort(overridePort);
                    failure = string.IsNullOrWhiteSpace(port)
                        ? "没有找到面板串口（VID_1209&PID_0001&MI_00）"
                        : ConnectAndRead(port, token);
                }
                catch (OperationCanceledException) when (token.IsCancellationRequested)
                {
                    break;
                }
                catch (Exception ex)
                {
                    failure = $"面板串口处理失败（{ex.GetType().Name}：{ex.Message}）";
                }

                CloseTransport();

                if (failure is not null) NoteFailure(failure);
                if (token.IsCancellationRequested) break;

                try { await Task.Delay(RetryDelay, token).ConfigureAwait(false); }
                catch (OperationCanceledException) { break; }
            }
        }
        catch (Exception ex)
        {
            // 兜底：循环本身不允许因为任何异常悄悄消失。
            Log.Error("panel", $"面板串口循环异常退出：{ex.GetType().Name}：{ex.Message}");
            _lastError = $"串口循环异常退出：{ex.Message}";
        }
        finally
        {
            CloseTransport();
            Log.Info("panel", "面板串口循环已停止");
        }
    }

    /// <summary>
    /// Opens one connection and pumps it until it fails or the token is cancelled.
    /// Returns null when the cancellation was requested, otherwise the failure text.
    /// </summary>
    private string? ConnectAndRead(string portName, CancellationToken token)
    {
        IPanelTransport transport;
        try { transport = _createTransport(); }
        catch (Exception ex) { return DescribeOpenFailure(ex, portName); }

        try
        {
            transport.Open(portName);
        }
        catch (Exception ex)
        {
            SafeDispose(transport);
            return DescribeOpenFailure(ex, portName);
        }

        lock (_gate)
        {
            _transport = transport;
            _portName = portName;
        }

        _buffer.Clear();
        Interlocked.Exchange(ref _writeFailures, 0);
        _reopenRequested = false;
        SetConnected();

        try
        {
            return ReadLoop(transport, portName, token);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested)
        {
            return null;
        }
        catch (Exception ex)
        {
            return DescribeReadFailure(ex, portName);
        }
    }

    private string? ReadLoop(IPanelTransport transport, string portName, CancellationToken token)
    {
        var bytes = new byte[512];
        var openedAt = DateTimeOffset.Now;
        DateTimeOffset? lastDataAt = null;

        while (!token.IsCancellationRequested)
        {
            if (_reopenRequested)
                return "面板没有响应（连续写失败），重新打开串口";

            int read;
            try
            {
                read = transport.Read(bytes);
            }
            catch (TimeoutException)
            {
                read = 0;
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested)
            {
                return null;
            }

            if (read > 0)
            {
                lastDataAt = DateTimeOffset.Now;
                Pump(Encoding.ASCII.GetString(bytes, 0, read));
                continue;
            }

            var now = DateTimeOffset.Now;
            if (lastDataAt is null)
            {
                if (now - openedAt > _firstByteTimeout)
                    return $"{portName} 打开后 {_firstByteTimeout.TotalSeconds:0} 秒没有收到任何数据";
            }
            else if (now - lastDataAt.Value > _silenceTimeout)
            {
                return $"{portName} 已 {_silenceTimeout.TotalSeconds:0} 秒没有数据（疑似掉线）";
            }
        }

        return null;
    }

    private void Pump(string text)
    {
        lock (_buffer)
        {
            _buffer.Append(text);
            // 只在没有换行时才会长到这么大：宁可丢掉半行，也不要让缓冲区无限涨。
            if (_buffer.Length > MaxLineBuffer) _buffer.Clear();
            while (true)
            {
                var idx = _buffer.ToString().IndexOf('\n');
                if (idx < 0) break;
                var line = _buffer.ToString(0, idx).TrimEnd('\r');
                _buffer.Remove(0, idx + 1);
                if (line.Length == 0) continue;
                LastMessageAt = DateTimeOffset.Now;
                if (PanelProtocol.TryParse(line, out var message))
                {
                    try { MessageReceived?.Invoke(message); }
                    catch (Exception ex) { Log.Error("panel", $"消息处理异常：{ex.Message}"); }
                }
                else if (line[0] is '#' or '$')
                {
                    // Firmware prints [A0]/[PRES]/[PANEL] diagnostics on the same CDC line;
                    // those are not protocol traffic and must not be logged as failures.
                    Log.Warn("panel", $"无法解析：{line}");
                }
                else if (line.StartsWith("[UI]", StringComparison.Ordinal))
                {
                    // Game-mode / screen transitions are worth keeping next to the PC log.
                    Log.Info("firmware", line);
                }
            }
        }
    }

    public bool Send(string line)
    {
        IPanelTransport? transport;
        lock (_gate) transport = _transport;
        if (transport is null || !_connected) return false;

        try
        {
            transport.Write(line + "\r\n");
            Interlocked.Exchange(ref _writeFailures, 0);
            return true;
        }
        catch (Exception ex)
        {
            _lastError = $"{ex.GetType().Name}：{ex.Message}";
            var failures = Interlocked.Increment(ref _writeFailures);
            if (failures >= WriteFailureLimit) _reopenRequested = true;
            return false;
        }
    }

    public bool SendPerf(PerfSample sample) => Send(sample.ToFrame());

    private void SetConnected()
    {
        _failStreak = 0;
        _lastError = null;
        _connected = true;
        Log.Info("panel", $"面板串口已连接 {_portName}");
        RaiseConnectionChanged(true);
    }

    /// <summary>
    /// Records one failed attempt. A session that was connected logs the drop once; the
    /// retries after that are logged on the first failure and then every
    /// <see cref="RetryLogEvery"/> attempts so a long outage does not flood the log.
    /// </summary>
    private void NoteFailure(string message)
    {
        _lastError = message;
        var wasConnected = _connected;
        _connected = false;
        var streak = Interlocked.Increment(ref _failStreak);

        if (wasConnected)
        {
            Log.Warn("panel", $"面板串口断开：{message}");
            RaiseConnectionChanged(false);
        }
        else if (streak is 1 or 2 || streak % RetryLogEvery == 0)
        {
            // streak=1 是"刚断开那一下"，2 是断开后的第一次重试：短掉线也能在日志里
            // 看到"重试了但端口不在了"，之后每 15 次（≈30 s）补一条。
            Log.Warn("panel", $"面板串口未连接（连续 {streak} 次）：{message}；{RetryDelay.TotalSeconds:0.#} 秒后重试");
        }
    }

    private void RaiseConnectionChanged(bool connected)
    {
        try { ConnectionChanged?.Invoke(connected); }
        catch (Exception ex) { Log.Error("panel", $"连接状态回调异常：{ex.GetType().Name}：{ex.Message}"); }
    }

    private static string DescribeOpenFailure(Exception ex, string portName)
    {
        var detail = $"{ex.GetType().Name}：{ex.Message}";
        return ex switch
        {
            UnauthorizedAccessException => $"{portName} 打不开（被占用或无权限）：{detail}",
            FileNotFoundException => $"{portName} 不存在（面板换了 COM 号？设置里可改回「自动」）：{detail}",
            _ => $"{portName} 打不开：{detail}",
        };
    }

    private static string DescribeReadFailure(Exception ex, string portName) =>
        $"{portName} 读取中断（{ex.GetType().Name}：{ex.Message}）";

    private void CloseTransport()
    {
        IPanelTransport? transport;
        lock (_gate)
        {
            transport = _transport;
            _transport = null;
        }
        if (transport is null) return;
        SafeDispose(transport);
    }

    private static void SafeDispose(IPanelTransport transport)
    {
        try { transport.Close(); }
        catch (Exception ex) { Log.Warn("panel", $"关闭串口失败：{ex.GetType().Name}：{ex.Message}"); }
        try { transport.Dispose(); }
        catch (Exception ex) { Log.Warn("panel", $"释放串口失败：{ex.GetType().Name}：{ex.Message}"); }
    }

    public void Dispose()
    {
        _disposed = true;
        try { StopAsync().GetAwaiter().GetResult(); }
        catch (Exception ex) { Log.Warn("panel", $"停止串口循环失败：{ex.Message}"); }
    }
}
