using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;
using Xunit;

namespace MeshTrail.Core.Tests;

public class SessionTests
{
    private static readonly TimeSpan Soon = TimeSpan.FromSeconds(10);
    private static readonly TimeSpan Tick = TimeSpan.FromMilliseconds(5);

    private static readonly SessionTimings Quick = new()
    {
        BusyWait = TimeSpan.FromMilliseconds(1),
        Request = TimeSpan.FromMilliseconds(400),
        FirstConnectWaits = [Tick, Tick],
        ReconnectWaits = [Tick, Tick, Tick],
        ReconnectPeriod = Tick,
        QuietBeforeClose = TimeSpan.Zero,
    };

    private readonly FakeBoard board = new();
    private readonly MemoryLog log = new();

    private BoardSession Session(SessionTimings? timings = null) => new(board.Open, log, timings ?? Quick);

    private static async Task Until(Func<bool> done)
    {
        var limit = DateTime.UtcNow + Soon;
        while (!done())
        {
            Assert.True(DateTime.UtcNow < limit, "took too long");
            await Task.Delay(2);
        }
    }

    private static async Task<BoardProblem> Problem(Task task) => (await Assert.ThrowsAsync<BoardException>(() => task)).Problem;

    [Fact]
    public async Task Connecting_follows_the_app_step_by_step()
    {
        await using var session = Session();
        await session.ConnectAsync();
        Assert.Equal(ConnectionState.Connected, session.State);
        Assert.Null(session.UpdateText);
        Assert.Equal(
            [(FrameKind.ClaimStart, 0, 1u), (FrameKind.SnapshotRequest, 5, 1u), (FrameKind.CompatibilityRequest, 5, 2u),
                (FrameKind.TimeRequest, 5, 3u), (FrameKind.TimeRequest, 5, 4u)],
            board.Sent.Select(f => (f.Kind, (int)f.Minor, f.ExchangeId)));
        Assert.All(board.Sent, f => Assert.Equal(FakeBoard.Nonce, f.SessionNonce));
        var time = DisplayTime.Decode(board.Sent[^1].Payload)!;
        Assert.Equal((3, 0x5150ul), (time.Kind, time.Challenge));
    }

