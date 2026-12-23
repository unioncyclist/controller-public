using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace K87SPanel.Core;

public sealed record AudioDevice(string Id, string Name, string Short, int Index, bool IsDefault);

/// <summary>
/// Core Audio access, ported from the verified PowerShell bridge. The undocumented
/// IPolicyConfig IID is the one that returns E_NOINTERFACE-free default switching on
/// this build; the commonly copied 568b9108 IID belongs to a different interface.
/// </summary>
public sealed class AudioService
{
    private const int DeviceStateActive = 0x00000001;
    private const int ClsCtxAll = 23;
    private static readonly Guid IidAudioEndpointVolume = new("5CDF2C82-841E-4546-9722-0CF74078229A");

    private readonly Func<IReadOnlyDictionary<string, string>> _shortNameOverrides;
    private bool _cursorValid;
    private int _cursor;
    private int _cursorCount;
    private DateTimeOffset _cursorTick;

    public AudioService(Func<IReadOnlyDictionary<string, string>> shortNameOverrides)
    {
        _shortNameOverrides = shortNameOverrides;
    }

    // ------------------------------------------------------------------ devices

    public IReadOnlyList<AudioDevice> GetRenderDevices()
    {
        var ids = IdsOf(EDataFlow.Render, DeviceStateActive);
        var defaultId = TryGetDefaultRenderId();
        var devices = new List<AudioDevice>(ids.Count);
        var index = 0;
        foreach (var id in ids)
        {
            var name = EndpointFriendlyName(id, "Render");
            var shortName = ShortNameMap.Resolve(id, name, _shortNameOverrides());
            devices.Add(new AudioDevice(id, name, shortName, index, string.Equals(id, defaultId, StringComparison.OrdinalIgnoreCase)));
            index++;
        }
        return devices;
    }

    public (int Index, int Count, AudioDevice? Default) DefaultDevice()
    {
        var devices = GetRenderDevices();
        var index = devices.ToList().FindIndex(d => d.IsDefault);
        if (index < 0) index = 0;
        return (index, devices.Count, devices.Count > 0 ? devices[index] : null);
    }

    /// <summary>
    /// Steps the default output device with the same 3-second cursor the verified
    /// bridge used, so a fast knob spin accumulates instead of re-reading a lagging default.
    /// </summary>
    public (int Index, int Count, AudioDevice Device) StepDevice(int steps)
    {
        var devices = GetRenderDevices();
        if (devices.Count == 0) throw new InvalidOperationException("没有可用的音频输出设备");

        var now = DateTimeOffset.Now;
        var useCursor = _cursorValid && _cursorCount == devices.Count
                        && (now - _cursorTick).TotalSeconds < 3;
        var index = useCursor
            ? _cursor
            : Math.Max(0, devices.ToList().FindIndex(d => d.IsDefault));

        var count = devices.Count;
        index = steps >= 0
            ? (index + steps) % count
            : ((index - Math.Abs(steps)) % count + count) % count;

        _cursor = index;
        _cursorCount = count;
        _cursorTick = now;
        _cursorValid = true;
        return (index, count, devices[index]);
    }

    public void SetDefaultEndpoint(string deviceId)
    {
        var policy = (IPolicyConfig)new PolicyConfigClient();
        for (var role = 0; role < 3; role++)
        {
            var hr = policy.SetDefaultEndpoint(deviceId, (ERole)role);
            if (hr != 0) Marshal.ThrowExceptionForHR(hr);
        }
    }

    // ------------------------------------------------------------------- volume

    public (int Volume, bool Mute) GetRenderVolume()
    {
        var volume = ActivateDefaultVolume(EDataFlow.Render);
        var hr = volume.GetMasterVolumeLevelScalar(out var scalar);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
        hr = volume.GetMute(out var mute);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
        return ((int)Math.Round(scalar * 100.0, MidpointRounding.AwayFromZero), mute);
    }

    public void SetRenderVolume(int percent)
    {
        var volume = ActivateDefaultVolume(EDataFlow.Render);
        var hr = volume.SetMasterVolumeLevelScalar(Math.Clamp(percent, 0, 100) / 100.0f, Guid.Empty);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
    }

    public void SetRenderMute(bool mute)
    {
        var volume = ActivateDefaultVolume(EDataFlow.Render);
        var hr = volume.SetMute(mute, Guid.Empty);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
    }

    // ---------------------------------------------------------------------- mic

    public (bool AllMuted, int Muted, int Total) GetMicState()
    {
        var ids = IdsOf(EDataFlow.Capture, DeviceStateActive);
        var muted = 0;
        foreach (var id in ids)
        {
            try
            {
                var volume = ActivateVolume(DeviceById(id));
                if (volume.GetMute(out var now) == 0 && now) muted++;
            }
            catch { /* endpoint vanished */ }
        }
        return (ids.Count > 0 && muted == ids.Count, muted, ids.Count);
    }

