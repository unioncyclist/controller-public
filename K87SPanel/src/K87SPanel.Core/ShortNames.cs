namespace K87SPanel.Core;

/// <summary>
/// The panel can only show four characters from [A-Z0-9]; every other byte has no
/// glyph. Short names are bound to the audio endpoint GUID so a renamed device does
/// not lose its label.
/// </summary>
public static class ShortNameMap
{
    public static readonly IReadOnlyDictionary<string, string> Defaults =
        new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["HEAD"] = "HEAD",
            ["SPKR"] = "SPKR",
            ["SPEAKER"] = "SPKR",
            ["HDMI"] = "HDMI",
            ["USBC"] = "USBC",
            ["BLUE"] = "BLUE",
            ["NAHI"] = "NAHI",
            ["VIRT"] = "VIRT",
        };

    // First match wins, mirroring the verified PowerShell bridge.
    private static readonly (string[] Words, string Short)[] Patterns =
    {
        (new[] { "耳机", "HEAD", "BUDS", "EARBUD", "EARPHONE" }, "HEAD"),
        (new[] { "扬声器", "SPEAKER", "SPKR" }, "SPKR"),
        (new[] { "HDMI", "NVIDIA", "DISPLAY", "显示器" }, "HDMI"),
        (new[] { "USB", "USBC", "USB AUDIO", "USB-C" }, "USBC"),
        (new[] { "蓝牙", "BLUETOOTH", "BT AUDIO" }, "BLUE"),
        (new[] { "NAHIMIC" }, "NAHI"),
        (new[] { "VIRTUAL", "虚拟" }, "VIRT"),
    };

    /// <summary>Upper-cases and keeps the first four [A-Z0-9] characters, space padded.</summary>
    public static string Sanitize(string? text)
    {
        if (string.IsNullOrWhiteSpace(text)) return "????";
        var chars = new List<char>(4);
        foreach (var ch in text.ToUpperInvariant())
        {
            if (ch is >= 'A' and <= 'Z' or >= '0' and <= '9') chars.Add(ch);
            if (chars.Count == 4) break;
        }
        if (chars.Count == 0) return "????";
        return new string(chars.ToArray()).PadRight(4);
    }

    public static string Derive(string? friendlyName)
    {
        if (string.IsNullOrWhiteSpace(friendlyName)) return "????";
        foreach (var (words, shortName) in Patterns)
        {
            foreach (var word in words)
            {
                if (friendlyName.Contains(word, StringComparison.OrdinalIgnoreCase))
                    return shortName;
            }
        }
        return Sanitize(friendlyName);
    }

    public static string Resolve(string endpointId, string? friendlyName, IReadOnlyDictionary<string, string> overrides)
    {
        var guid = EndpointGuid(endpointId);
        if (guid.Length != 0 && overrides.TryGetValue(guid, out var custom) && !string.IsNullOrWhiteSpace(custom))
            return Sanitize(custom);
        return Derive(friendlyName);
    }

    /// <summary>"{0.0.0.00000000}.{02effa0f-...}" → "{02effa0f-...}".</summary>
    public static string EndpointGuid(string? endpointId)
    {
        if (string.IsNullOrWhiteSpace(endpointId)) return "";
        var text = endpointId.Trim();
        var start = text.LastIndexOf('{');
        if (start < 0 || !text.EndsWith('}')) return "";
        return text[start..];
    }
}
