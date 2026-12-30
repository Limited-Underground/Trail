namespace MeshTrail.Core.Connection;

/// <summary>
/// One Bluetooth link to a board. The real one is in MeshTrail.Platform; the tests use a fake board. Frames and the
/// loss of the link come through the two callbacks given to <see cref="OpenLink"/>, on any thread.
/// </summary>
public interface IBoardLink : IAsyncDisposable
{
    Task OpenAsync(CancellationToken cancel);
    Task<byte[]> ReadInfoAsync(CancellationToken cancel);

    /// <summary>Writes one frame with the board's answer awaited; a refusal is a <see cref="WriteRefusedException"/>.</summary>
    Task WriteAsync(byte[] frame, CancellationToken cancel);
}

public delegate IBoardLink OpenLink(Action<byte[]> onFrame, Action onLost);

/// <summary>The board refused a write with this Bluetooth (ATT) error.</summary>
public sealed class WriteRefusedException(byte code) : Exception($"ATT error 0x{code:x2}")
{
    /// <summary>The board does not have this command. The link stays.</summary>
    public const byte NotSupported = 0x06;

    /// <summary>The board is busy and took nothing: the same frame may go again.</summary>
    public const byte Busy = 0x11;

    public byte Code { get; } = code;
}

public enum BoardProblem
{
    /// <summary>The Bluetooth link could not be made, or was lost.</summary>
    Link,
    /// <summary>Windows or the board no longer holds the pairing. Trying again cannot help.</summary>
    PairingLost,
    /// <summary>The board belongs to someone else.</summary>
    Refused,
    NoAnswer,
    Busy,
    NotSupported,
    AppTooOld,
    DeviceTooOld,
    /// <summary>The board answered something this app does not understand.</summary>
    BadAnswer,
    NotSaved,
    Pairing,
    /// <summary>A chat could not be started, changed or written to.</summary>
    Chat,
}

/// <summary>A failure with words that can be shown to the person.</summary>
public class BoardException(BoardProblem problem, string message, Exception? inner = null) : Exception(message, inner)
{
    public BoardProblem Problem { get; } = problem;

    /// <summary>Trying again by itself cannot help.</summary>
    public bool IsFinal => Problem is BoardProblem.PairingLost or BoardProblem.Refused;

    /// <summary>The Bluetooth step that failed, and what Windows said: a kind of error and its number only.</summary>
    public string? Step { get; set; }
    public string? Cause { get; init; }

    /// <summary>What the log gets. Never the words, and never the text of what Windows threw.</summary>
    public string ForLog => $"problem={Problem}{(Step is null ? "" : $" step={Step}")}{(Cause is null ? "" : $" cause={Cause}")}";

    public static string CauseOf(Exception e) => $"{e.GetType().Name} 0x{e.HResult:x8}";
}

/// <summary>
/// What happened, for a support log. Only names of steps, kinds, counts and results are ever given to it: no
/// payload, code, key, position or message text.
/// </summary>
public interface ISessionLog
{
    void Write(string step, string detail = "");
}

public enum ConnectionState { Disconnected, Connecting, Connected, Reconnecting, Refused, PairingLost }

/// <summary>How long to wait. The defaults are the Android app's and the PC test tool's; tests use short ones.</summary>
public sealed record SessionTimings
{
    public TimeSpan Claim { get; init; } = TimeSpan.FromSeconds(30);
    public TimeSpan Negotiation { get; init; } = TimeSpan.FromSeconds(15);
    public TimeSpan Request { get; init; } = TimeSpan.FromSeconds(6);
    public TimeSpan BusyWait { get; init; } = TimeSpan.FromMilliseconds(500);
    public int BusyTries { get; init; } = 10;
    public TimeSpan[] FirstConnectWaits { get; init; } = [TimeSpan.FromSeconds(3), TimeSpan.FromSeconds(6)];
    public TimeSpan[] ReconnectWaits { get; init; } = [TimeSpan.FromSeconds(1), TimeSpan.FromSeconds(2), TimeSpan.FromSeconds(4)];
    public TimeSpan ReconnectPeriod { get; init; } = TimeSpan.FromSeconds(15);

    /// <summary>The board must have sent nothing for this long before the app closes the link.</summary>
    public TimeSpan QuietBeforeClose { get; init; } = TimeSpan.FromSeconds(1);
    public TimeSpan QuietLimit { get; init; } = TimeSpan.FromSeconds(4);
}
