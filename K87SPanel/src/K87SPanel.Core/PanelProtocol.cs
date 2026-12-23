using System.Globalization;
using System.Text;

namespace K87SPanel.Core;

public sealed record PerfSample(
    int CpuTemp, int CpuLoad, int GpuTemp, int GpuLoad,
    int MemLoad, int VramLoad, int CpuPower, int GpuPower)
{
    public static readonly PerfSample Empty = new(0, 0, 0, 0, 0, 0, 0, 0);

    public string ToFrame()
    {
        static int Clamp(int v, int lo, int hi) => Math.Clamp(v, lo, hi);
        var sb = new StringBuilder(48);
        sb.Append('$')
          .Append(Clamp(CpuTemp, -20, 150)).Append(',')
          .Append(Clamp(CpuLoad, 0, 100)).Append(',')
          .Append(Clamp(GpuTemp, -20, 150)).Append(',')
          .Append(Clamp(GpuLoad, 0, 100)).Append(',')
          .Append(Clamp(MemLoad, 0, 100)).Append(',')
          .Append(Clamp(VramLoad, 0, 100)).Append(',')
          .Append(Clamp(CpuPower, 0, 999)).Append(',')
          .Append(Clamp(GpuPower, 0, 999));
        return sb.ToString();
    }
}

public abstract record McuMessage(string Raw);

public sealed record StateRequest(string Raw) : McuMessage(Raw);
public sealed record VolumeCommand(string Raw, int Volume) : McuMessage(Raw);
public sealed record SpeakerMuteCommand(string Raw, bool Mute) : McuMessage(Raw);
public sealed record MicMuteCommand(string Raw, bool Mute) : McuMessage(Raw);
public sealed record DeviceStepCommand(string Raw, int Steps) : McuMessage(Raw);
/// <summary>#S,&lt;0|1&gt;: true = the MCU asks the PC to turn the display on.</summary>
public sealed record ScreenCommand(string Raw, bool On) : McuMessage(Raw);
/// <summary>#H,&lt;present&gt;,&lt;off&gt;,&lt;auto&gt;[,&lt;cause&gt;]: cause = 0 亮 / 1 B6 手动 / 2 自动无人 / 3 PC 熄屏.</summary>
public sealed record HealthReport(string Raw, bool Present, bool ScreenOff, bool AutoOn, int Cause = 0) : McuMessage(Raw);
public sealed record UnknownMessage(string Raw) : McuMessage(Raw);

/// <summary>
/// The ASCII line protocol shared with the panel firmware. This type only parses and
/// formats bytes; it never touches a device.
/// </summary>
public static class PanelProtocol
{
    public const int PresenceDelayMinMs = 1000;
    public const int PresenceDelayMaxMs = 600_000;

    public static bool TryParse(string raw, out McuMessage message)
    {
        message = new UnknownMessage(raw ?? "");
        if (string.IsNullOrWhiteSpace(raw)) return false;

        var line = raw.Trim();
        if (line.Length == 0) return false;
        if (line[0] != '#') return false;

        var parts = line[1..].Split(',');
        var head = parts[0].Trim().ToUpperInvariant();
        switch (head)
        {
            case "P":
                if (parts.Length != 1) return Bad(raw, out message);
                message = new StateRequest(raw);
                return true;

            case "V":
                if (parts.Length != 2 || !TryInt(parts[1], 0, 100, out var vol)) return Bad(raw, out message);
                message = new VolumeCommand(raw, vol);
                return true;

            case "M":
                if (parts.Length != 2 || !TryInt(parts[1], 0, 1, out var mute)) return Bad(raw, out message);
                message = new SpeakerMuteCommand(raw, mute == 1);
                return true;

            case "Q":
                if (parts.Length != 2 || !TryInt(parts[1], 0, 1, out var mic)) return Bad(raw, out message);
                message = new MicMuteCommand(raw, mic == 1);
                return true;

            case "D":
                if (parts.Length != 2 || !TryInt(parts[1], -9, 9, out var steps) || steps == 0)
                    return Bad(raw, out message);
                message = new DeviceStepCommand(raw, steps);
                return true;

            case "S":
                if (parts.Length != 2 || !TryInt(parts[1], 0, 1, out var on)) return Bad(raw, out message);
                message = new ScreenCommand(raw, on == 1);
                return true;

            case "H":
            {
                // 4 parts = 旧固件的 3 字段；5 parts = 追加了熄灭原因（cause）。
                if ((parts.Length != 4 && parts.Length != 5)
                    || !TryInt(parts[1], 0, 1, out var present)
                    || !TryInt(parts[2], 0, 1, out var off)
                    || !TryInt(parts[3], 0, 1, out var auto))
                    return Bad(raw, out message);
                var cause = 0;
                if (parts.Length == 5 && !TryInt(parts[4], 0, 3, out cause))
                    return Bad(raw, out message);
                message = new HealthReport(raw, present == 1, off == 1, auto == 1, cause);
                return true;
            }

            default:
                message = new UnknownMessage(raw);
                return false;
        }
    }

    private static bool Bad(string raw, out McuMessage message)
    {
        message = new UnknownMessage(raw);
        return false;
    }

    private static bool TryInt(string text, int min, int max, out int value)
    {
        value = 0;
        if (!int.TryParse(text.Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out var parsed))
            return false;
        if (parsed < min || parsed > max) return false;
        value = parsed;
        return true;
    }

    public static string PresenceDelayLine(int milliseconds)
    {
        var ms = Math.Clamp(milliseconds, PresenceDelayMinMs, PresenceDelayMaxMs);
        return $"!T,{ms}";
    }

    public static string GameModeLine(bool on) => $"!G,{(on ? 1 : 0)}";

    public static string WakeReportLine(bool displayOn) => $"!W,{(displayOn ? 1 : 0)}";

    /// <summary>
    /// !X,&lt;0|1&gt;: Windows display power state (2026-12-05). 0 = the display is off
    /// (Windows' own idle/lock timeout, not our DPMS request), 1 = on. A state line, so it
    /// is idempotent and safe to resend on every panel reconnect; the firmware blanks the
    /// panel for 0 but never answers with #S (the PC owns the display power).
    /// </summary>
    public static string DisplayStateLine(bool displayOn) => $"!X,{(displayOn ? 1 : 0)}";

    public static string SnapshotLine(int volume, bool speakerMute, int index, int count, string shortName, bool micMute, int micCount)
    {
        var name = ShortNameMap.Sanitize(shortName);
        return $"!S,{Math.Clamp(volume, 0, 100)},{OneZero(speakerMute)},{Math.Clamp(index, 0, 99)},{Math.Clamp(count, 0, 99)},{name},{OneZero(micMute)},{Math.Clamp(micCount, 0, 99)}";
    }

    public static string VolumeLine(int volume, bool speakerMute) =>
        $"!V,{Math.Clamp(volume, 0, 100)},{OneZero(speakerMute)}";

    public static string MicLine(bool micMute, int micCount) =>
        $"!Q,{OneZero(micMute)},{Math.Clamp(micCount, 0, 99)}";

    public static string DeviceLine(int index, int count, string shortName) =>
        $"!D,{Math.Clamp(index, 0, 99)},{Math.Clamp(count, 0, 99)},{ShortNameMap.Sanitize(shortName)}";

    public static string ErrorLine(string command, int code) =>
        $"!E,{(string.IsNullOrWhiteSpace(command) ? "V" : command.Trim())},{Math.Clamp(code, 0, 99)}";

    private static string OneZero(bool value) => value ? "1" : "0";
}
