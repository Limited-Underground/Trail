using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Chats;

/// <summary>
/// Groups as the Android app and the PC test tool run them (BleGroupRosterSession.kt, V1GroupChat.kt, tools/pc_member/groups.py).
/// The board keeps a text and sends it again to every member it hears, so this app gives it each text once and never
/// again: a second one would show twice. Only a text the device surely did not take goes again by itself; when it may be out,
/// the person decides. The next text waits here while nobody has the one before. An urgent one never waits.
/// Everything runs on the thread that calls it, and continues there after each answer of the device.
/// </summary>
/// <param name="save">Saves the book. Called before the device is told that a text arrived here, and before it gets one.</param>
public sealed class GroupClient(ChatBook book, Action save, ISessionLog log, TimeProvider? time = null, ChatTimings? timings = null)
{
    private const int SeenTexts = 1024;
    private static readonly TimeSpan AskYoung = TimeSpan.FromSeconds(2);
    /// <summary>After this a text nobody has is called failed; the device still tries.</summary>
    private static readonly TimeSpan Watch = TimeSpan.FromSeconds(90);
    private static readonly TimeSpan AskWaiting = TimeSpan.FromSeconds(10);
    private static readonly TimeSpan NoAnswer = TimeSpan.FromSeconds(60);
    private static readonly TimeSpan TryAgain = TimeSpan.FromSeconds(5);
    /// <summary>The longest wait before a text the device did not take is offered again. A full device frees a place within 24 hours.</summary>
    private static readonly TimeSpan TryLongest = TimeSpan.FromMinutes(5);
    /// <summary>With the device connected.</summary>
    internal static readonly TimeSpan GiveUpAfter = TimeSpan.FromHours(25);
    private static readonly TimeSpan UnavailableRetry = TimeSpan.FromSeconds(30);

    public const string Full = "Your device holds 4 groups already. Leave or end one, then clear it to make room.";
    public const string NotFinished = "The join didn't finish. Ask for a new invitation and try again.";
    public const string ListedLater = "Joined. The group shows here once the administrator's device has sent the member list.";

    private readonly TimeProvider clock = time ?? TimeProvider.System;
    private readonly long started = (time ?? TimeProvider.System).GetTimestamp();
    private readonly ChatTimings times = timings ?? new();
    private readonly SemaphoreSlim oneAtATime = new(1, 1);
    private TimeSpan? listedAt;
    private TimeSpan nextList;
    private TimeSpan nextRead;
    private TimeSpan? waitingAsked;
    private uint? boot;
    private uint cursor;

    /// <summary>The device said which groups it has on this connection.</summary>
    public bool Listed => listedAt is not null;
    /// <summary>False when the device has no groups to offer now. Asked again after a while.</summary>
    public bool Available { get; private set; } = true;

    private TimeSpan Now => clock.GetElapsedTime(started);
    private DateTimeOffset Wall => clock.GetUtcNow();

    /// <summary>For a book that was just read from the disk.</summary>
    public void Resume()
    {
        foreach (var t in book.Groups.SelectMany(g => g.Texts).Where(t => t is { Mine: true, Final: false, Here: false }))
        {
            if (t.Number == 0) Over(t, GroupFailure.NotConfirmed); // the app stopped before the device answered
            else t.Late = true;
        }
    }

    /// <summary>The connection was made again: the device is asked anew.</summary>
    public void LinkChanged()
    {
        (listedAt, nextList, nextRead, boot, cursor) = (null, TimeSpan.Zero, TimeSpan.Zero, null, 0);
        Available = true;
    }

    // ------------------------------------------------------------------ what the person writes

    /// <summary>Why a text can't go as it is; null when it can.</summary>
    public static string? Refusal(string text) =>
        text.Trim().Length == 0 ? "Enter a message before sending." :
        Wire.Bytes(text) is not { } said ? "This message has a character that can't be sent." :
        said.Length > GroupCommand.TextBytes ? "Shorten your message before sending." : null;