    public int SetAllCaptureMute(bool mute)
    {
        var ids = IdsOf(EDataFlow.Capture, DeviceStateActive);
        var muted = 0;
        foreach (var id in ids)
        {
            try
            {
                var volume = ActivateVolume(DeviceById(id));
                if (volume.SetMute(mute, Guid.Empty) != 0) continue;
                if (volume.GetMute(out var now) == 0 && now) muted++;
            }
            catch { /* endpoint vanished */ }
        }
        return muted;
    }

    public string SnapshotLine()
    {
        var volume = 50;
        var speaker = 0;
        try
        {
            var state = GetRenderVolume();
            volume = state.Volume;
            speaker = state.Mute ? 1 : 0;
        }
        catch (Exception ex)
        {
            Log.Warn("audio", $"读取音量失败：{ex.Message}");
        }

        var index = 0;
        var count = 1;
        var name = "????";
        try
        {
            var (idx, cnt, device) = DefaultDevice();
            count = Math.Max(1, cnt);
            index = Math.Clamp(idx, 0, count - 1);
            if (device is not null) name = device.Short;
        }
        catch (Exception ex)
        {
            Log.Warn("audio", $"读取输出设备失败：{ex.Message}");
        }

        var mic = 0;
        var micCount = 0;
        try
        {
            var state = GetMicState();
            mic = state.AllMuted ? 1 : 0;
            micCount = state.Muted;
        }
        catch (Exception ex)
        {
            Log.Warn("audio", $"读取麦克风失败：{ex.Message}");
        }

        return PanelProtocol.SnapshotLine(volume, speaker == 1, index, count, name, mic == 1, micCount);
    }

    // ------------------------------------------------------------------ helpers

    private static IMMDeviceEnumerator NewEnumerator() => (IMMDeviceEnumerator)new MMDeviceEnumeratorComObject();

    private static IAudioEndpointVolume ActivateVolume(IMMDevice device)
    {
        var iid = IidAudioEndpointVolume;
        var hr = device.Activate(ref iid, ClsCtxAll, IntPtr.Zero, out var obj);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
        return (IAudioEndpointVolume)obj;
    }

    private static IAudioEndpointVolume ActivateDefaultVolume(EDataFlow flow)
    {
        var enumerator = NewEnumerator();
        var hr = enumerator.GetDefaultAudioEndpoint(flow, ERole.Console, out var device);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
        return ActivateVolume(device);
    }

    private static IMMDevice DeviceById(string id)
    {
        var hr = NewEnumerator().GetDevice(id, out var device);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
        return device;
    }

    private static string? TryGetDefaultRenderId()
    {
        try
        {
            var hr = NewEnumerator().GetDefaultAudioEndpoint(EDataFlow.Render, ERole.Console, out var device);
            if (hr != 0) return null;
            return device.GetId(out var id) == 0 ? id : null;
        }
        catch
        {
            return null;
        }
    }

    private static List<string> IdsOf(EDataFlow flow, int stateMask)
    {
        var result = new List<string>(8);
        var enumerator = NewEnumerator();
        var hr = enumerator.EnumAudioEndpoints(flow, stateMask, out var collection);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
        hr = collection.GetCount(out var count);
        if (hr != 0) Marshal.ThrowExceptionForHR(hr);
        for (var i = 0; i < count; i++)
        {
            if (collection.Item(i, out var device) != 0) continue;
            if (device.GetId(out var id) == 0 && !string.IsNullOrWhiteSpace(id)) result.Add(id);
        }
        return result;
    }

