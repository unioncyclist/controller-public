using System.Globalization;
using System.Net.Http;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace K87SPanel.Core;

public sealed record SensorLeaf(string[] Path, string Value)
{
    public string Hardware => Path.Length >= 3 ? Path[^3] : "";
    public string Group => Path.Length >= 2 ? Path[^2] : "";
    public string Name => Path.Length >= 1 ? Path[^1] : "";
    public string Joined => string.Join(" / ", Path);
}

public sealed record LhmFrame(PerfSample Sample, IReadOnlyDictionary<string, string> Sensors)
{
    public string ToFrame() => Sample.ToFrame() + "\r\n";
}

/// <summary>
/// LibreHardwareMonitor data.json → the eight panel metrics. The CPU/GPU 温度、占用、
/// 功耗和内存的取法与已验证的 PowerShell 桥一致；**显存除外**：LHM 的
/// <c>Load / GPU Memory</c> 是显存控制器活动率（AMD 的 ADL_PMLOG_INFO_ACTIVITY_MEM、
/// NVIDIA 的 NVML utilization.memory），不是显存占用；面板要显示的是
/// Windows 任务管理器口径的**专用 GPU 内存占用率**，见 <see cref="ReadGpu"/>。
/// </summary>
public static class LhmParser
{
    private static readonly Regex Number = new(@"-?\d+(\.\d+)?", RegexOptions.Compiled);

    /// <summary>LHM 里任何一块显卡的硬件节点名（核显、独显都算）。</summary>
    private static readonly Regex GpuHardware =
        new(@"NVIDIA|GeForce|\bRadeon\b|\bIntel\b.*(?:Graphics|Arc)",
            RegexOptions.Compiled | RegexOptions.IgnoreCase);

    /// <summary>
    /// 独显命名：NVIDIA/GeForce 一律算独显；AMD 只认 Radeon RX/PRO/VII；
    /// Intel 只认带型号的 Arc A/B 系列。Radeon(TM) Graphics、Radeon 7xxM、
    /// Intel UHD/Iris、Arc(TM) Graphics / Arc 1xxV 都是核显。
    /// </summary>
    private static readonly Regex DiscreteGpu =
        new(@"NVIDIA|GeForce|Radeon\s+(?:RX|PRO|VII)\b|Radeon\(TM\)\s+Pro\b|\bArc\b\s*\(?(?:TM|R)\)?\s*[AB]\d{3}",
            RegexOptions.Compiled | RegexOptions.IgnoreCase);

    /// <summary>已选中的 GPU 及其在被选硬件节点内读到的原始叶节点与整数指标。</summary>
    private sealed record GpuReading(
        string Hardware,
        SensorLeaf? Temp, int? TempValue,
        SensorLeaf? Load, int? LoadValue,
        SensorLeaf? Power, int? PowerValue,
        string? VramSensor, int? VramValue);

