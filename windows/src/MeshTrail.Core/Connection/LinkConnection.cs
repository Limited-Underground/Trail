using System.Collections.Concurrent;
using System.Diagnostics;
using System.Threading.Channels;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Connection;

/// <summary>
/// The state of one link, from open to lost. Every new link gets a new one, so a late frame or a late "lost" of an
/// old link can never touch the current one.
/// </summary>
internal sealed class LinkConnection : IAsyncDisposable
{
    private readonly ISessionLog log;
    private readonly ConcurrentDictionary<uint, (byte Reply, TaskCompletionSource<byte[]> Done)> pending = new();
    private readonly Channel<Fragment> claimFrames = Channel.CreateUnbounded<Fragment>();
    private readonly CancellationTokenSource lost = new();
    private readonly TaskCompletionSource lostTask = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private uint nextExchange = 1;
    private long lastFrameAt = Stopwatch.GetTimestamp();
    private int disposed;

    public LinkConnection(OpenLink open, ISessionLog log)
    {
        this.log = log;
        LostToken = lost.Token;
        Link = open(OnFrame, OnLost);
    }

    public IBoardLink Link { get; }
    public CancellationToken LostToken { get; }
    public Task Lost => lostTask.Task;
    public AuthorizationInfo? Authorization { get; set; }
    public ConfigurationInfo? Configuration { get; set; }
    public Compatibility? Compatibility { get; set; }
    public bool HasPending => !pending.IsEmpty;
    public TimeSpan QuietFor => Stopwatch.GetElapsedTime(Interlocked.Read(ref lastFrameAt));

    public uint Nonce => Authorization?.SessionNonce ?? 0;

    /// <summary>Numbers 1 to 0xfffffffe, each used once in a session.</summary>
    public uint NextExchange() => nextExchange < uint.MaxValue
        ? nextExchange++
        : throw new BoardException(BoardProblem.Link, "The connection has to be made again.");

    public ValueTask<Fragment> ReadClaimFrameAsync(CancellationToken cancel) => claimFrames.Reader.ReadAsync(cancel);

    public Task<byte[]> Expect(uint exchange, byte replyKind)
    {
        var done = new TaskCompletionSource<byte[]>(TaskCreationOptions.RunContinuationsAsynchronously);
        pending[exchange] = (replyKind, done);
        if (lost.IsCancellationRequested) FailPending();
        return done.Task;
    }

    public void Forget(uint exchange) => pending.TryRemove(exchange, out _);

    private void OnFrame(byte[] data)
    {
        Interlocked.Exchange(ref lastFrameAt, Stopwatch.GetTimestamp());
        if (Fragment.Decode(data) is not { } frame)
        {
            log.Write("frame_malformed", $"bytes={data.Length}");
            return;
        }
        if (frame.Minor == 0 && Configuration is null)
        {
            claimFrames.Writer.TryWrite(frame);
            return;
        }
        if (frame.SessionNonce != Nonce || frame.Minor != Configuration?.Profile ||
            !pending.TryGetValue(frame.ExchangeId, out var waiting))
        {
            log.Write("frame_unmatched", $"kind=0x{frame.Kind:x2}");
            return;
        }
        if (frame.Kind == waiting.Reply)
        {
            if (pending.TryRemove(frame.ExchangeId, out _)) waiting.Done.TrySetResult(frame.Payload);
        }
        else if (frame.Kind == FrameKind.CompatibilityResponse &&
                 Compatibility.Decode(frame.Payload) is { Status: CompatibilityStatus.AppUpdateNeeded } answer)
        {
            // A board that no longer serves this app answers any command with the version check's reply.
            Compatibility = answer;
            if (pending.TryRemove(frame.ExchangeId, out _)) waiting.Done.TrySetException(BoardSession.UpdateNeeded(answer)!);
        }
        else
        {
            log.Write("frame_unmatched", $"kind=0x{frame.Kind:x2}");
        }
    }

    private void OnLost()
    {
        if (!lostTask.TrySetResult()) return;
        lost.Cancel();
        claimFrames.Writer.TryComplete(LostException());
        FailPending();
    }

    private void FailPending()
    {
        foreach (var exchange in pending.Keys)
            if (pending.TryRemove(exchange, out var waiting))
                waiting.Done.TrySetException(LostException());
    }

    public static BoardException LostException() => new(BoardProblem.Link, "The connection to your device was lost.");

    public async ValueTask DisposeAsync()
    {
        if (Interlocked.Exchange(ref disposed, 1) != 0) return;
        OnLost();
        await Link.DisposeAsync().ConfigureAwait(false);
    }
}
