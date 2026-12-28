using System.Buffers.Binary;
using System.Text;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Tests;

/// <summary>Answers like the board's companion service: the claim in profile 0, then requests in profile 5.</summary>
internal sealed class FakeBoard
{
    public const uint Nonce = 0x0a0b0c0d;
    public static readonly byte[] Correlation = [.. Enumerable.Range(0xa0, 16).Select(i => (byte)i)];

    public byte[] ResultCorrelation = Correlation;
    public ClaimOutcome ClaimAnswer = ClaimOutcome.Accepted;
    public CompatibilityStatus CompatibilityAnswer = CompatibilityStatus.Ok;
    public ushort DeviceStep = 2;
    public string Name = "Ridge radio";
    public ulong NameRevision = 3;
    public ushort Region;
    public ulong RegionRevision;
    public readonly List<Fragment> Requests = [];
    public readonly List<FakeLink> Links = [];
    public readonly HashSet<byte> Silent = [];
    public readonly Queue<byte> Refusals = new();
    public readonly Queue<Exception> OpenFailures = new();
    public Func<Fragment, byte[]?>? Override;
    public Action<FakeLink, Fragment>? OnRequest;

    public IBoardLink Open(Action<byte[]> onFrame, Action onLost)
    {
        var link = new FakeLink(this, onFrame, onLost);
        lock (Links) Links.Add(link);
        return link;
    }

    public List<Fragment> Sent
    {
        get { lock (Requests) return [.. Requests]; }
    }