    /// <summary>An urgent text is never too many. While nobody has the one before, another adds nothing, but one that is still here is tried at once.</summary>
    public void Write(Group group, string text)
    {
        if (group.Left != GroupLeft.No) throw Fail("Not sent: you are no longer in this group.");
        if (group.Leaving) throw Fail("Not sent: you are leaving this group.");
        if (Refusal(text) is { } why) throw Fail(why);
        var urgent = Urgent.Is(text);
        if (group.Full && Calls.Rank(text) == 2) throw Fail(ChatClient.QueueFull);
        if (!urgent && group.Full && group.Texts.Exists(t => t is { Waits: true, Here: true } && t.Text == text)) return;
        // An "I'm OK" that never left is taken back, or it would arrive after this call as if it were about it.
        if (urgent) group.Texts.RemoveAll(t => t is { Waits: true, Here: true } && Calls.IsOk(t.Text));
        // One that left was about the call before it, so this is a new one.
        if (urgent && group.Texts.FindLast(t => t is { Urgent: true, Waits: true }) is { } same &&
            !group.Texts.Skip(group.Texts.IndexOf(same)).Any(t => t.Mine && Calls.IsOk(t.Text)))
        {
            (same.Step, same.NextAt) = (0, Now); // the waits start from the shortest again; the time it waited stays
            return;
        }
        group.Texts.Add(new GroupText { Id = book.TakeId(), Mine = true, Text = text, At = Wall, Here = true });
        Trim(group);
    }

    /// <summary>Changes a text that still waits behind another. False when it went out meanwhile.</summary>
    public static bool Edit(Group group, uint id, string text)
    {
        if (Refusal(text) is { } why) throw Fail(why);
        if (group.Texts.Find(t => t.Id == id) is not { Here: true } mine || !group.IsQueued(mine)) return false;
        mine.Text = text;
        return true;
    }

    /// <summary>Only one the device never took: it can't be told to stop sending.</summary>
    public static bool MayDelete(Group group, GroupText t, bool deviceOff) => t.Here && group.ShownAs(t, deviceOff) is Shown.Queued or Shown.WillRetry;

    public static bool Delete(Group group, uint id, bool deviceOff) =>
        group.Texts.Find(t => t.Mine && t.Id == id) is { } mine && MayDelete(group, mine, deviceOff) && group.Texts.Remove(mine);

    /// <summary>A text that may be out, or that the device never took, goes as a new one: before those that wait here.</summary>
    public bool SendAgain(Group group, uint id)
    {
        if (group.Texts.Find(t => t.Id == id) is not { } old || !group.MayGoAgain(old)) return false;
        group.Texts.Remove(old);
        var next = group.Texts.FindIndex(t => t is { Waits: true, Here: true });
        group.Texts.Insert(next < 0 ? group.Texts.Count : next, new GroupText { Id = book.TakeId(), Mine = true, Text = old.Text, At = Wall, Here = true });
        return true;
    }

    public static bool Remove(Group group, uint id) => group.Texts.RemoveAll(t => t.Choice && t.Id == id) > 0;

    private static void Trim(Group group)
    {
        while (group.Texts.Count > ChatBook.TextsPerChat && group.Texts.Find(t => !t.Waits) is { } oldest) group.Texts.Remove(oldest);
    }

    /// <summary>Deletes the messages of a group the device no longer has.</summary>
    public bool DeleteChat(Group group) => group is { Scope: null, Left: not GroupLeft.No } && book.Groups.Remove(group);

    // ------------------------------------------------------------------ one round

