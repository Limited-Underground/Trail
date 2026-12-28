using System.Threading.Channels;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Connection;

/// <summary>
/// This computer's side of one board connection, in the Android app's order (BleCompanionRuntime.kt):
/// read Protocol Info, claim, read it again (profile 5), first status, version check, display time. Then one request
/// at a time, each matched by the session's nonce and its own number. If the link is lost it is made again: after 1,
/// 2 and 4 seconds, then every 15 seconds.
/// </summary>
public sealed class BoardSession(OpenLink open, ISessionLog log, SessionTimings? timings = null) : IAsyncDisposable
{
    private readonly SessionTimings times = timings ?? new SessionTimings();
    private readonly SemaphoreSlim oneRequest = new(1, 1);
    private readonly CancellationTokenSource closing = new();
    private LinkConnection? current;
    private Task supervisor = Task.CompletedTask;
    private int started;
    private int closed;

    public ConnectionState State { get; private set; }

    /// <summary>Raised on any thread.</summary>
    public event Action<ConnectionState>? StateChanged;

    public Compatibility? Compatibility => current?.Compatibility;

    /// <summary>What has to be updated, in words; null when both sides can talk.</summary>
    public string? UpdateText => Compatibility is { } c ? UpdateNeeded(c)?.Message : null;

    /// <summary>Tried up to three times. A session connects once; after a failure or a close, make a new one.</summary>
    public async Task ConnectAsync(CancellationToken cancel = default)
    {
        if (Interlocked.Exchange(ref started, 1) != 0) throw new InvalidOperationException("A session connects once.");
        using var stop = CancellationTokenSource.CreateLinkedTokenSource(cancel, closing.Token);
        SetState(ConnectionState.Connecting);
        for (var attempt = 0; ; attempt++)
        {
            try
            {
                var connection = await OpenOnceAsync(stop.Token).ConfigureAwait(false);
                supervisor = SuperviseAsync(connection, closing.Token);
                return;
            }
            catch (BoardException e) when (!e.IsFinal && attempt < times.FirstConnectWaits.Length)
            {
                log.Write("connect_retry", $"try={attempt + 1} problem={e.Problem}");
            }
            catch (Exception e)
            {
                SetState(StateAfter(e));
                throw;
            }
            try
            {
                await Task.Delay(times.FirstConnectWaits[attempt], stop.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException)
            {
                SetState(ConnectionState.Disconnected);
                throw;
            }
        }
    }

    private async Task SuperviseAsync(LinkConnection connection, CancellationToken cancel)
    {
        try
        {
            while (true)
            {
                await connection.Lost.WaitAsync(cancel).ConfigureAwait(false);
                log.Write("link_lost");
                SetState(ConnectionState.Reconnecting);
                await connection.DisposeAsync().ConfigureAwait(false);
                for (var attempt = 0; ; attempt++)
                {
                    await Task.Delay(attempt < times.ReconnectWaits.Length ? times.ReconnectWaits[attempt] : times.ReconnectPeriod,
                        cancel).ConfigureAwait(false);
                    try
                    {
                        log.Write("reconnect_try", $"try={attempt + 1}");
                        connection = await OpenOnceAsync(cancel).ConfigureAwait(false);
                        break;
                    }
                    catch (BoardException e) when (e.IsFinal)
                    {
                        log.Write("reconnect_stopped", $"problem={e.Problem}");
                        SetState(StateAfter(e));
                        return;
                    }
                    catch (Exception e) when (!cancel.IsCancellationRequested)
                    {
                        log.Write("reconnect_failed", $"try={attempt + 1} problem={(e as BoardException)?.Problem.ToString() ?? e.GetType().Name}");
                    }
                }
            }
        }
        catch (OperationCanceledException)
        {
            // Closing.
        }
    }

    private static ConnectionState StateAfter(Exception e) => (e as BoardException)?.Problem switch
    {
        BoardProblem.Refused => ConnectionState.Refused,
        BoardProblem.PairingLost => ConnectionState.PairingLost,
        _ => ConnectionState.Disconnected,
    };

    private void SetState(ConnectionState state)
    {
        if (State == state) return;
        State = state;
        StateChanged?.Invoke(state);
    }

    // ------------------------------------------------------------------ one link

    private async Task<LinkConnection> OpenOnceAsync(CancellationToken cancel)
    {
        var connection = new LinkConnection(open, log);
        try
        {
            await connection.Link.OpenAsync(cancel).ConfigureAwait(false);
            log.Write("link_open");
            await NegotiateAsync(connection, cancel).ConfigureAwait(false);
        }
        catch (Exception e)
        {
            log.Write("connect_failed", $"problem={(e as BoardException)?.Problem.ToString() ?? e.GetType().Name}");
            await connection.DisposeAsync().ConfigureAwait(false);
            throw;
        }
        current = connection;
        log.Write("ready", $"device step={connection.Compatibility!.DeviceStep}");
        SetState(ConnectionState.Connected);
        try
        {
            await SendTimeAsync(cancel).ConfigureAwait(false);
        }
        catch (BoardException e)
        {
            log.Write("time_failed", $"problem={e.Problem}"); // the board's clock is not worth the connection
        }
        catch (OperationCanceledException)
        {
            await connection.DisposeAsync().ConfigureAwait(false);
            throw;
        }
        return connection;
    }

    private async Task NegotiateAsync(LinkConnection connection, CancellationToken cancel)
    {
        connection.Authorization = AuthorizationInfo.Decode(await connection.Link.ReadInfoAsync(cancel).ConfigureAwait(false))
            ?? throw BadAnswer("This device does not answer like a MeshTrail device. Its firmware may need an update.");
        await ClaimAsync(connection, cancel).ConfigureAwait(false);
        connection.Configuration = ConfigurationInfo.Decode(await connection.Link.ReadInfoAsync(cancel).ConfigureAwait(false))
            ?? throw BadAnswer("Your device needs an update: this app does not know its settings.");

        // As in the Android app, the first status request uses number 1 again; later ones count up from 2.
        var status = await ExchangeAsync(connection, FrameKind.SnapshotRequest, StatusSnapshot.EncodeRequest(),
            connection.NextExchange(), times.Negotiation, cancel).ConfigureAwait(false);
        if (StatusSnapshot.Decode(status) is null) throw BadAnswer();
        var check = await ExchangeAsync(connection, FrameKind.CompatibilityRequest, Compatibility.EncodeRequest(),
            connection.NextExchange(), times.Negotiation, cancel).ConfigureAwait(false);
        connection.Compatibility = Compatibility.Decode(check) ?? throw BadAnswer();
        log.Write("version_check", $"{connection.Compatibility.Status}");
    }

    /// <summary>No button on the board: the pairing is the proof. It runs on every connection.</summary>
    private async Task ClaimAsync(LinkConnection connection, CancellationToken cancel)
    {
        const uint exchange = 1;
        var start = new Fragment(FrameKind.ClaimStart, connection.Nonce, exchange, Claim.EncodeStart()).Encode()!;
        log.Write("claim_start");
        try
        {
            await connection.Link.WriteAsync(start, cancel).ConfigureAwait(false);
        }
        catch (WriteRefusedException e)
        {
            throw new BoardException(BoardProblem.Link, "Your device did not take the connection request. Try again.", e);
        }
        Claim.Status? status = null;
        while (true)
        {
            var frame = await ClaimFrameAsync(connection, cancel).ConfigureAwait(false);
            if (frame.SessionNonce != connection.Nonce || frame.ExchangeId != exchange) throw BadAnswer();
            if (frame.Kind == FrameKind.ClaimStatus && status is null)
            {
                status = Claim.DecodeStatus(frame.Payload);
                if (status is not { Purpose: Claim.Authorize }) throw BadAnswer();
                continue;
            }
            if (frame.Kind != FrameKind.ClaimResult || status is null) throw BadAnswer();
            var result = Claim.DecodeResult(frame.Payload);
            if (result is not { Purpose: Claim.Authorize } || !result.Correlation.AsSpan().SequenceEqual(status.Correlation))
                throw BadAnswer();
            log.Write("claim_result", $"{result.Outcome} {result.Reason}");
            if (result.Outcome != ClaimOutcome.Accepted)
                throw new BoardException(BoardProblem.Refused, "Your device did not accept this computer.");
            return;
        }
    }

    private async Task<Fragment> ClaimFrameAsync(LinkConnection connection, CancellationToken cancel)
    {
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        limit.CancelAfter(times.Claim);
        try
        {
            return await connection.ReadClaimFrameAsync(limit.Token).ConfigureAwait(false);
        }
        catch (OperationCanceledException) when (!cancel.IsCancellationRequested)
        {
            throw NoAnswer();
        }
        catch (ChannelClosedException)
        {
            throw LinkConnection.LostException();
        }
    }

    private async Task<byte[]> ExchangeAsync(LinkConnection connection, byte kind, byte[] payload, uint exchange,
        TimeSpan timeout, CancellationToken cancel)
    {
        var frame = new Fragment(kind, connection.Nonce, exchange, payload, connection.Configuration!.Profile).Encode()
            ?? throw new ArgumentException("The request does not fit in a frame.", nameof(payload));
        var reply = connection.Expect(exchange, FrameKind.ReplyTo(kind));
        try
        {
            await WriteAsync(connection, frame, cancel).ConfigureAwait(false);
            return await reply.WaitAsync(timeout, cancel).ConfigureAwait(false);
        }
        catch (TimeoutException)
        {
            log.Write("no_answer", $"kind=0x{kind:x2}");
            throw NoAnswer();
        }
        finally
        {
            connection.Forget(exchange);
            _ = reply.ContinueWith(static t => _ = t.Exception, TaskContinuationOptions.OnlyOnFaulted);
        }
    }

    private async Task WriteAsync(LinkConnection connection, byte[] frame, CancellationToken cancel)
    {
        using var stop = CancellationTokenSource.CreateLinkedTokenSource(cancel, connection.LostToken);
        for (var attempt = 1; ; attempt++)
        {
            try
            {
                await connection.Link.WriteAsync(frame, stop.Token).ConfigureAwait(false);
                return;
            }
            catch (WriteRefusedException e) when (e.Code == WriteRefusedException.Busy)
            {
                if (attempt >= times.BusyTries)
                    throw new BoardException(BoardProblem.Busy, "Your device is busy. Try again in a moment.", e);
            }
            catch (WriteRefusedException e) when (e.Code == WriteRefusedException.NotSupported)
            {
                throw new BoardException(BoardProblem.NotSupported, "Update your device to use this.", e);
            }
            catch (WriteRefusedException e)
            {
                log.Write("write_refused", e.Message);
                throw new BoardException(BoardProblem.BadAnswer, "Your device refused the request.", e);
            }
            catch (OperationCanceledException) when (!cancel.IsCancellationRequested)
            {
                throw LinkConnection.LostException();
            }
            try
            {
                await Task.Delay(times.BusyWait, stop.Token).ConfigureAwait(false);
            }
            catch (OperationCanceledException) when (!cancel.IsCancellationRequested)
            {
                throw LinkConnection.LostException();
            }
        }
    }

    // ------------------------------------------------------------------ requests

    /// <summary>One request and its reply. The board takes one at a time, so calls wait for each other.</summary>
    internal async Task<byte[]> RequestAsync(byte kind, byte[] payload, CancellationToken cancel = default)
    {
        await oneRequest.WaitAsync(cancel).ConfigureAwait(false);
        try
        {
            var connection = Ready();
            if (kind is FrameKind.LocationRequest or FrameKind.GroupRequest or FrameKind.DirectRequest &&
                UpdateNeeded(connection.Compatibility!) is { } update)
                throw update;
            return await ExchangeAsync(connection, kind, payload, connection.NextExchange(), times.Request, cancel).ConfigureAwait(false);
        }
        finally
        {
            oneRequest.Release();
        }
    }

    private LinkConnection Ready() => current is { Lost.IsCompleted: false } connection
        ? connection
        : throw new BoardException(BoardProblem.Link, "Your device is not connected.");

    public async Task<StatusSnapshot> SnapshotAsync(CancellationToken cancel = default) =>
        StatusSnapshot.Decode(await RequestAsync(FrameKind.SnapshotRequest, StatusSnapshot.EncodeRequest(), cancel).ConfigureAwait(false))
        ?? throw BadAnswer();

    /// <summary>Null when the board does not offer them.</summary>
    public async Task<DeviceParameters?> ParametersAsync(CancellationToken cancel = default)
    {
        await oneRequest.WaitAsync(cancel).ConfigureAwait(false);
        try
        {
            var connection = Ready();
            var first = connection.NextExchange();
            var one = DeviceParameters.Page(await ExchangeAsync(connection, FrameKind.ParametersRequest,
                DeviceParameters.EncodeFirstPageRequest(), first, times.Request, cancel).ConfigureAwait(false), 0);
            if (one is null) return null;
            var two = DeviceParameters.Page(await ExchangeAsync(connection, FrameKind.ParametersRequest,
                DeviceParameters.EncodeSecondPageRequest(first), connection.NextExchange(), times.Request, cancel).ConfigureAwait(false), 1);
            return two is null ? null : DeviceParameters.Decode([.. one, .. two]);
        }
        finally
        {
            oneRequest.Release();
        }
    }

    public async Task<DeviceName> NameAsync(CancellationToken cancel = default) =>
        DeviceName.Decode(await RequestAsync(FrameKind.NameRequest, new DeviceName(SettingKind.Read).Encode()!, cancel).ConfigureAwait(false))
            is { Kind: SettingKind.Current } reply ? reply : throw BadAnswer();

    /// <summary>Reads the saved revision and writes with it, so a change made elsewhere is never overwritten unseen.</summary>
    public async Task SetNameAsync(string name, CancellationToken cancel = default)
    {
        var saved = await NameAsync(cancel).ConfigureAwait(false);
        var request = new DeviceName(SettingKind.Write, saved.Revision, name).Encode()
            ?? throw NotSaved("A name is 1 to 32 characters, without a space at either end.");
        var reply = DeviceName.Decode(await RequestAsync(FrameKind.NameRequest, request, cancel).ConfigureAwait(false));
        CheckSaved("name", reply?.Kind);
    }

    public async Task<PublicProfile> PublicProfileAsync(CancellationToken cancel = default) =>
        PublicProfile.Decode(await RequestAsync(FrameKind.ProfileRequest, new PublicProfile(SettingKind.Read).Encode()!, cancel).ConfigureAwait(false))
            is { Kind: SettingKind.Current } reply ? reply : throw BadAnswer();

    public async Task SetPublicProfileAsync(string name, bool visible, CancellationToken cancel = default)
    {
        var saved = await PublicProfileAsync(cancel).ConfigureAwait(false);
        var request = new PublicProfile(SettingKind.Write, saved.Revision, name, visible).Encode()
            ?? throw NotSaved("A name is 1 to 40 characters, without a space at either end.");
        var reply = PublicProfile.Decode(await RequestAsync(FrameKind.ProfileRequest, request, cancel).ConfigureAwait(false));
        CheckSaved("nearby name", reply?.Kind);
    }

    /// <summary>
    /// One name for the person, as in the Android app: first the name others see, then the board's own. A board that has
    /// no saved name for others stays not discoverable; a saved choice is kept.
    /// </summary>
    public async Task SetPersonNameAsync(string name, CancellationToken cancel = default)
    {
        if (new DeviceName(SettingKind.Write, 0, name).Encode() is null)
            throw NotSaved("A name is 1 to 32 characters, without a space at either end.");
        var others = await PublicProfileAsync(cancel).ConfigureAwait(false);
        var visible = others.Revision > 0 && others.Visible;
        if (others.Name != name) await SetPublicProfileAsync(name, visible, cancel).ConfigureAwait(false);
        try
        {
            await SetNameAsync(name, cancel).ConfigureAwait(false);
        }
        catch (BoardException e)
        {
            throw new BoardException(e.Problem, "Only half saved: others see the new name, but your device's screen may not. Save it again.", e);
        }
    }

    public async Task<RadioRegion> RegionAsync(CancellationToken cancel = default) =>
        RadioRegion.Decode(await RequestAsync(FrameKind.RegionRequest, new RadioRegion(SettingKind.Read).Encode()!, cancel).ConfigureAwait(false))
            is { Kind: SettingKind.Current } reply ? reply : throw BadAnswer();

    /// <summary>Saves US915, the only region of V1. The board may transmit from then on.</summary>
    public async Task SetRegionUs915Async(CancellationToken cancel = default)
    {
        var saved = await RegionAsync(cancel).ConfigureAwait(false);
        if (saved.Revision == ulong.MaxValue) throw NotSaved("Your device can't save another region change.");
        var reply = RadioRegion.Decode(await RequestAsync(FrameKind.RegionRequest,
            new RadioRegion(SettingKind.Write, saved.Revision, RadioRegion.Us915).Encode()!, cancel).ConfigureAwait(false));
        CheckSaved("region", reply?.Kind);
    }

    private void CheckSaved(string what, SettingKind? answer)
    {
        log.Write("setting", $"{what} {answer}");
        switch (answer)
        {
            case SettingKind.Applied: return;
            case SettingKind.Rejected: throw NotSaved("Your device didn't save the change. Try again.");
            case SettingKind.Uncertain: throw NotSaved("Your device couldn't confirm the change. Restart it and check.");
            default: throw BadAnswer();
        }
    }

    /// <summary>The time of day for the board's screen, on a 12- or 24-hour clock as Windows is set.</summary>
    private async Task SendTimeAsync(CancellationToken cancel)
    {
        var challenge = DisplayTime.Decode(await RequestAsync(FrameKind.TimeRequest, new DisplayTime(1).Encode()!, cancel).ConfigureAwait(false));
        if (challenge is not { Kind: 2 }) throw BadAnswer();
        var hours24 = System.Globalization.CultureInfo.CurrentCulture.DateTimeFormat.ShortTimePattern.Contains('H');
        var answer = new DisplayTime(3, challenge.Challenge, (uint)DateTime.Now.TimeOfDay.TotalSeconds,
            hours24 ? DisplayTime.Hours24 : DisplayTime.Hours12).Encode()!;
        var result = DisplayTime.Decode(await RequestAsync(FrameKind.TimeRequest, answer, cancel).ConfigureAwait(false));
        if (result is not { Kind: 4 } || result.Code == 0 && result.Challenge != challenge.Challenge) throw BadAnswer();
        log.Write("time", $"code={result.Code}");
    }

    // ------------------------------------------------------------------ words

    internal static BoardException? UpdateNeeded(Compatibility c) =>
        c.AppTooOld ? new BoardException(BoardProblem.AppTooOld, "Update the MeshTrail app") :
        c.DeviceTooOld ? new BoardException(BoardProblem.DeviceTooOld, "Update your device") : null;

    private static BoardException BadAnswer(string text = "Your device sent an answer this app doesn't understand.") =>
        new(BoardProblem.BadAnswer, text);

    private static BoardException NoAnswer() => new(BoardProblem.NoAnswer, "Your device didn't answer.");

    private static BoardException NotSaved(string text) => new(BoardProblem.NotSaved, text);

    /// <summary>Waits until the board has been quiet for a moment, so no answer is cut off, and closes the link.</summary>
    public async ValueTask DisposeAsync()
    {
        if (Interlocked.Exchange(ref closed, 1) != 0) return;
        if (current is { } open)
        {
            using var limit = new CancellationTokenSource(times.QuietLimit);
            while (!open.Lost.IsCompleted && !limit.IsCancellationRequested &&
                   (open.HasPending || open.QuietFor < times.QuietBeforeClose))
                await Task.Delay(TimeSpan.FromMilliseconds(20)).ConfigureAwait(false);
        }
        await closing.CancelAsync().ConfigureAwait(false);
        await supervisor.ConfigureAwait(false);
        if (current is { } last) await last.DisposeAsync().ConfigureAwait(false);
        SetState(ConnectionState.Disconnected);
        log.Write("closed");
    }
}