    public static LhmFrame Parse(string json)
    {
        using var doc = JsonDocument.Parse(json);
        var leaves = new List<SensorLeaf>(512);
        Walk(doc.RootElement, new List<string>(), leaves);
        if (leaves.Count == 0)
            throw new InvalidOperationException("data.json 里没有任何传感器叶节点");

        var cpuTemp = Find(leaves, "Ryzen|Intel|^CPU", "Temperatures", "Core (Tctl/Tdie)", "CPU Package", "Core Average")
                      ?? FindFirst(leaves, "Ryzen|Intel|^CPU", "Temperatures", "Tctl|Tdie|Package|Core");
        var cpuLoad = Find(leaves, "Ryzen|Intel|^CPU", "Load", "CPU Total");
        var cpuPower = Find(leaves, "Ryzen|Intel|^CPU", "Powers", "Package", "CPU Package")
                       ?? FindFirst(leaves, "Ryzen|Intel|^CPU", "Powers", "Package|CPU Package");
        var gpu = SelectGpu(leaves);
        var mem = Find(leaves, "Total Memory", "Load", "Memory")
                  ?? Find(leaves, "^Memory$", "Load", "Memory")
                  ?? Find(leaves, "Virtual Memory", "Load", "Memory");

        var missing = new List<string>();
        if (cpuTemp is null) missing.Add("CPU 温度");
        if (cpuLoad is null) missing.Add("CPU 占用");
        if (cpuPower is null) missing.Add("CPU 功耗");
        if (gpu?.TempValue is null) missing.Add("GPU 温度");
        if (gpu?.LoadValue is null) missing.Add("GPU 占用");
        if (gpu?.PowerValue is null) missing.Add("GPU 功耗");
        if (mem is null) missing.Add("内存占用");
        if (gpu?.VramValue is null) missing.Add("显存占用（专用）");
        if (missing.Count > 0)
            throw new InvalidOperationException(
                "data.json 缺少传感器：" + string.Join("、", missing) + "（在 LibreHardwareMonitor 里勾选）");

        var cpuTempV = Metric(cpuTemp!.Value);
        var cpuLoadV = Metric(cpuLoad!.Value);
        var memV = Metric(mem!.Value);
        var cpuPowerV = Metric(cpuPower!.Value);

        var sample = new PerfSample(
            Math.Clamp(cpuTempV, 0, 999), Math.Clamp(cpuLoadV, 0, 100),
            Math.Clamp(gpu!.TempValue!.Value, 0, 999), Math.Clamp(gpu.LoadValue!.Value, 0, 100),
            Math.Clamp(memV, 0, 100), Math.Clamp(gpu.VramValue!.Value, 0, 100),
            Math.Clamp(cpuPowerV, 0, 999), Math.Clamp(gpu.PowerValue!.Value, 0, 999));

        var sensors = new Dictionary<string, string>
        {
            ["cpuTemp"] = cpuTemp.Joined,
            ["cpuLoad"] = cpuLoad.Joined,
            ["cpuPower"] = cpuPower.Joined,
            ["gpuHardware"] = gpu.Hardware,
            ["gpuTemp"] = gpu.Temp!.Joined,
            ["gpuLoad"] = gpu.Load!.Joined,
            ["gpuPower"] = gpu.Power!.Joined,
            ["memLoad"] = mem.Joined,
            ["vramLoad"] = gpu.VramSensor!,
        };
        return new LhmFrame(sample, sensors);
    }

    /// <summary>
    /// 先选定一块 GPU，再只在它的硬件节点里取全部指标，避免核显和独显的数据拼在一起。
    /// 优先独显；独显连温度/占用都读不出来（例如被省电关掉、LHM 显示 <c>-</c>）时退回下一块。
    /// </summary>
    private static GpuReading? SelectGpu(List<SensorLeaf> leaves)
    {
        var candidates = leaves
            .Where(leaf => leaf.Path.Length >= 4 && GpuHardware.IsMatch(leaf.Hardware))
            .Select(leaf => leaf.Hardware)
            .Distinct(StringComparer.Ordinal)
            .Select(hardware => (
                Hardware: hardware,
                Discrete: DiscreteGpu.IsMatch(hardware),
                MemoryMb: GpuMemoryMb(leaves, hardware)))
            .OrderByDescending(c => c.Discrete)
            .ThenByDescending(c => c.MemoryMb)
            .Select(c => c.Hardware)
            .ToList();

        GpuReading? first = null;
        foreach (var hardware in candidates)
        {
            var reading = ReadGpu(leaves, hardware);
            first ??= reading;
            if (reading.TempValue is not null && reading.LoadValue is not null) return reading;
        }
        return first;
    }

    private static GpuReading ReadGpu(List<SensorLeaf> leaves, string hardware)
    {
        var temp = FindScoped(leaves, hardware, "Temperatures", "GPU Core", "GPU Hot Spot", "GPU VR SoC")
                   ?? FindFirstScoped(leaves, hardware, "Temperatures", "^GPU");
        var load = FindScoped(leaves, hardware, "Load", "GPU Core", "D3D 3D")
                   ?? FindFirstScoped(leaves, hardware, "Load", "^D3D");
        var power = FindScoped(leaves, hardware, "Powers", "GPU Package", "GPU Power", "GPU Core")
                    ?? FindFirstScoped(leaves, hardware, "Powers", "^GPU");

        // 显存占用 = 专用 GPU 内存占用率。注意不能用 Load / GPU Memory：那是显存控制器
        // 活动率（AMD: ADL_PMLOG_INFO_ACTIVITY_MEM，NVIDIA: NVML utilization.memory），
        // 待机长期 0 %，和“用掉多少显存”不是一回事（2026-12-08 在 RX 9070 XT 上实测：
        // Load/GPU Memory = 0.0 %，而专用显存已用 12.2 / 15.9 GB）。
        // 优先 DXGI 的 D3D Dedicated（Windows 任务管理器“专用 GPU 内存”同口径），
        // 缺失时退回厂商上报的 GPU Memory Used/Total（同样是板上专用 VRAM，不含共享内存）。
        var vram = DedicatedVram(leaves, hardware);

        return new GpuReading(
            hardware,
            temp, TryMetric(temp?.Value, out var tempValue) ? tempValue : null,
            load, TryMetric(load?.Value, out var loadMetric) ? loadMetric : null,
            power, TryMetric(power?.Value, out var powerValue) ? powerValue : null,
            vram?.Source, vram?.Percent);
    }