    public byte[] Info(FakeLink link)
    {
        if (link.Claimed) return new ConfigurationInfo(ConfigurationInfo.V1Profile, 0xff).Encode();
        var b = new byte[36]; // four bytes more than this app knows
        "OTB0"u8.CopyTo(b);
        b[4] = b[5] = b[6] = 1;
        b[7] = 0x3f;
        b[8] = 128;
        b[10] = 151;
        b[12] = 16;
        b[13] = 1;
        BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(14), Nonce);
        b[20] = (byte)DeviceStep;
        b[22] = 1;
        return b;
    }

    public IEnumerable<byte[]> Answer(FakeLink link, Fragment request)
    {
        lock (Requests) Requests.Add(request);
        OnRequest?.Invoke(link, request);
        if (Silent.Contains(request.Kind)) return [];
        if (request.Minor == 5 && Refusals.TryDequeue(out var code)) throw new WriteRefusedException(code);
        if (request.Kind == FrameKind.ClaimStart)
        {
            link.Claimed = ClaimAnswer == ClaimOutcome.Accepted;
            return [Reply(FrameKind.ClaimStatus, [.. "OTP0"u8, 0, 0, 1, 1, .. Correlation], 0),
                Reply(FrameKind.ClaimResult, [.. "OTF0"u8, 0, 0, 1, (byte)ClaimAnswer, (byte)(link.Claimed ? 0 : 5), 0, 0, 0, .. ResultCorrelation], 0)];
        }
        if (Override?.Invoke(request) is { } own) return [Reply(FrameKind.ReplyTo(request.Kind), own)];
        var p = request.Payload;
        switch (request.Kind)
        {
            case FrameKind.SnapshotRequest:
                var status = new byte[32];
                "OTN0"u8.CopyTo(status);
                (status[6], status[7], status[8], status[12]) = (2, 3, 2, 7);
                return [Reply(FrameKind.Snapshot, status)];
            case FrameKind.CompatibilityRequest:
                return [Reply(FrameKind.CompatibilityResponse, Check(CompatibilityAnswer))];
            case FrameKind.TimeRequest:
                var t = DisplayTime.Decode(p)!;
                return [Reply(FrameKind.TimeResponse, (t.Kind == 1 ? new DisplayTime(2, 0x5150) : new DisplayTime(4, t.Challenge)).Encode()!)];
            case FrameKind.NameRequest:
                var name = DeviceName.Decode(p)!;
                if (name.Kind == SettingKind.Read)
                    return [Reply(FrameKind.NameResponse, new DeviceName(SettingKind.Current, NameRevision, Name).Encode()!)];
                if (name.Revision != NameRevision)
                    return [Reply(FrameKind.NameResponse, new DeviceName(SettingKind.Rejected, Reason: 2).Encode()!)];
                (Name, NameRevision) = (name.Name, NameRevision + 1);
                return [Reply(FrameKind.NameResponse, new DeviceName(SettingKind.Applied, NameRevision, Name).Encode()!)];
            case FrameKind.ProfileRequest:
                var profile = PublicProfile.Decode(p)!;
                return [Reply(FrameKind.ProfileResponse, (profile.Kind == SettingKind.Read
                    ? new PublicProfile(SettingKind.Current, 4, "Ana", true)
                    : profile with { Kind = SettingKind.Applied, Revision = profile.Revision + 1 }).Encode()!)];
            case FrameKind.RegionRequest:
                var region = RadioRegion.Decode(p)!;
                if (region.Kind == SettingKind.Read)
                    return [Reply(FrameKind.RegionResponse, new RadioRegion(SettingKind.Current, RegionRevision, Region).Encode()!)];
                (Region, RegionRevision) = (region.Selection, RegionRevision + 1);
                return [Reply(FrameKind.RegionResponse, new RadioRegion(SettingKind.Applied, RegionRevision, Region).Encode()!)];
            case FrameKind.ParametersRequest:
                var record = Parameters();
                return [Reply(FrameKind.ParametersResponse, p[5] == 0
                    ? [.. "OTDR"u8, 1, 0, 0, 0, .. record[..120]] : [.. "OTDR"u8, 1, 1, 0, 0, .. record[120..]])];
            default:
                return [];
        }

        byte[] Reply(byte kind, byte[] payload, byte minor = 5) =>
            new Fragment(kind, request.SessionNonce, request.ExchangeId, payload, minor).Encode()!;
    }

    public byte[] Check(CompatibilityStatus status) =>
        [.. "OTCV"u8, 1, 0, 0, 0, (byte)status, (byte)DeviceStep, 0, (byte)(status == CompatibilityStatus.AppUpdateNeeded ? 2 : 1), 0,
            0xff, 0xff, 0, 0, 0, 0, 0, 0];

    public static byte[] Parameters(string version = "1.0.0-test")
    {
        var b = new byte[DeviceParameters.RecordBytes];
        "OTDP"u8.CopyTo(b);
        b[4] = 1;
        void Put32(int at, uint v) => BinaryPrimitives.WriteUInt32LittleEndian(b.AsSpan(at), v);
        b[6] = DeviceParameters.RecordBytes;
        Put32(8, 1);
        Put32(16, 100_000);
        Put32(24, 1 << 0 | 1 << 1 | 1 << 5 | 1 << 11);
        foreach (var at in new[] { 32, 40, 104, 164 }) Put32(at, 1000);
        BinaryPrimitives.WriteUInt16LittleEndian(b.AsSpan(36), 3900);
        b[38] = 80;
        b[44] = 1;
        (b[108], b[109], b[110]) = (3, 7, 1);
        Put32(168, 7);
        b[172] = (byte)version.Length;
        Put32(176, 0x10000);
        Encoding.ASCII.GetBytes(version).CopyTo(b, 180);
        return b;
    }
}

internal sealed class FakeLink(FakeBoard board, Action<byte[]> onFrame, Action onLost) : IBoardLink
{
    public bool Claimed;
    public bool Closed;

    public Task OpenAsync(CancellationToken cancel) =>
        board.OpenFailures.TryDequeue(out var failure) ? Task.FromException(failure) : Task.CompletedTask;

    public Task<byte[]> ReadInfoAsync(CancellationToken cancel) => Task.FromResult(board.Info(this));

    public Task WriteAsync(byte[] frame, CancellationToken cancel)
    {
        cancel.ThrowIfCancellationRequested();
        var answers = board.Answer(this, Fragment.Decode(frame) ?? throw new InvalidOperationException("bad frame")).ToList();
        // As in Windows, answers come on another thread, in order.
        _ = Task.Run(() => answers.ForEach(onFrame), CancellationToken.None);
        return Task.CompletedTask;
    }

    /// <summary>The board restarts or goes out of range.</summary>
    public void Drop() => onLost();
    public void Send(byte[] frame) => onFrame(frame);

    public ValueTask DisposeAsync()
    {
        Closed = true;
        return ValueTask.CompletedTask;
    }
}

internal sealed class MemoryLog : ISessionLog
{
    private readonly List<string> lines = [];
    public void Write(string step, string detail = "")
    {
        lock (lines) lines.Add($"{step} {detail}");
    }
    public string Text
    {
        get { lock (lines) return string.Join('\n', lines); }
    }
}
