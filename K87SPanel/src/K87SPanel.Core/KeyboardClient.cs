using System.Diagnostics;
using System.Net.Http;
using System.Net.Http.Headers;
using System.Text;
using System.Text.Json;

namespace K87SPanel.Core;

public sealed record ServiceResult(bool Ok, string? Code, string? Message, JsonElement Result)
{
    public static ServiceResult Fail(string code, string message) =>
        new(false, code, message, default);
}

/// <summary>
/// Thin client for the already-verified local K87S service (127.0.0.1:47322).
/// The panel app never speaks the HID protocol itself: every write goes through the
/// service so the single-writer / snapshot / read-back invariants stay in one place.
/// </summary>
public sealed class KeyboardClient : IDisposable
{
    public const string DefaultBaseUrl = "http://127.0.0.1:47322";

    private readonly HttpClient _http;
    private readonly string _baseUrl;

    public KeyboardClient(string baseUrl = DefaultBaseUrl)
    {
        _baseUrl = baseUrl.TrimEnd('/');
        _http = new HttpClient { Timeout = TimeSpan.FromSeconds(20) };
    }

    public string BaseUrl => _baseUrl;

    public static string TokenPath => Path.Combine(
        Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "K87SControl", "token");

    public string? ReadToken()
    {
        try
        {
            var path = TokenPath;
            if (!File.Exists(path)) return null;
            var token = File.ReadAllText(path).Trim();
            return token.Length == 0 ? null : token;
        }
        catch
        {
            return null;
        }
    }