    private static (string Source, int Percent)? DedicatedVram(List<SensorLeaf> leaves, string hardware)
    {
        var dedicated = PercentOf(
            FindScoped(leaves, hardware, "Data", "D3D Dedicated Memory Used"),
            FindScoped(leaves, hardware, "Data", "D3D Dedicated Memory Total"));
        if (dedicated is not null) return dedicated;

        return PercentOf(
            FindScoped(leaves, hardware, "Data", "GPU Memory Used"),
            FindScoped(leaves, hardware, "Data", "GPU Memory Total"));
    }

    private static (string Source, int Percent)? PercentOf(SensorLeaf? used, SensorLeaf? total)
    {
        if (used is null || total is null) return null;
        if (!TryNumber(used.Value, out var usedValue)) return null;
        if (!TryNumber(total.Value, out var totalValue) || totalValue <= 0) return null;

        var percent = (int)Math.Round(100.0 * usedValue / totalValue, MidpointRounding.AwayFromZero);
        return ($"专用：{used.Joined} / {total.Joined}", Math.Clamp(percent, 0, 100));
    }

    private static double GpuMemoryMb(List<SensorLeaf> leaves, string hardware)
    {
        var leaf = FindScoped(leaves, hardware, "Data", "GPU Memory Total")
                   ?? FindScoped(leaves, hardware, "Data", "D3D Dedicated Memory Total");
        return leaf is null ? 0 : MemoryMb(leaf.Value);
    }

    private static double MemoryMb(string text)
    {
        var match = Number.Match(text);
        if (!match.Success) return 0;
        var value = double.Parse(match.Value, CultureInfo.InvariantCulture);
        if (text.Contains("GB", StringComparison.OrdinalIgnoreCase)) return value * 1024;
        if (text.Contains("KB", StringComparison.OrdinalIgnoreCase)) return value / 1024;
        return value;
    }

    private static void Walk(JsonElement node, List<string> path, List<SensorLeaf> leaves)
    {
        var text = node.TryGetProperty("Text", out var t) && t.ValueKind == JsonValueKind.String ? t.GetString() : null;
        var next = new List<string>(path.Count + 1);
        next.AddRange(path);
        if (!string.IsNullOrEmpty(text)) next.Add(text);

        if (node.TryGetProperty("Children", out var children) && children.ValueKind == JsonValueKind.Array && children.GetArrayLength() > 0)
        {
            foreach (var child in children.EnumerateArray()) Walk(child, next, leaves);
            return;
        }

        if (node.TryGetProperty("Value", out var value) && value.ValueKind == JsonValueKind.String)
        {
            var s = value.GetString();
            if (!string.IsNullOrWhiteSpace(s)) leaves.Add(new SensorLeaf(next.ToArray(), s!));
        }
    }

    private static SensorLeaf? Find(List<SensorLeaf> leaves, string hardware, string group, params string[] names)
    {
        foreach (var name in names)
        {
            foreach (var leaf in leaves)
            {
                if (leaf.Path.Length < 4) continue;
                if (!Regex.IsMatch(leaf.Hardware, hardware)) continue;
                if (leaf.Group != group) continue;
                if (leaf.Name != name) continue;
                return leaf;
            }
        }
        return null;
    }

    private static SensorLeaf? FindFirst(List<SensorLeaf> leaves, string hardware, string group, string namePattern)
    {
        foreach (var leaf in leaves)
        {
            if (leaf.Path.Length < 4) continue;
            if (!Regex.IsMatch(leaf.Hardware, hardware)) continue;
            if (leaf.Group != group) continue;
            if (!Regex.IsMatch(leaf.Name, namePattern)) continue;
            return leaf;
        }
        return null;
    }

