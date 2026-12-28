namespace MeshTrail.Core.Connection;

/// <summary>The board's Bluetooth identifiers.</summary>
public static class BoardUuids
{
    /// <summary>An owned board advertises this.</summary>
    public static readonly Guid Service = new("5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d0");

    /// <summary>A board without an owner advertises only this, for 60 seconds after a restart.</summary>
    public static readonly Guid Pairable = new("5e0f2a00-7c6b-4ea3-a210-0c4f1f43b7d1");

    public static readonly Guid ProtocolInfo = new("5e0f2a01-7c6b-4ea3-a210-0c4f1f43b7d0");
    public static readonly Guid Command = new("5e0f2a02-7c6b-4ea3-a210-0c4f1f43b7d0");
    public static readonly Guid Stream = new("5e0f2a03-7c6b-4ea3-a210-0c4f1f43b7d0");
}

/// <summary>Where Windows finds a board. Not a secret, but it names one device: never write it to a log.</summary>
public readonly record struct BoardAddress(ulong Value, bool Random)
{
    public override string ToString() => "(board address)";
}

public static class SetupCode
{
    private const string Alphabet = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";

    /// <summary>The six characters a board without an owner shows and advertises; null for anything else.</summary>
    public static string? Parse(string? name) =>
        name is { Length: 6 } && name.All(c => Alphabet.Contains(c)) ? name : null;
}

/// <param name="Pairable">Without an owner and ready to pair.</param>
/// <param name="Code">The setup code, for a pairable board that has sent one.</param>
public sealed record FoundBoard(BoardAddress Address, bool Pairable, string? Code, int Signal);

/// <summary>
/// Puts together what boards advertise. Windows reports the advertisement and the scan response separately, so
/// the service and the name of one board can arrive apart.
/// </summary>
public sealed class BoardFinder
{
    private readonly Lock gate = new();
    private readonly Dictionary<BoardAddress, (HashSet<Guid> Services, string? Name, int Signal)> seen = [];

    /// <summary>The board as known now; null when this is not a MeshTrail board, or not one yet.</summary>
    public FoundBoard? Add(BoardAddress address, IEnumerable<Guid> services, string? name, int signal)
    {
        lock (gate)
        {
            var known = seen.TryGetValue(address, out var before) ? before : ([], null, signal);
            known.Signal = signal;
            // A board that gets or loses its owner changes from one identifier to the other: the newest counts.
            var ours = services.Where(s => s == BoardUuids.Service || s == BoardUuids.Pairable).ToHashSet();
            if (ours.Count > 0) known.Services = ours;
            if (!string.IsNullOrEmpty(name)) known.Name = name;
            seen[address] = known;
            // Both identifiers together is not a state a board has.
            if (known.Services.Count != 1) return null;
            var pairable = known.Services.Contains(BoardUuids.Pairable);
            return new FoundBoard(address, pairable, pairable ? SetupCode.Parse(known.Name) : null, signal);
        }
    }
}

/// <summary>
/// Windows reports a message size of 23 until its exchange with the board finishes, a moment after the connect.
/// </summary>
public static class MessageSize
{
    public static async Task<int> SettledAsync(Func<int> read, Func<bool> connected, int needed, TimeSpan limit,
        TimeSpan pause, CancellationToken cancel)
    {
        var until = DateTime.UtcNow + limit;
        var size = read();
        while (size < needed && connected() && DateTime.UtcNow < until)
        {
            await Task.Delay(pause, cancel).ConfigureAwait(false);
            if (connected()) size = read();
        }
        return size;
    }
}
