using System.Diagnostics;
using System.Text;
using K87SPanel.Core;
using Xunit;

namespace K87SPanel.Core.Tests;

public class PanelPortFinderTests
{
    [Fact]
    public void Picks_the_candidate_that_the_os_reports_as_present()
    {
        // 幽灵实例里留着旧的 COM8，真正插着的是 COM12。
        Assert.Equal("COM12", PanelPortFinder.ChoosePort(new[] { "COM8", "COM12" }, new[] { "COM1", "COM12" }));
    }

    [Fact]
    public void Returns_null_when_no_candidate_is_live()
    {
        Assert.Null(PanelPortFinder.ChoosePort(new[] { "COM8" }, new[] { "COM1", "COM3" }));
        Assert.Null(PanelPortFinder.ChoosePort(Array.Empty<string>(), new[] { "COM1", "COM3" }));
    }

    [Fact]
    public void Is_deterministic_and_numeric_when_several_are_live()
    {
        Assert.Equal("COM8", PanelPortFinder.ChoosePort(new[] { "COM10", "COM8" }, new[] { "COM8", "COM10" }));
    }

    [Fact]
    public void A_configured_port_wins_over_enumeration()
    {
        Assert.Equal("COM8", PanelPortFinder.Find(" COM8 "));
    }
}

public class PanelLinkReconnectTests
{
    private const string DefaultPayload = "#P\n";

    /// <summary>USBSER 被拔掉时挂起的读取会失败；异常类型随驱动/时序而变，三种都见过。</summary>
    [Fact]
    public void OperationCanceledException_from_the_read_does_not_stop_the_loop()
    {
        using var harness = new Harness
        {
            OnTransport = index => index == 0
                ? new FakeTransport(_ => throw new OperationCanceledException("设备已移除"))
                : new FakeTransport(_ => 1),
        };

        var connects = 0;
        harness.Link.ConnectionChanged += connected =>
        {
            if (connected) Interlocked.Increment(ref connects);
        };

        harness.Link.Start();

        Assert.True(WaitUntil(() => connects >= 2 && harness.Link.Connected),
            $"attempts={harness.Link.AttemptCount} connects={connects} connected={harness.Link.Connected} err={harness.Link.LastError}");
        Assert.Null(harness.Link.LastError);
        Assert.Equal("COM8", harness.Link.PortName);
        Assert.True(harness.Transports.Count >= 2, "应该在同一个循环里重开串口，而不是退出");
    }

    [Fact]
    public void IOException_from_the_read_is_retried()
    {
        using var harness = new Harness
        {
            OnTransport = index => index == 0
                ? new FakeTransport(_ => throw new IOException("指定的网络名不再可用"))
                : new FakeTransport(_ => 1),
        };

        harness.Link.Start();

        Assert.True(WaitUntil(() => harness.Link.Connected && harness.Transports.Count >= 2),
            $"attempts={harness.Link.AttemptCount} connected={harness.Link.Connected} err={harness.Link.LastError}");
    }

    [Fact]
    public void Unplugged_device_that_stops_streaming_is_reopened()
    {
        // 第 1 次连接只来一行，之后句柄还在但永远没数据（常见的半死状态）。
        using var harness = new Harness(silenceTimeout: TimeSpan.FromMilliseconds(120))
        {
            OnTransport = index => index == 0
                ? new FakeTransport(t => t.Reads <= 1 ? 1 : 0)
                : new FakeTransport(_ => 1),
        };

        harness.Link.Start();

        Assert.True(WaitUntil(() => harness.Link.Connected && harness.Transports.Count >= 2),
            $"attempts={harness.Link.AttemptCount} connected={harness.Link.Connected} err={harness.Link.LastError}");
    }

    [Fact]
    public void A_port_that_never_sends_anything_is_reopened()
    {
        using var harness = new Harness(firstByteTimeout: TimeSpan.FromMilliseconds(150))
        {
            OnTransport = _ => new FakeTransport(_ => 0),
        };

        harness.Link.Start();

        // 每次都没有首字节 → 每次都该关掉重开（而不是就这么半死地挂着）。
        Assert.True(WaitUntil(() => harness.Transports.Count >= 3),
            $"attempts={harness.Link.AttemptCount} transports={harness.Transports.Count}");
    }

    [Fact]
    public void Repeated_write_failures_reopen_the_port()
    {
        using var harness = new Harness();
        harness.Link.Start();
        Assert.True(WaitUntil(() => harness.Link.Connected));

        harness.Transports[0].WriteError = new IOException("写入失败");
        for (var i = 0; i < 3; i++) Assert.False(harness.Link.Send("!X,1"));

        Assert.True(WaitUntil(() => harness.Transports.Count >= 2 && harness.Link.Connected),
            $"attempts={harness.Link.AttemptCount} err={harness.Link.LastError}");
    }

