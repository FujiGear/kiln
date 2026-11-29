// SPDX-License-Identifier: MIT
// What a server window's button sent (ServerUiSubmit) and an opened Secret field (ServerUiSecret). The host
// (ServerUiHost.cs) builds a submit only after every check of docs/kiln/services/server-ui.md "Every message is checked"
// passed and every sealed secret opened; the secrets' plaintext lives in pinned buffers that Dispose clears, and the host
// disposes any the mod left when its Submit task completes.
using System.Diagnostics;
using System.Security.Cryptography;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace Kiln;

/// <summary>What a button sent.</summary>
public sealed class ServerUiSubmit
{
    private readonly IReadOnlyDictionary<string, string> _texts;
    private readonly IReadOnlyDictionary<string, bool> _toggles;
    private readonly Dictionary<string, ServerUiSecret?> _secrets;

    internal ServerUiSubmit(ServerUiViewer viewer, string window, string button, IReadOnlyDictionary<string, string> texts,
        IReadOnlyDictionary<string, bool> toggles, Dictionary<string, ServerUiSecret?> secrets)
    {
        Viewer = viewer;
        Window = window;
        Button = button;
        _texts = texts;
        _toggles = toggles;
        _secrets = secrets;
    }

    /// <summary>Who pressed the button: the connection's own player.</summary>
    public ServerUiViewer Viewer { get; }

    /// <summary>The window's id (<see cref="ServerWindow.Id"/>).</summary>
    public string Window { get; }

    /// <summary>The button's row id.</summary>
    public string Button { get; }

    /// <summary>A Text, Number or Choice field's value ("" when empty); null when the button does not send it.</summary>
    public string? Text(string rowId) => _texts.TryGetValue(rowId, out var v) ? v : null;

    /// <summary>A toggle's value; null when the button does not send it.</summary>
    public bool? Toggle(string rowId) => _toggles.TryGetValue(rowId, out var v) ? v : null;

    /// <summary>A Secret field, opened (null when not sent or empty). Dispose it as soon as it is used.</summary>
    public ServerUiSecret? Secret(string rowId) => _secrets.TryGetValue(rowId, out var v) ? v : null;

    /// <summary>The host: every secret cleared, used or not (after the mod's Submit task completed).</summary>
    internal void DisposeSecrets()
    {
        foreach (var s in _secrets.Values) s?.Dispose();
    }

    internal int SecretCount => _secrets.Count;
}

/// <summary>An opened secret: the UTF-8 bytes in a pinned buffer that Dispose clears. Never a string: ToString is
/// "[secret]", it does not serialize, and it is never logged.</summary>
[DebuggerDisplay("[secret]")]
[JsonConverter(typeof(ServerUiSecretRefusal))]
public sealed class ServerUiSecret : IDisposable
{
    private readonly object _gate = new();
    private byte[]? _bytes;
    private readonly int _length;

    /// <summary>Takes the first <paramref name="length"/> bytes of <paramref name="source"/> into a new pinned buffer (the
    /// caller clears its own copy).</summary>
    internal ServerUiSecret(ReadOnlySpan<byte> source, int length)
    {
        _bytes = GC.AllocateArray<byte>(Math.Max(1, length), pinned: true);
        source[..length].CopyTo(_bytes);
        _length = length;
    }

    /// <summary>How many UTF-8 bytes the secret has (also after Dispose).</summary>
    public int ByteLength => _length;

    /// <summary>Copies the UTF-8 bytes into <paramref name="destination"/>.</summary>
    /// <exception cref="ArgumentException">The destination is shorter than <see cref="ByteLength"/>.</exception>
    /// <exception cref="ObjectDisposedException">After Dispose.</exception>
    public void CopyUtf8To(Span<byte> destination)
    {
        lock (_gate)
        {
            ObjectDisposedException.ThrowIf(_bytes is null, this);
            if (destination.Length < _length) throw new ArgumentException($"the destination has {destination.Length} bytes and the secret {_length}", nameof(destination));
            _bytes.AsSpan(0, _length).CopyTo(destination);
        }
    }

    /// <summary>Always "[secret]": the bytes never become a string here.</summary>
    public override string ToString() => "[secret]";

    /// <summary>Clears the bytes; every later call but ToString and Dispose throws <see cref="ObjectDisposedException"/>.</summary>
    public void Dispose()
    {
        lock (_gate)
        {
            if (_bytes is null) return;
            CryptographicOperations.ZeroMemory(_bytes);
            _bytes = null;
        }
    }

    internal bool Disposed
    {
        get
        {
            lock (_gate) return _bytes is null;
        }
    }
}

/// <summary>System.Text.Json refuses a <see cref="ServerUiSecret"/> both ways: a secret never goes into JSON.</summary>
internal sealed class ServerUiSecretRefusal : JsonConverter<ServerUiSecret>
{
    public override ServerUiSecret Read(ref Utf8JsonReader reader, Type typeToConvert, JsonSerializerOptions options) =>
        throw new NotSupportedException("a server window's secret is never read from JSON");

    public override void Write(Utf8JsonWriter writer, ServerUiSecret value, JsonSerializerOptions options) =>
        throw new NotSupportedException("a server window's secret is never written as JSON");
}