    [Fact]
    public async Task The_log_holds_no_secret()
    {
        await using (var session = Session())
        {
            await session.ConnectAsync();
            await session.NameAsync();
            await session.SetNameAsync("Creek camp");
        }
        Assert.Contains("ready", log.Text);
        foreach (var secret in new[] { Convert.ToHexString(FakeBoard.Correlation), "0a0b0c0d", $"{FakeBoard.Nonce}", "Ridge radio", "Creek camp" })
            Assert.DoesNotContain(secret, log.Text, StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public async Task The_log_says_which_bluetooth_step_failed_and_how_but_not_the_text_of_the_error()
    {
        var windows = new System.Runtime.InteropServices.COMException("Creek camp 0a0b0c0d", unchecked((int)0x80070016));
        for (var i = 0; i < 3; i++)
            board.OpenFailures.Enqueue(new BoardException(BoardProblem.Link, "no link", windows) { Step = "services", Cause = BoardException.CauseOf(windows) });
        await using var session = Session();
        Assert.Equal(BoardProblem.Link, await Problem(session.ConnectAsync()));
        Assert.Contains("connect_failed problem=Link step=services cause=COMException 0x80070016", log.Text);
        Assert.DoesNotContain("Creek", log.Text);
    }

    [Fact]
    public async Task Status_name_nearby_name_and_details_are_read()
    {
        await using var session = Session();
        await session.ConnectAsync();
        Assert.Equal(GnssState.Current, (await session.SnapshotAsync()).Gnss);
        Assert.Equal("Ridge radio", (await session.NameAsync()).Name);
        Assert.Equal(("Ana", true), ((await session.PublicProfileAsync()).Name, (await session.PublicProfileAsync()).Visible));
        Assert.Equal((byte?)80, (await session.ParametersAsync())!.BatteryPercent);
        var pages = board.Sent.Where(f => f.Kind == FrameKind.ParametersRequest).ToList();
        Assert.Equal(DeviceParameters.EncodeSecondPageRequest(pages[0].ExchangeId), pages[1].Payload);
        Assert.Equal(Enumerable.Range(2, board.Sent.Count - 2).Select(i => (uint)i), board.Sent.Skip(2).Select(f => f.ExchangeId));
    }

    [Fact]
    public async Task Names_and_region_are_saved_with_the_revision_that_was_read()
    {
        await using var session = Session();
        await session.ConnectAsync();
        await session.SetNameAsync("Creek camp");
        Assert.Equal(("Creek camp", 4ul), (board.Name, board.NameRevision));
        await session.SetPublicProfileAsync("Ana", true);
        Assert.Null((await session.RegionAsync()).Label); // new board: no region, no transmitting
        await session.SetRegionUs915Async();
        Assert.Equal("US915", (await session.RegionAsync()).Label);
        Assert.Equal(BoardProblem.NotSaved, await Problem(session.SetNameAsync(" ")));
        board.Override = f => f.Kind == FrameKind.RegionRequest && f.Payload[5] == 2 ? new RadioRegion(SettingKind.Rejected, Status: 3).Encode() : null;
        Assert.Equal(BoardProblem.NotSaved, await Problem(session.SetRegionUs915Async()));
    }

    [Fact]
    public async Task One_name_is_saved_for_others_and_for_the_device()
    {
        await using var session = Session();
        await session.ConnectAsync();
        board.Others = new PublicProfile(SettingKind.Current, 0, "", true); // nothing saved yet
        await session.SetPersonNameAsync("Nina");
        Assert.Equal(("Nina", "Nina", false), (board.Name, board.Others.Name, board.Others.Visible));
        board.Others = board.Others with { Visible = true };
        await session.SetPersonNameAsync("Nina K");
        Assert.Equal(("Nina K", "Nina K", true), (board.Name, board.Others.Name, board.Others.Visible));
        var before = board.Sent.Count;
        Assert.Equal(BoardProblem.NotSaved, await Problem(session.SetPersonNameAsync(new string('a', 33))));
        Assert.Equal(before, board.Sent.Count); // too long for one of the two: neither is written
        board.Override = f => f.Kind == FrameKind.NameRequest && f.Payload[5] == 2 ? new DeviceName(SettingKind.Rejected, Reason: 2).Encode() : null;
        var half = await Assert.ThrowsAsync<BoardException>(() => session.SetPersonNameAsync("Creek"));
        Assert.StartsWith("Only half saved", half.Message);
    }

    [Fact]
    public async Task A_board_with_another_owner_is_not_asked_twice()
    {
        board.ClaimAnswer = ClaimOutcome.Denied;
        await using var session = Session();
        Assert.Equal(BoardProblem.Refused, await Problem(session.ConnectAsync()));
        Assert.Equal(ConnectionState.Refused, session.State);
        Assert.True(Assert.Single(board.Links).Closed);
    }

    [Fact]
    public async Task A_claim_result_that_belongs_to_another_request_is_refused()
    {
        board.ResultCorrelation = [.. FakeBoard.Correlation.Reverse()];
        await using var session = Session();
        Assert.Equal(BoardProblem.BadAnswer, await Problem(session.ConnectAsync()));
        Assert.NotEqual(ConnectionState.Connected, session.State);
    }

    [Fact]
    public async Task A_lost_pairing_is_not_tried_again()
    {
        board.OpenFailures.Enqueue(new BoardException(BoardProblem.PairingLost, "gone"));
        await using var session = Session();
        Assert.Equal(BoardProblem.PairingLost, await Problem(session.ConnectAsync()));
        Assert.Equal(ConnectionState.PairingLost, session.State);
        Assert.Single(board.Links);
    }

    [Fact]
    public async Task The_first_connect_is_tried_three_times()
    {
        for (var i = 0; i < 2; i++) board.OpenFailures.Enqueue(new BoardException(BoardProblem.Link, "no link"));
        await using (var session = Session())
        {
            await session.ConnectAsync();
            Assert.Equal(3, board.Links.Count);
            Assert.Equal([true, true, false], board.Links.Select(l => l.Closed));
        }
        for (var i = 0; i < 3; i++) board.OpenFailures.Enqueue(new BoardException(BoardProblem.Link, "no link"));
        await using var second = Session();
        Assert.Equal(BoardProblem.Link, await Problem(second.ConnectAsync()));
        Assert.Equal(ConnectionState.Disconnected, second.State);
    }

    [Fact]
    public async Task A_silent_board_is_given_up_and_the_link_stays()
    {
        await using var session = Session();
        await session.ConnectAsync();
        board.Silent.Add(FrameKind.NameRequest);
        Assert.Equal(BoardProblem.NoAnswer, await Problem(session.NameAsync()));
        board.Silent.Clear();
        Assert.Equal("Ridge radio", (await session.NameAsync()).Name);
        Assert.Single(board.Links);
    }

    [Fact]
    public async Task A_busy_board_gets_the_same_frame_again_and_a_missing_command_keeps_the_link()
    {
        await using var session = Session();
        await session.ConnectAsync();
        var before = board.Sent.Count;
        board.Refusals.Enqueue(WriteRefusedException.Busy);
        board.Refusals.Enqueue(WriteRefusedException.Busy);
        await session.NameAsync();
        Assert.Single(board.Sent.Skip(before).Select(f => f.ExchangeId).Distinct());
        Assert.Equal(3, board.Sent.Count - before);
        for (var i = 0; i < 10; i++) board.Refusals.Enqueue(WriteRefusedException.Busy);
        Assert.Equal(BoardProblem.Busy, await Problem(session.NameAsync()));
        board.Refusals.Enqueue(WriteRefusedException.NotSupported);
        Assert.Equal(BoardProblem.NotSupported, await Problem(session.NameAsync()));
        Assert.Equal(ConnectionState.Connected, session.State);
        Assert.Single(board.Links);
    }

    [Theory]
    [InlineData(CompatibilityStatus.AppUpdateNeeded, 2, "Update the MeshTrail app")]
    [InlineData(CompatibilityStatus.DeviceUpdateNeeded, 2, "Update your device")]
    [InlineData(CompatibilityStatus.Ok, 0, "Update your device")]
    public async Task When_one_side_is_too_old_messages_stop_and_status_works(CompatibilityStatus status, int step, string words)
    {
        (board.CompatibilityAnswer, board.DeviceStep) = (status, (ushort)step);
        await using var session = Session();
        await session.ConnectAsync();
        Assert.Equal(words, session.UpdateText);
        var before = board.Sent.Count;
        foreach (var kind in new[] { FrameKind.GroupRequest, FrameKind.DirectRequest, FrameKind.LocationRequest })
            await Assert.ThrowsAsync<BoardException>(() => session.RequestAsync(kind, [1]));
        Assert.Equal(before, board.Sent.Count); // nothing went to the board
        Assert.Equal("Ridge radio", (await session.NameAsync()).Name);
    }

    [Fact]
    public async Task A_board_that_stops_serving_this_app_says_so_in_any_answer()
    {
        await using var session = Session();
        await session.ConnectAsync();
        board.OnRequest = (link, f) =>
        {
            if (f.Kind == FrameKind.ProfileRequest)
                link.Send(new Fragment(FrameKind.CompatibilityResponse, f.SessionNonce, f.ExchangeId, board.Check(CompatibilityStatus.AppUpdateNeeded), 5).Encode()!);
        };
        Assert.Equal(BoardProblem.AppTooOld, await Problem(session.PublicProfileAsync()));
        Assert.Equal("Update the MeshTrail app", session.UpdateText);
    }

    [Fact]
    public async Task Answers_for_someone_else_are_ignored()
    {
        await using var session = Session();
        await session.ConnectAsync();
        board.OnRequest = (link, f) =>
        {
            if (f.Kind != FrameKind.NameRequest) return;
            var wrong = new DeviceName(SettingKind.Current, 9, "Not this one").Encode()!;
            link.Send([1, 2, 3]);
            link.Send(new Fragment(FrameKind.NameResponse, f.SessionNonce + 1, f.ExchangeId, wrong, 5).Encode()!);
            link.Send(new Fragment(FrameKind.NameResponse, f.SessionNonce, f.ExchangeId - 1, wrong, 5).Encode()!);
            link.Send(new Fragment(FrameKind.RegionResponse, f.SessionNonce, f.ExchangeId, wrong, 5).Encode()!);
            link.Send(new Fragment(FrameKind.NameResponse, f.SessionNonce, f.ExchangeId, wrong, 3).Encode()!);
        };
        Assert.Equal("Ridge radio", (await session.NameAsync()).Name);
    }

    [Fact]
    public async Task After_a_restart_of_the_board_the_app_connects_and_claims_again()
    {
        var states = new List<ConnectionState>();
        await using var session = Session();
        session.StateChanged += s => { lock (states) states.Add(s); };
        await session.ConnectAsync();
        board.OpenFailures.Enqueue(new BoardException(BoardProblem.Link, "not back yet"));
        board.OpenFailures.Enqueue(new InvalidOperationException("something Windows threw"));
        board.Links[0].Drop();
        await Until(() => board.Links.Count == 4 && session.State == ConnectionState.Connected);
        Assert.Equal("Ridge radio", (await session.NameAsync()).Name);
        Assert.Equal(2, board.Sent.Count(f => f.Kind == FrameKind.ClaimStart));
        Assert.True(board.Links[0].Closed);
        lock (states)
            Assert.Equal([ConnectionState.Connecting, ConnectionState.Connected, ConnectionState.Reconnecting, ConnectionState.Connected], states);
        board.Links[0].Drop(); // a late word from the old link changes nothing
        await Task.Delay(50);
        Assert.Equal((ConnectionState.Connected, 4), (session.State, board.Links.Count));
    }

    [Fact]
    public async Task A_link_lost_right_after_connecting_is_made_again()
    {
        var dropped = false;
        board.OnRequest = (link, f) =>
        {
            if (f.Kind != FrameKind.TimeRequest || dropped) return;
            dropped = true;
            link.Drop();
        };
        await using var session = Session();
        await session.ConnectAsync();
        await Until(() => board.Links.Count == 2 && session.State == ConnectionState.Connected);
    }

    [Fact]
    public async Task A_request_fails_at_once_when_the_link_is_lost()
    {
        await using var session = Session(Quick with { Request = TimeSpan.FromMinutes(5), ReconnectWaits = [], ReconnectPeriod = TimeSpan.FromMinutes(5) });
        await session.ConnectAsync();
        board.Silent.Add(FrameKind.NameRequest);
        var name = session.NameAsync();
        await Until(() => board.Sent[^1].Kind == FrameKind.NameRequest);
        board.Links[0].Drop();
        Assert.Equal(BoardProblem.Link, await Problem(name.WaitAsync(Soon)));
        await Until(() => session.State == ConnectionState.Reconnecting);
        Assert.Equal(BoardProblem.Link, await Problem(session.NameAsync()));
    }

    [Fact]
    public async Task Losing_the_link_during_the_claim_does_not_wait_for_the_time_limit()
    {
        board.OnRequest = (link, f) => { if (f.Kind == FrameKind.ClaimStart) link.Drop(); };
        board.Silent.Add(FrameKind.ClaimStart);
        await using var session = Session(Quick with { FirstConnectWaits = [], Claim = TimeSpan.FromMinutes(5) });
        Assert.Equal(BoardProblem.Link, await Problem(session.ConnectAsync().WaitAsync(Soon)));
    }

    [Fact]
    public async Task A_reconnect_stops_when_the_board_has_a_new_owner()
    {
        await using var session = Session();
        await session.ConnectAsync();
        board.ClaimAnswer = ClaimOutcome.Denied;
        board.Links[0].Drop();
        await Until(() => session.State == ConnectionState.Refused);
        await Task.Delay(50);
        Assert.Equal(2, board.Links.Count);
    }

    [Fact]
    public async Task Closing_ends_everything_and_waits_for_quiet()
    {
        var session = Session(Quick with { QuietBeforeClose = TimeSpan.FromMilliseconds(200) });
        var start = DateTime.UtcNow; // the quiet counts from the last frame, which comes before the connection is ready
        await session.ConnectAsync();
        await session.DisposeAsync();
        Assert.InRange(DateTime.UtcNow - start, TimeSpan.FromMilliseconds(180), TimeSpan.FromSeconds(4));
        Assert.True(board.Links[0].Closed);
        board.Links[0].Drop();
        await Task.Delay(50);
        Assert.Single(board.Links);
        Assert.Equal(ConnectionState.Disconnected, session.State);
        await session.DisposeAsync();
    }

    [Fact]
    public async Task Requests_made_together_go_one_at_a_time()
    {
        await using var session = Session();
        await session.ConnectAsync();
        var open = 0;
        board.Override = f => { Assert.Equal(1, Interlocked.Increment(ref open)); Interlocked.Decrement(ref open); return null; };
        var names = await Task.WhenAll(Enumerable.Range(0, 40).Select(_ => session.NameAsync()));
        Assert.All(names, n => Assert.Equal("Ridge radio", n.Name));
        Assert.Equal(board.Sent.Skip(2).Select(f => f.ExchangeId).Order(), board.Sent.Skip(2).Select(f => f.ExchangeId));
    }
}