    [Fact]
    public void A_missing_port_keeps_retrying_until_it_shows_up()
    {
        using var harness = new Harness();
        var calls = 0;
        harness.Find = _ => Interlocked.Increment(ref calls) <= 2 ? null : "COM9";

        harness.Link.Start();

        Assert.True(WaitUntil(() => harness.Link.Connected), $"attempts={harness.Link.AttemptCount}");
        Assert.Equal("COM9", harness.Link.PortName);
        Assert.Equal("COM9", harness.Transports[^1].OpenedPort);
    }

    [Fact]
    public async Task Stop_then_start_connects_again()
    {
        using var harness = new Harness();
        harness.Link.Start();
        Assert.True(WaitUntil(() => harness.Link.Connected));

        await harness.Link.StopAsync().WaitAsync(TimeSpan.FromSeconds(5), TestContext.Current.CancellationToken);
        Assert.False(harness.Link.Connected);
        Assert.True(harness.Transports[0].Closed, "停止时必须释放串口");

        harness.Link.Start();
        Assert.True(WaitUntil(() => harness.Link.Connected && harness.Transports.Count >= 2),
            $"attempts={harness.Link.AttemptCount} connected={harness.Link.Connected}");
    }

    [Fact]
    public async Task Stop_is_prompt_while_waiting_for_a_device()
    {
        using var harness = new Harness();
        harness.Find = _ => null;
        harness.Link.Start();
        Assert.True(WaitUntil(() => harness.Link.AttemptCount >= 2));

        var watch = Stopwatch.StartNew();
        await harness.Link.StopAsync().WaitAsync(TimeSpan.FromSeconds(2), TestContext.Current.CancellationToken);
        Assert.True(watch.ElapsedMilliseconds < 1500, $"StopAsync took {watch.ElapsedMilliseconds} ms");
    }

    [Fact]
    public void A_throwing_status_listener_cannot_kill_the_loop()
    {
        using var harness = new Harness();
        harness.Link.ConnectionChanged += _ => throw new InvalidOperationException("listener fault");

        harness.Link.Start();

        Assert.True(WaitUntil(() => harness.Link.Connected));
        Assert.True(harness.Link.AttemptCount >= 1);
    }

    [Fact]
    public void Protocol_lines_are_raised_as_messages()
    {
        using var harness = new Harness { OnTransport = _ => new FakeTransport(_ => 1, "#P\n") };

        McuMessage? seen = null;
        harness.Link.MessageReceived += message => Volatile.Write(ref seen, message);
        harness.Link.Start();

        Assert.True(WaitUntil(() => seen is StateRequest), $"seen={seen}");
        Assert.NotNull(harness.Link.LastMessageAt);
    }

    private static bool WaitUntil(Func<bool> condition, int timeoutMs = 4000)
    {
        var watch = Stopwatch.StartNew();
        while (watch.ElapsedMilliseconds < timeoutMs)
        {
            if (condition()) return true;
            Thread.Sleep(10);
        }
        return condition();
    }

    private sealed class Harness : IDisposable
    {
        private readonly List<FakeTransport> _transports = new();
        private int _index;

        public Harness(
            TimeSpan? retryDelay = null,
            TimeSpan? silenceTimeout = null,
            TimeSpan? firstByteTimeout = null)
        {
            Link = new PanelLink(
                port => Find(port),
                () =>
                {
                    var transport = OnTransport(_index++);
                    _transports.Add(transport);
                    return transport;
                },
                retryDelay ?? TimeSpan.FromMilliseconds(30),
                silenceTimeout ?? TimeSpan.FromMilliseconds(200),
                firstByteTimeout ?? TimeSpan.FromMilliseconds(250));
        }

        public Func<string?, string?> Find { get; set; } = _ => "COM8";
        public Func<int, FakeTransport> OnTransport { get; set; } = _ => new FakeTransport(_ => 1);
        public PanelLink Link { get; }
        public IReadOnlyList<FakeTransport> Transports => _transports;

        public void Dispose() => Link.Dispose();
    }

    private sealed class FakeTransport : IPanelTransport
    {
        private readonly Func<FakeTransport, int> _read;
        private readonly string _payload;

        public FakeTransport(Func<FakeTransport, int> read, string payload = DefaultPayload)
        {
            _read = read;
            _payload = payload;
        }

        public string? OpenedPort { get; private set; }
        public Exception? WriteError { get; set; }
        public int Reads { get; private set; }
        public bool Closed { get; private set; }

        public void Open(string portName) => OpenedPort = portName;

        public int Read(byte[] buffer)
        {
            Reads++;
            Thread.Sleep(2); // 让出 CPU：真实串口有 200 ms 读超时，测试里不能空转
            var count = _read(this);
            if (count <= 0) return 0;
            var bytes = Encoding.ASCII.GetBytes(_payload);
            var copy = Math.Min(bytes.Length, buffer.Length);
            Array.Copy(bytes, buffer, copy);
            return copy;
        }

        public void Write(string text)
        {
            if (WriteError is not null) throw WriteError;
        }

        public void Close() => Closed = true;

        public void Dispose() { }
    }
}