    public async Task<bool> HealthAsync(CancellationToken token = default)
    {
        try
        {
            using var request = new HttpRequestMessage(HttpMethod.Get, _baseUrl + "/v1/health");
            var secret = ReadToken();
            if (secret is not null)
                request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", secret);
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(3));
            using var response = await _http.SendAsync(request, timeout.Token).ConfigureAwait(false);
            return response.IsSuccessStatusCode;
        }
        catch
        {
            return false;
        }
    }

    /// <summary>Starts the Python service hidden when it is not already listening.</summary>
    public async Task<bool> EnsureServiceAsync(AppConfig config, CancellationToken token = default)
    {
        if (await HealthAsync(token).ConfigureAwait(false)) return true;

        var script = ResolveServiceScript(config);
        if (script is null)
        {
            Log.Error("keyboard", "找不到 k87s.py（可在设置里指定路径）");
            return false;
        }

        var python = ResolvePython(config);
        if (python is null)
        {
            Log.Error("keyboard", "找不到 pythonw/python，可在设置里指定");
            return false;
        }

        try
        {
            var info = new ProcessStartInfo(python)
            {
                UseShellExecute = false,
                CreateNoWindow = true,
                WindowStyle = ProcessWindowStyle.Hidden,
                WorkingDirectory = Path.GetDirectoryName(script)!,
                RedirectStandardOutput = true,
                RedirectStandardError = true,
            };
            info.ArgumentList.Add(script);
            info.ArgumentList.Add("serve");
            var process = Process.Start(info);
            if (process is null) return false;
            process.OutputDataReceived += (_, e) => { if (!string.IsNullOrWhiteSpace(e.Data)) Log.Info("service", e.Data); };
            process.ErrorDataReceived += (_, e) => { if (!string.IsNullOrWhiteSpace(e.Data)) Log.Warn("service", e.Data); };
            process.BeginOutputReadLine();
            process.BeginErrorReadLine();
            Log.Info("keyboard", $"已启动键盘服务 {python} {script}");
        }
        catch (Exception ex)
        {
            Log.Error("keyboard", $"启动键盘服务失败：{ex.Message}");
            return false;
        }

        for (var i = 0; i < 40; i++)
        {
            await Task.Delay(250, token).ConfigureAwait(false);
            if (await HealthAsync(token).ConfigureAwait(false) && ReadToken() is not null)
                return true;
        }

        Log.Error("keyboard", "键盘服务启动后仍不可用（检查 python 与服务脚本）");
        return false;
    }

    public static string? ResolveServiceScript(AppConfig config)
    {
        if (!string.IsNullOrWhiteSpace(config.ServiceScript) && File.Exists(config.ServiceScript))
            return Path.GetFullPath(config.ServiceScript);

        var env = Environment.GetEnvironmentVariable("K87S_SERVICE_SCRIPT");
        if (!string.IsNullOrWhiteSpace(env) && File.Exists(env)) return Path.GetFullPath(env);

        var dir = new DirectoryInfo(AppContext.BaseDirectory);
        for (var i = 0; i < 8 && dir is not null; i++, dir = dir.Parent)
        {
            var candidate = Path.Combine(dir.FullName, "k87s.py");
            if (File.Exists(candidate)) return candidate;
        }
        return null;
    }

    public static string? ResolvePython(AppConfig config)
    {
        if (!string.IsNullOrWhiteSpace(config.PythonPath) && File.Exists(config.PythonPath))
            return config.PythonPath;

        var candidates = new[] { "pythonw.exe", "python.exe" };
        foreach (var candidate in candidates)
        {
            var found = WhereIs(candidate);
            if (found is not null) return found;
        }
        return null;
    }

    private static string? WhereIs(string executable)
    {
        try
        {
            var path = Environment.GetEnvironmentVariable("PATH") ?? "";
            foreach (var dir in path.Split(';', StringSplitOptions.RemoveEmptyEntries))
            {
                var full = Path.Combine(dir.Trim(), executable);
                if (File.Exists(full)) return full;
            }
        }
        catch { /* ignore */ }
        return null;
    }

    public async Task<JsonElement?> GetAsync(string path, CancellationToken token = default)
    {
        var result = await CallAsync(HttpMethod.Get, path, null, token).ConfigureAwait(false);
        return result.Ok ? result.Result : null;
    }

    public async Task<ServiceResult> CallAsync(HttpMethod method, string path, object? body, CancellationToken token = default)
    {
        try
        {
            using var request = new HttpRequestMessage(method, _baseUrl + path);
            var secret = ReadToken();
            if (secret is not null) request.Headers.Authorization = new AuthenticationHeaderValue("Bearer", secret);
            if (body is not null)
            {
                var json = body as string ?? JsonSerializer.Serialize(body, JsonDefaults.Options);
                request.Content = new StringContent(json, Encoding.UTF8, "application/json");
            }

            using var response = await _http.SendAsync(request, token).ConfigureAwait(false);
            var text = await response.Content.ReadAsStringAsync(token).ConfigureAwait(false);
            using var doc = JsonDocument.Parse(text);
            var root = doc.RootElement.Clone();
            if (root.TryGetProperty("ok", out var ok) && ok.ValueKind == JsonValueKind.True)
                return new ServiceResult(true, null, null, root.TryGetProperty("result", out var r) ? r : default);

            string? code = null, message = null;
            if (root.TryGetProperty("error", out var error))
            {
                if (error.TryGetProperty("code", out var c)) code = c.GetString();
                if (error.TryGetProperty("message", out var m)) message = m.GetString();
            }
            return new ServiceResult(false, code ?? $"http_{(int)response.StatusCode}", message ?? "服务返回失败", default);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested)
        {
            return ServiceResult.Fail("cancelled", "操作已取消");
        }
        catch (Exception ex)
        {
            return ServiceResult.Fail("unreachable", ex.Message);
        }
    }

    public Task<ServiceResult> SwitchAsync(bool on, CancellationToken token = default) =>
        CallAsync(HttpMethod.Post, "/v1/lighting", new Dictionary<string, object?> { ["lighting"] = on }, token);

    /// <summary>Service-preset shortcut, e.g. "off" = both zones dark in one verified packet.</summary>
    public Task<ServiceResult> PresetAsync(string name, CancellationToken token = default) =>
        CallAsync(HttpMethod.Post, "/v1/preset", new Dictionary<string, object?> { ["name"] = name }, token);

    public Task<ServiceResult> ApplyPresetAsync(LightingPreset preset, CancellationToken token = default)
    {
        var payload = preset.ToPayload();
        var body = new Dictionary<string, object?>();
        if (payload.Main.Count > 0) body["main"] = payload.Main;
        if (payload.Side.Count > 0) body["side"] = payload.Side;
        return CallAsync(HttpMethod.Post, "/v1/lighting", body, token);
    }

    public async Task<bool> IsDeviceConnectedAsync(CancellationToken token = default)
    {
        var status = await GetAsync("/v1/status", token).ConfigureAwait(false);
        return status is { } s && s.TryGetProperty("connected", out var c) && c.ValueKind == JsonValueKind.True;
    }

    public void Dispose() => _http.Dispose();
}