    /// <summary>
    /// Windows shows "扬声器 (Nahimic VAD)": endpoint description plus the device
    /// description in parentheses. Using only the first part makes several speakers
    /// indistinguishable, so prefer the composed name.
    /// </summary>
    public static string EndpointFriendlyName(string endpointId, string flow)
    {
        var guid = ShortNameMap.EndpointGuid(endpointId);
        if (guid.Length == 0) return "";
        try
        {
            var path = $@"SOFTWARE\Microsoft\Windows\CurrentVersion\MMDevices\Audio\{flow}\{guid}\Properties";
            using var baseKey = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64);
            using var key = baseKey.OpenSubKey(path);
            if (key is null) return "";

            var full = key.GetValue("{a45c254e-df1c-4efd-8020-67d146a850e0},14") as string;
            if (!string.IsNullOrWhiteSpace(full)) return full;

            var endpoint = key.GetValue("{a45c254e-df1c-4efd-8020-67d146a850e0},2") as string;
            var device = key.GetValue("{b3f8fa53-0004-438e-9003-51a46e139bfc},6") as string;

            if (!string.IsNullOrWhiteSpace(endpoint) && !string.IsNullOrWhiteSpace(device)
                && !string.Equals(endpoint, device, StringComparison.OrdinalIgnoreCase))
                return $"{endpoint} ({device})";
            if (!string.IsNullOrWhiteSpace(endpoint)) return endpoint!;
            return device ?? "";
        }
        catch
        {
            return "";
        }
    }

    // ------------------------------------------------------------ COM interop

    private enum EDataFlow { Render = 0, Capture = 1, All = 2 }
    private enum ERole { Console = 0, Multimedia = 1, Communications = 2 }

    [ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
    private class MMDeviceEnumeratorComObject { }

    [ComImport, Guid("870af99c-171d-4f9e-af0d-e63df40c2bc9")]
    private class PolicyConfigClient { }

    [ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IMMDeviceEnumerator
    {
        [PreserveSig] int EnumAudioEndpoints(EDataFlow dataFlow, int stateMask, out IMMDeviceCollection devices);
        [PreserveSig] int GetDefaultAudioEndpoint(EDataFlow dataFlow, ERole role, out IMMDevice device);
        [PreserveSig] int GetDevice(string id, out IMMDevice device);
        [PreserveSig] int RegisterEndpointNotificationCallback(IntPtr client);
        [PreserveSig] int UnregisterEndpointNotificationCallback(IntPtr client);
    }

    [ComImport, Guid("0BD7A1BE-7A1A-44DB-8397-CC5392387B5E"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IMMDeviceCollection
    {
        [PreserveSig] int GetCount(out int count);
        [PreserveSig] int Item(int index, out IMMDevice device);
    }

    [ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IMMDevice
    {
        [PreserveSig] int Activate(ref Guid iid, int clsCtx, IntPtr activationParams,
            [MarshalAs(UnmanagedType.IUnknown)] out object instance);
        [PreserveSig] int OpenPropertyStore(int access, out IntPtr properties);
        [PreserveSig] int GetId([MarshalAs(UnmanagedType.LPWStr)] out string id);
        [PreserveSig] int GetState(out int state);
    }

    [ComImport, Guid("5CDF2C82-841E-4546-9722-0CF74078229A"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IAudioEndpointVolume
    {
        [PreserveSig] int RegisterControlChangeNotify(IntPtr notify);
        [PreserveSig] int UnregisterControlChangeNotify(IntPtr notify);
        [PreserveSig] int GetChannelCount(out int count);
        [PreserveSig] int SetMasterVolumeLevel(float levelDb, Guid context);
        [PreserveSig] int SetMasterVolumeLevelScalar(float level, Guid context);
        [PreserveSig] int GetMasterVolumeLevel(out float levelDb);
        [PreserveSig] int GetMasterVolumeLevelScalar(out float level);
        [PreserveSig] int SetChannelVolumeLevel(int channel, float levelDb, Guid context);
        [PreserveSig] int SetChannelVolumeLevelScalar(int channel, float level, Guid context);
        [PreserveSig] int GetChannelVolumeLevel(int channel, out float levelDb);
        [PreserveSig] int GetChannelVolumeLevelScalar(int channel, out float level);
        [PreserveSig] int SetMute([MarshalAs(UnmanagedType.Bool)] bool mute, Guid context);
        [PreserveSig] int GetMute([MarshalAs(UnmanagedType.Bool)] out bool mute);
        [PreserveSig] int GetVolumeStepInfo(out int step, out int stepCount);
        [PreserveSig] int VolumeStepUp(Guid context);
        [PreserveSig] int VolumeStepDown(Guid context);
        [PreserveSig] int QueryHardwareSupport(out int mask);
        [PreserveSig] int GetVolumeRange(out float minDb, out float maxDb, out float incrementDb);
    }

    // Undocumented; 12 vtable slots, SetDefaultEndpoint is #11.
    [ComImport, Guid("f8679f50-850a-41cf-9c72-430f290290c8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IPolicyConfig
    {
        [PreserveSig] int GetMixFormat(string deviceName, out IntPtr format);
        [PreserveSig] int GetDeviceFormat(string deviceName, bool isDefault, out IntPtr format);
        [PreserveSig] int ResetDeviceFormat(string deviceName);
        [PreserveSig] int SetDeviceFormat(string deviceName, IntPtr endpointFormat, IntPtr mixFormat);
        [PreserveSig] int GetProcessingPeriod(string deviceName, bool isDefault, out long defaultPeriod, out long minimumPeriod);
        [PreserveSig] int SetProcessingPeriod(string deviceName, IntPtr period);
        [PreserveSig] int GetShareMode(string deviceName, out IntPtr mode);
        [PreserveSig] int SetShareMode(string deviceName, IntPtr mode);
        [PreserveSig] int GetPropertyValue(string deviceName, IntPtr key, IntPtr value);
        [PreserveSig] int SetPropertyValue(string deviceName, IntPtr key, IntPtr value);
        [PreserveSig] int SetDefaultEndpoint(string deviceName, ERole role);
        [PreserveSig] int SetEndpointVisibility(string deviceName, int visible);
    }
}