    /// <summary>What the device is asked about every second: its groups when due, texts to send, how far they got, and new ones.</summary>
    public async Task RoundAsync(BoardSession board, CancellationToken cancel = default)
    {
        if (board.Compatibility?.Has(Compatibility.Feature.GroupMessages) != true)
        {
            Available = false;
            return;
        }
        await oneAtATime.WaitAsync(cancel);
        try
        {
            if (Now >= nextList) await ListAsync(board, cancel);
            if (!Available) return;
            foreach (var group in book.Groups.Where(g => g.Ready).OrderBy(g => Calls.Rank(g.Next(Now)?.Text ?? "")).ToList()) await SendAsync(board, group, cancel);
            await AskDeliveriesAsync(board, cancel);
            if (Now >= nextRead) await ReceiveAsync(board, cancel);
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    private static async Task<GroupReply> AskAsync(BoardSession board, byte[]? command, CancellationToken cancel)
    {
        if (command is null) throw new ArgumentException("The group command does not fit.", nameof(command));
        var reply = GroupReply.Decode(await board.RequestAsync(FrameKind.GroupRequest, command, cancel));
        return reply is not null && (byte)reply.Op == command[5] ? reply : throw NotUnderstood();
    }

    // ------------------------------------------------------------------ the device's list

    private async Task ListNowAsync(BoardSession board, CancellationToken cancel)
    {
        await oneAtATime.WaitAsync(cancel);
        try { await ListAsync(board, cancel); }
        finally { oneAtATime.Release(); }
    }

    private async Task ListAsync(BoardSession board, CancellationToken cancel)
    {
        nextList = Now + TryAgain; // when this fails
        Available = (await AskAsync(board, GroupCommand.Discover(), cancel)).Status == GroupStatus.Ok;
        if (!Available)
        {
            nextList = Now + UnavailableRetry;
            return;
        }
        var held = new Dictionary<ulong, (GroupScope Scope, RosterState State, GroupRoster? Changed)>();
        for (var slot = 0; slot < GroupCommand.Groups; slot++)
        {
            var reply = await AskAsync(board, GroupCommand.ReadRoster(slot), cancel);
            if (reply.Status == GroupStatus.Missing) continue;
            if (reply is not GroupRosterPart { Offset: 0 } first || first.Slot != slot) throw NotUnderstood(); // nothing is known of the others
            // The digest in the scope names one version of the list: the rest is read only when it is another one.
            var known = book.Groups.Find(g => g.Scope == first.Scope);
            if (!held.TryAdd(first.Scope.Id, (first.Scope, first.State, known is null ? await ReadRosterAsync(board, first, cancel) : null))) throw NotUnderstood();
        }
        foreach (var (id, (scope, state, roster)) in held)
        {
            var group = book.Groups.Find(g => g.Id == id);
            if (group is null) book.Groups.Add(group = new Group { Id = id, Since = Wall });
            group.Scope = scope;
            if (roster is not null)
            {
                (group.Name, group.Rule) = (roster.Name, roster.Rule);
                group.Members = [.. roster.Members.Select(m => new GroupMember(m.Alias, m.Administrator, m.Key[..(2 * GroupCommand.TagBytes)],
                    DeviceId.Of(Convert.FromHexString(m.Key)) ?? ""))];
            }
            Leave(group, state switch { RosterState.Active => GroupLeft.No, RosterState.Ended => GroupLeft.Ended, _ => GroupLeft.Gone });
        }
        foreach (var group in book.Groups.Where(g => !held.ContainsKey(g.Id)).ToList())
        {
            group.Scope = null;
            Leave(group, group.Left == GroupLeft.Ended ? GroupLeft.Ended : GroupLeft.Gone);
            if (group.Texts.Count == 0) book.Groups.Remove(group);
        }
        if (listedAt is null) log.Write("groups", $"count={held.Count}");
        (listedAt, nextList) = (Now, Now + times.List);
        foreach (var group in book.Groups.Where(g => g is { Scope: not null, Left: GroupLeft.No }).ToList())
        {
            if (await AskAsync(board, GroupCommand.Pairs(group.Id), cancel) is GroupPairs p && p.Group == group.Id) group.Pairs = p.States;
            if (board.Compatibility?.Has(Compatibility.Feature.GroupAdmin) == true &&
                await AskAsync(board, GroupCommand.Admin(group.Id), cancel) is GroupAdmin a && a.Group == group.Id) group.Administers = a.Administers;
        }
    }

    private static async Task<GroupRoster> ReadRosterAsync(BoardSession board, GroupRosterPart first, CancellationToken cancel)
    {
        var data = new List<byte>(first.Data);
        while (data.Count < first.Total)
        {
            if (await AskAsync(board, GroupCommand.ReadRoster(first.Slot, data.Count, first.Scope, first.State), cancel) is not GroupRosterPart more ||
                more.Scope != first.Scope || more.State != first.State || more.Offset != data.Count || more.Total != first.Total) throw NotUnderstood(); // it changed meanwhile
            data.AddRange(more.Data);
        }
        return GroupRoster.Decode(data.ToArray(), first.Scope) ?? throw NotUnderstood();
    }

    private static void Leave(Group group, GroupLeft now)
    {
        group.Left = now;
        if (now == GroupLeft.No) return;
        group.Leaving = false;
        foreach (var t in group.Texts.Where(t => t is { Mine: true, Final: false }))
        {
            if (t.Here) Over(t, GroupFailure.LeftGroup);
            else GaveUp(t);
        }
    }

    // ------------------------------------------------------------------ texts

    private static void Over(GroupText t, GroupFailure why) => (t.Here, t.Final, t.Late, t.Failure) = (false, true, false, why);

    /// <summary>The device sends it to nobody any more: who has it, has it.</summary>
    private static void GaveUp(GroupText t) => (t.Failed, t.Final, t.Late) = (t.Total - t.Reached, true, false);

    private async Task SendAsync(BoardSession board, Group group, CancellationToken cancel)
    {
        if (group.Next(Now) is not { } t || board.State != ConnectionState.Connected) return;
        t.Here = false; // from here on the device may have it
        GroupReply reply;
        try
        {
            save(); // a text that may be out must not look unsent after a restart
            reply = await AskAsync(board, GroupCommand.Send(group.Id, t.Text), cancel);
        }
        catch (BoardException e) when (e.Problem is BoardProblem.Busy or BoardProblem.NotSupported or BoardProblem.Chat)
        {
            Hold(t); // it never left this computer
            throw;
        }
        catch (Exception e) when (e is BoardException or OperationCanceledException)
        {
            // It may be out, and a second one would show twice: the person decides.
            Over(t, GroupFailure.NotConfirmed);
            throw;
        }
        log.Write("group_text_sent", $"{reply.Status}");
        if (reply is GroupDelivery d && d.Group == group.Id)
        {
            (t.Number, t.Total, t.NoPair, t.WentAt, t.TakenAt, t.AskedAt, t.Late) = (d.Number, d.Total, d.NoPair, Wall, Now, null, false);
            if (d.Total == 0) Over(t, d.NoPair == 0 ? GroupFailure.NobodyElse : GroupFailure.NobodyConnected);
        }
        else if (reply.Status == GroupStatus.Refused) Over(t, GroupFailure.Refused);
        else if (reply.Status == GroupStatus.Stale) Declined(t);
        else if (reply.Status is GroupStatus.Unavailable or GroupStatus.Missing) Hold(t);
        else Over(t, GroupFailure.NotConfirmed); // the device may have stored it, and sends it after a restart
    }

    /// <summary>Surely not taken, for example while urgent texts hold every place. It is offered again, each time later.</summary>
    private void Declined(GroupText t)
    {
        t.Declined++;
        // Asked for again and again, it is tried more often but not given up sooner or later: only the time counts.
        if (t.DeclinedAt is { } last) t.Waited += Now - last < t.Wait ? Now - last : t.Wait;
        if (t.Waited >= GiveUpAfter)
        {
            Over(t, GroupFailure.NotTaken);
            return;
        }
        var wait = TryAgain * Math.Pow(2, Math.Min(t.Step++, 10));
        t.Wait = wait < TryLongest ? wait : TryLongest;
        (t.Here, t.DeclinedAt, t.NextAt) = (true, Now, Now + t.Wait);
    }

    /// <summary>It never reached the device's texts: it is asked again in a moment.</summary>
    private void Hold(GroupText t)
    {
        t.HeldSince ??= Now;
        (t.Here, t.NextAt, t.Late) = (true, Now + TryAgain, Now - t.HeldSince >= NoAnswer);
    }

    /// <summary>Young texts are asked about often. The ones that wait for a member take turns.</summary>
    private async Task AskDeliveriesAsync(BoardSession board, CancellationToken cancel)
    {
        var open = book.Groups.Where(g => g.Scope is not null).SelectMany(g => g.Texts.Where(t => t is { Mine: true, Final: false, Number: not 0 }).Select(t => (Group: g, Text: t))).ToList();
        foreach (var (group, t) in open.Where(x => x.Text.TakenAt is { } at && Now - at < Watch && !(Now - x.Text.AskedAt < AskYoung)))
            await AskDeliveryAsync(board, group, t, cancel);
        var waiting = open.Where(x => !x.Text.Final && !(Now - x.Text.TakenAt < Watch)).ToList();
        foreach (var (_, t) in waiting) t.Late = t.Reached == 0;
        if (waiting.Count == 0 || Now - waitingAsked < AskWaiting) return;
        waitingAsked = Now;
        var next = waiting.MinBy(x => x.Text.AskedAt ?? TimeSpan.MinValue);
        await AskDeliveryAsync(board, next.Group, next.Text, cancel);
    }

    private async Task AskDeliveryAsync(BoardSession board, Group group, GroupText t, CancellationToken cancel)
    {
        t.AskedAt = Now;
        var reply = await AskAsync(board, GroupCommand.Delivery(group.Id, t.Number), cancel);
        if (reply.Status == GroupStatus.Missing) GaveUp(t); // newer texts took its place, or it waited a day
        if (reply is not GroupDelivery d || d.Group != group.Id || d.Number != t.Number) return;
        if (d.Delivered != t.Reached || d.Failed != t.Failed) log.Write("group_text_reached", $"{d.Delivered} of {d.Total}");
        (t.Total, t.Reached, t.Failed) = (d.Total, d.Delivered, d.Failed);
        if (t.Reached > 0) t.Late = false;
        if (t.Reached + t.Failed >= t.Total) (t.Final, t.Late) = (true, false);
        if (t.Final && t.Reached == t.Total) t.ReachedAt ??= Wall;
    }

    private async Task ReceiveAsync(BoardSession board, CancellationToken cancel)
    {
        while (true)
        {
            // Asking past a text lets the device drop it, so it is saved here first.
            var reply = await AskAsync(board, GroupCommand.Received(cursor), cancel);
            if (reply.Status == GroupStatus.Unavailable) nextRead = Now + UnavailableRetry;
            if (reply is not GroupReceived r) return;
            if (boot is { } before && before != r.Boot)
            {
                (boot, cursor) = (r.Boot, 0); // it counts anew
                continue;
            }
            boot = r.Boot;
            if (r.Serial <= cursor) return;
            Take(r);
            save();
            cursor = r.Serial;
        }
    }

    private void Take(GroupReceived r)
    {
        // A sender's number never comes again in a group, so the same one is the text already shown.
        var key = $"{r.Group:X}.{r.Sender}.{r.Number}";
        if (book.GroupSeen.Contains(key)) return;
        book.GroupSeen.Add(key);
        if (book.GroupSeen.Count > SeenTexts) book.GroupSeen.RemoveAt(0);
        var group = book.Groups.Find(g => g.Id == r.Group);
        if (group is null)
        {
            book.Groups.Add(group = new Group { Id = r.Group, Since = Wall, Left = GroupLeft.Gone });
            nextList = TimeSpan.Zero; // left long ago, or joined just now
        }
        group.Texts.Add(new GroupText
        {
            Id = book.TakeId(), Text = r.Text, At = Wall, Sender = r.Sender, Number = r.Number, MissingBefore = r.MissingBefore, Conflict = r.Conflict,
            From = group.Members.Find(m => m.Tag == r.Sender)?.Name ?? "",
        });
        group.Unread++;
        Trim(group);
        log.Write("group_text_received", r.MissingBefore == 0 ? "" : $"missing={r.MissingBefore}");
    }

    // ------------------------------------------------------------------ creating and inviting

    private int Held => book.Groups.Count(g => g.Scope is not null);

    /// <summary>Gives the key of the new group.</summary>
    public async Task<string> CreateAsync(BoardSession board, string name, LocationRule rule, CancellationToken cancel = default)
    {
        await oneAtATime.WaitAsync(cancel);
        try
        {
            await ListAsync(board, cancel);
            if (Held >= GroupCommand.Groups) throw Fail(Full);
            var reply = await AskAsync(board, GroupCommand.Create(rule, name), cancel);
            if (reply is not GroupChanged made)
                throw Fail(Storage(reply.Status) ?? "Your device couldn't create the group. Try again.");
            log.Write("group_created");
            await ListAsync(board, cancel);
            var group = book.Groups.Find(g => g.Id == made.Scope.Id && g.Ready) ?? throw Fail("Your device doesn't list the new group yet. Look again in a moment.");
            group.Administers = true;
            return group.Key;
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    /// <summary>An invite code for one person. It is shown, never saved or logged.</summary>
    public async Task<string> InviteAsync(BoardSession board, Group group, CancellationToken cancel = default)
    {
        await oneAtATime.WaitAsync(cancel);
        try
        {
            if (group.Scope is not { } scope) throw Changed();
            var reply = await AskAsync(board, GroupCommand.Invite(scope, group.Title), cancel);
            if (reply is not GroupInvited made)
                throw reply.Status switch
                {
                    GroupStatus.Refused => Fail("Your device can't invite to this group now. Only the administrator's device invites, and a group holds six people."),
                    GroupStatus.Stale => Changed(),
                    _ => Fail("Couldn't create the invitation. Try again in a moment."),
                };
            var data = new List<byte>();
            while (data.Count < made.Total)
            {
                if (await AskAsync(board, GroupCommand.ReadInvite(made.Id, data.Count), cancel) is not GroupInvitePage page || !page.Id.SequenceEqual(made.Id) ||
                    page.Offset != data.Count || page.Total != made.Total) throw Fail("Couldn't create the invitation. Try again in a moment.");
                data.AddRange(page.Data);
            }
            byte[] bytes = [.. data];
            if (GroupInvite.Decode(bytes) is not { } invite || invite.Group != group.Id || invite.Admin != scope.Admin || !invite.Id.SequenceEqual(made.Id)) throw NotUnderstood();
            log.Write("group_invite");
            return GroupInvite.Text(bytes);
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    /// <summary>How far someone's joining got on the administrator's device; None when nobody joins.</summary>
    public async Task<JoinStep> InvitedAsync(BoardSession board, Group group, CancellationToken cancel = default)
    {
        var step = await AskAsync(board, GroupCommand.JoinProgress(), cancel) is GroupJoining { Side: JoinSide.Admin } j && j.Group == group.Id ? j.Step : JoinStep.None;
        if (step == JoinStep.Joined) await ListNowAsync(board, cancel);
        return step;
    }

    // ------------------------------------------------------------------ joining

    public static bool Ends(JoinStep step) =>
        step is JoinStep.Joined or JoinStep.Cancelled or JoinStep.Failed or JoinStep.UpdateThisDevice or JoinStep.UpdateOtherDevice;

    /// <summary>The Android app's words for the one who joins (joinProgressText).</summary>
    public static string Joining(JoinStep step) => step switch
    {
        JoinStep.ReviewIds or JoinStep.ReviewCode => "The devices are checking each other. Nothing to press. Keep the two devices near each other.",
        JoinStep.WaitingPeer => "Checked on this device. Waiting for the other device.",
        JoinStep.Saving => "Saving the group on your device.",
        JoinStep.Joined => "Joined. Your device is now in the group.",
        JoinStep.Cancelled => "The join didn't happen. You were not added to the group. One of the devices stopped it: the administrator's device may have " +
            "no room for another member, or the join was cancelled. Ask the administrator for a new invitation.",
        JoinStep.Failed => NotFinished,
        JoinStep.UpdateThisDevice => "Update your device to join this group.",
        JoinStep.UpdateOtherDevice => "The other person's device needs an update.",
        _ => "Looking for the group administrator's device. Keep the two devices near each other.",
    };

    /// <summary>
    /// Hands the invite to the device and follows the join until the device lists the group. The two devices check each
    /// other; nobody presses anything. Gives the key of the group.
    /// </summary>
    public async Task<string> JoinAsync(BoardSession board, byte[] invite, Action<string> say, CancellationToken cancel = default)
    {
        var to = GroupInvite.Decode(invite) ?? throw Fail("That isn't a MeshTrail invite code.");
        // Sharing the location is part of such a group, and this app can't share it yet.
        if (to.Rule == LocationRule.Required) throw Fail("This group requires location sharing, which this app doesn't have yet.");
        if (board.Compatibility?.Has(Compatibility.Feature.GroupInvite) != true) throw Fail(Joining(JoinStep.UpdateThisDevice));
        await oneAtATime.WaitAsync(cancel);
        try
        {
            await ListAsync(board, cancel);
            if (book.Groups.Exists(g => g.Id == to.Group && g is { Scope: not null, Left: GroupLeft.No })) throw Fail("Your device is in this group already.");
            if (Held >= GroupCommand.Groups) throw Fail(Full);
            GroupJoinTaken? taken = null;
            for (var offset = 0; offset < invite.Length; offset += GroupCommand.PageBytes)
            {
                var reply = await AskAsync(board, GroupCommand.Join(invite, offset), cancel);
                taken = reply as GroupJoinTaken;
                if (taken is null) throw Fail(NotTaken(reply.Status));
                if (taken.Offset != offset || taken.Total != invite.Length) throw NotUnderstood();
            }
            if (taken?.Scope is not { } scope || scope.Id != to.Group || scope.Admin != to.Admin || !taken.Id!.SequenceEqual(to.Id)) throw NotUnderstood();
        }
        finally
        {
            oneAtATime.Release();
        }
        log.Write("group_join");
        say(Joining(JoinStep.Waiting));
        var step = await FollowAsync(board, to.Group, say, cancel);
        log.Write("group_join_ended", $"{step}");
        if (Ends(step) && step != JoinStep.Joined) throw Fail(Joining(step));
        // Also without a last word: the device may still have finished it.
        for (var since = Now; ;)
        {
            if (await Patient(() => ListNowAsync(board, cancel)) && book.Groups.Find(g => g.Id == to.Group && g.Ready) is { } group) return group.Key;
            if (step != JoinStep.Joined) throw Fail(NotFinished);
            if (Now - since >= times.Listed) throw Fail(ListedLater);
            await Task.Delay(times.ListUnready, cancel);
        }
    }

    private async Task<JoinStep> FollowAsync(BoardSession board, ulong group, Action<string> say, CancellationToken cancel)
    {
        var last = JoinStep.Waiting;
        for (var since = Now; Now - since < times.Join;)
        {
            var step = last;
            if (await Patient(async () => step = await AskAsync(board, GroupCommand.JoinProgress(), cancel) is GroupJoining { Side: not JoinSide.Admin } j && (j.Group == 0 || j.Group == group) ? j.Step : last))
            {
                if (step == JoinStep.None) return last == JoinStep.Saving ? JoinStep.Joined : JoinStep.None;
                if (step != last) say(Joining(step));
                if (Ends(step)) return step;
                last = step;
            }
            await Task.Delay(times.Poll, cancel);
        }
        return last;
    }

    /// <summary>A lost connection comes back by itself and does not end the join. False: ask again.</summary>
    private static async Task<bool> Patient(Func<Task> ask)
    {
        try
        {
            await ask();
            return true;
        }
        catch (BoardException e) when (e.Problem is BoardProblem.Link or BoardProblem.NoAnswer or BoardProblem.Busy)
        {
            return false;
        }
    }

    private static string NotTaken(GroupStatus status) => Storage(status) ?? status switch
    {
        GroupStatus.Stale => "This invitation was already used, has expired, or is for a group this device already has. Ask for a new one.",
        GroupStatus.Refused => "Your device refused this invitation. It may be damaged or your own, or this device already has four groups.",
        _ => "Your device couldn't start the join. Try again, or ask for a new invitation.",
    };

    private static string? Storage(GroupStatus status) => status switch
    {
        GroupStatus.RecordsFull => "This device has kept records of too many groups. A device reset clears them.",
        GroupStatus.Unavailable => "Your device couldn't check its group storage. Restart the device and try again.",
        _ => null,
    };

    // ------------------------------------------------------------------ leaving, ending, clearing

    /// <summary>The device tells the administrator's device, which takes it off the group.</summary>
    public Task LeaveAsync(BoardSession board, Group group, CancellationToken cancel = default) => ChangeAsync(board, group, GroupCommand.Leave, "group_leave",
        status => status == GroupStatus.Unavailable
            ? "Your device can't send a leave for this group now. It needs a connection with the administrator's device, and a leave already sent waits until it arrives."
            : "Couldn't leave the group. Try again.", () => group.Leaving = true, cancel);

    /// <summary>Stops at once, without the administrator's device.</summary>
    public Task StopHereAsync(BoardSession board, Group group, CancellationToken cancel = default) =>
        ChangeAsync(board, group, GroupCommand.StopTrust, "group_stopped", _ => "Couldn't leave the group. Try again.", () => { }, cancel);

    public Task EndAsync(BoardSession board, Group group, CancellationToken cancel = default) =>
        ChangeAsync(board, group, GroupCommand.End, "group_ended", _ => "Couldn't end the group. Try again.", () => { }, cancel);

    /// <summary>Frees the group's place on the device. Its messages stay here.</summary>
    public Task ClearAsync(BoardSession board, Group group, CancellationToken cancel = default) =>
        ChangeAsync(board, group, GroupCommand.Forget, "group_cleared", _ => "Your device can't clear this group. Try again.", () => { }, cancel);

    private async Task ChangeAsync(BoardSession board, Group group, Func<GroupScope, byte[]?> command, string step, Func<GroupStatus, string> refused, Action done, CancellationToken cancel)
    {
        await oneAtATime.WaitAsync(cancel);
        try
        {
            if (group.Scope is not { } scope) throw Changed();
            var reply = await AskAsync(board, command(scope), cancel);
            if (reply.Status == GroupStatus.Stale)
            {
                await ListAsync(board, cancel);
                throw Changed();
            }
            if (reply is not GroupChanged) throw Fail(refused(reply.Status));
            log.Write(step);
            done();
            await ListAsync(board, cancel);
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    private static BoardException Changed() => Fail("The group changed. Look again and repeat it.");
    private static BoardException Fail(string text) => new(BoardProblem.Chat, text);
    private static BoardException NotUnderstood() => new(BoardProblem.BadAnswer, "Your device sent an answer this app doesn't understand.");
}