    /// <summary>在指定的一个硬件节点内按组/名精确查找（不再跨显卡匹配）。</summary>
    private static SensorLeaf? FindScoped(List<SensorLeaf> leaves, string hardware, string group, params string[] names)
    {
        foreach (var name in names)
        {
            foreach (var leaf in leaves)
            {
                if (leaf.Path.Length < 4) continue;
                if (!string.Equals(leaf.Hardware, hardware, StringComparison.Ordinal)) continue;
                if (leaf.Group != group) continue;
                if (leaf.Name != name) continue;
                return leaf;
            }
        }
        return null;
    }

    private static SensorLeaf? FindFirstScoped(List<SensorLeaf> leaves, string hardware, string group, string namePattern)
    {
        foreach (var leaf in leaves)
        {
            if (leaf.Path.Length < 4) continue;
            if (!string.Equals(leaf.Hardware, hardware, StringComparison.Ordinal)) continue;
            if (leaf.Group != group) continue;
            if (!Regex.IsMatch(leaf.Name, namePattern)) continue;
            return leaf;
        }
        return null;
    }

    public static int Metric(string text)
    {
        var match = Number.Match(text);
        if (!match.Success) throw new InvalidOperationException($"无法从 '{text}' 解析数值");
        var value = double.Parse(match.Value, CultureInfo.InvariantCulture);
        return (int)Math.Round(value, MidpointRounding.AwayFromZero);
    }

    private static bool TryMetric(string? text, out int value)
    {
        value = 0;
        if (!TryNumber(text, out var number)) return false;
        value = (int)Math.Round(number, MidpointRounding.AwayFromZero);
        return true;
    }

    /// <summary>取字符串里第一个数（可带小数），用于按 Used/Total 计算百分比。</summary>
    private static bool TryNumber(string? text, out double value)
    {
        value = 0;
        if (string.IsNullOrWhiteSpace(text)) return false;
        var match = Number.Match(text);
        if (!match.Success) return false;
        value = double.Parse(match.Value, CultureInfo.InvariantCulture);
        return true;
    }
}

public sealed class LhmClient : IDisposable
{
    private readonly HttpClient _http;
    private readonly string _url;
    private CancellationTokenSource? _cts;
    private Task? _loop;

    public DateTimeOffset? LastSuccess { get; private set; }
    public string? LastError { get; private set; }
    public LhmFrame? LastFrame { get; private set; }
    public bool Running { get; private set; }
    public event Action<LhmFrame>? FrameArrived;
    public event Action? StatusChanged;

    public TimeSpan DataAge => LastSuccess is { } last ? DateTimeOffset.Now - last : TimeSpan.MaxValue;

    public LhmClient(string url = "http://localhost:8085/data.json")
    {
        _url = url;
        _http = new HttpClient { Timeout = TimeSpan.FromSeconds(3) };
    }

    public void Start()
    {
        if (Running) return;
        Running = true;
        _cts = new CancellationTokenSource();
        _loop = Task.Run(() => LoopAsync(_cts.Token));
    }

    public async Task StopAsync()
    {
        Running = false;
        _cts?.Cancel();
        if (_loop is not null)
        {
            try { await _loop; } catch { /* cancelled */ }
        }
    }

    private async Task LoopAsync(CancellationToken token)
    {
        while (!token.IsCancellationRequested)
        {
            try
            {
                var json = await _http.GetStringAsync(_url, token).ConfigureAwait(false);
                var frame = LhmParser.Parse(json);
                LastFrame = frame;
                LastSuccess = DateTimeOffset.Now;
                LastError = null;
                FrameArrived?.Invoke(frame);
            }
            catch (OperationCanceledException) when (token.IsCancellationRequested)
            {
                return;
            }
            catch (Exception ex)
            {
                LastError = ex.Message;
                StatusChanged?.Invoke();
            }

            try { await Task.Delay(1000, token).ConfigureAwait(false); }
            catch (OperationCanceledException) { return; }
        }
    }

    public void Dispose()
    {
        _cts?.Cancel();
        _cts?.Dispose();
        _http.Dispose();
    }
}
