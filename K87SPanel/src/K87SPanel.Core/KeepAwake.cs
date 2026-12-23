using System.Runtime.InteropServices;

namespace K87SPanel.Core;

/// <summary>
/// Holds a Windows "display required" execution-state request while a person is at the desk,
/// so the idle screen timeout does not fire.
///
/// Deliberately **not** an input feature: no hooks, no <c>GetLastInputInfo</c> polling, no
/// injected HID reports. It only asks the power manager not to blank the display, which is
/// the same documented API media players use.
///
/// The request is per-thread, so it lives on a dedicated long-running thread; the thread
/// (and the request) disappears with the process, which is the fail-safe behaviour we want.
/// </summary>
public sealed class DisplayKeepAwake : IDisposable
{
    private const uint ES_CONTINUOUS = 0x80000000;
    private const uint ES_DISPLAY_REQUIRED = 0x00000002;

    private readonly ManualResetEventSlim _stop = new(false);
    private readonly object _gate = new();
    private Thread? _thread;

    /// <summary>True while the request is being held (a dedicated thread is alive).</summary>
    public bool Held
    {
        get { lock (_gate) return _thread is not null; }
    }

    /// <summary>Last Win32 failure text, or null when the request was accepted.</summary>
    public string? LastError { get; private set; }

    public bool Acquire()
    {
        lock (_gate)
        {
            if (_thread is not null) return true;

            _stop.Reset();
            LastError = null;
            var thread = new Thread(HoldLoop)
            {
                IsBackground = true,
                Name = "K87SPanel.KeepAwake",
            };
            _thread = thread;
            try
            {
                thread.Start();
            }
            catch (Exception ex)
            {
                _thread = null;
                LastError = ex.Message;
                return false;
            }
            return true;
        }
    }

    public void Release()
    {
        Thread? thread;
        lock (_gate)
        {
            thread = _thread;
            _thread = null;
        }
        if (thread is null) return;

        _stop.Set();
        try { thread.Join(2000); } catch { /* shutting down */ }
        _stop.Reset();
    }

    private void HoldLoop()
    {
        // ES_CONTINUOUS keeps the request until the same thread clears it, so this thread must
        // stay alive for the whole hold.
        if (SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED) == 0)
        {
            LastError = $"SetThreadExecutionState failed, error {Marshal.GetLastWin32Error()}";
            Log.Warn("keepawake", LastError);
            return;
        }

        while (!_stop.Wait(250)) { }

        SetThreadExecutionState(ES_CONTINUOUS);
    }

    public void Dispose()
    {
        Release();
        _stop.Dispose();
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern uint SetThreadExecutionState(uint esFlags);
}
