using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;

namespace MeshTrail.App;

/// <summary>Groups: joining, creating, inviting, and what the Messages page shows of them.</summary>
public sealed partial class Main
{
    private static readonly TimeSpan InviteWorks = TimeSpan.FromMinutes(3);

    private readonly Field invitation = new();
    private readonly Field groupName = new();

    private GroupClient groups = new(new ChatBook(), () => { }, log);
    private CancellationTokenSource? joining;
    private string joinStatus = "";
    private Task joinTask = Task.CompletedTask;
    private Task inviteTask = Task.CompletedTask;
    private TimeSpan invitedAt;
    private JoinStep invitedStep;

    private Group? OpenGroup => Book.Group(openChat);
    private int GroupsUsed => Book.Groups.Count(g => g.Scope is not null);

    // ------------------------------------------------------------------ what the person does

    /// <summary>False when the action is not about a group.</summary>
    private bool DoGroups(string action, object? about)
    {
        switch (action)
        {
            case "send" when OnMessages && OpenGroup is { } to:
                Try(() => Send(to));
                return true;
            case "edit" when OnMessages && OpenGroup is { Open: true } && Mine(about) is { } text:
                (editing, notice) = (text.Id, "");
                changed.Text = text.Text;
                return true;
            case "delete" when OnMessages && Mine(about) is { } text:
                dialog = new AskDialog("Delete this message?", "It hasn't been sent.", "Keep", "Delete", "delete-now", openChat, text.Id);
                return true;
            case "delete-now" when dialog is AskDialog ask && Book.Group(ask.Peer) is { } from:
                dialog = null;
                if (!GroupClient.Delete(from, ask.Id, Link != ConnectionState.Connected)) notice = "This message was already being sent, so it wasn't deleted.";
                Try(Save);
                return true;
            case "again" when OnMessages && Mine(about) is { Choice: true } text:
                if (text.Failure == GroupFailure.NotTaken) Try(() => Again(openChat, text.Id));
                else dialog = new AskDialog("Send this message again?", "Your device may already have it. The group could then get it twice.", "Cancel", "Send again", "again-now", openChat, text.Id);
                return true;
            case "again-now" when dialog is AskDialog ask:
                dialog = null;
                Try(() => Again(ask.Peer, ask.Id));
                return true;
            case "remove" when OnMessages && Mine(about) is { Choice: true } text:
                dialog = new AskDialog("Delete this message?", text.Failure == GroupFailure.NotTaken ? "It hasn't been sent."
                    : "It is deleted from this computer only. Your device may already have it.", "Keep", "Delete", "remove-now", openChat, text.Id);
                return true;
            case "remove-now" when dialog is AskDialog ask && Book.Group(ask.Peer) is { } from:
                dialog = null;
                GroupClient.Remove(from, ask.Id);
                Try(Save);
                Round();
                return true;
            case "options" when OnMessages && OpenGroup is { } group:
                dialog = Options(group);
                return true;
            case "join-group" when (OnMessages || OnContacts) && MayUseGroups():
                if (joinTask.IsCompleted) invitation.Text = "";
                dialog = Joining();
                return true;
            case "join-now" when dialog is JoinGroupDialog { CanJoin: true } && GroupInvite.Bytes(invitation.Text) is { } invite:
                notice = "";
                if (session is { } by) Run(() => joinTask = JoinAsync(by, invite));
                return true;
            case "create-group" when (OnMessages || OnContacts) && MayUseGroups():
                groupName.Text = "";
                dialog = new CreateGroupDialog(groupName, LocationRule.Preferred, false);
                return true;
            case "rule-off" or "rule-preferred" when dialog is CreateGroupDialog { Creating: false } d:
                dialog = d with { Rule = action == "rule-off" ? LocationRule.Off : LocationRule.Preferred };
                return true;
            case "create-now" when dialog is CreateGroupDialog { Creating: false } d:
                Create(d);
                return true;
            case "invite" when dialog is GroupOptionsDialog o && Book.Group(o.Key) is { } group:
                OnDevice(to => InviteAsync(to, group));
                return true;
            case "copied" when dialog is InviteDialog d:
                dialog = d with { Copied = true };
                return true;
            case "leave" when dialog is GroupOptionsDialog o:
                dialog = new AskDialog($"Leave {o.Name}?", "Your device tells the administrator's device that you left, and it takes you off the group. " +
                    "Then your device stops using this group. To come back, ask the administrator for a new invitation.", "Stay", "Leave group", "leave-now", o.Key);
                return true;
            case "stop" when dialog is GroupOptionsDialog o:
                dialog = new AskDialog($"Stop using {o.Name} now?", "Your device stops using this group at once. The administrator's device may not know yet that you left, " +
                    "so the others may still see you as a member.", "Wait", "Stop now", "stop-now", o.Key);
                return true;
            case "end-group" when dialog is GroupOptionsDialog o:
                dialog = new AskDialog($"End {o.Name} for everyone?", "Every member's device is told the group has ended the next time it reaches yours. " +
                    "Messages and location sharing stop for everyone. You can't undo this.", "Keep", "End group", "end-group-now", o.Key);
                return true;
            case "clear" when dialog is GroupOptionsDialog o && Book.Group(o.Key) is { } group:
                dialog = new AskDialog($"Clear {o.Name}?", (group is { Administers: true, Left: GroupLeft.Ended }
                    ? "Members whose devices have not reached yours since you ended the group still have it and don't know it has ended. Clearing stops telling them. " +
                      "If you can, wait until each member has been near you. " : "") +
                    "Your device forgets this group and frees its place for another group. Its messages stay on this computer.", "Cancel", "Clear", "clear-now", o.Key);
                return true;
            case "delete-chat" when dialog is GroupOptionsDialog o:
                dialog = new AskDialog($"Delete the messages of {o.Name}?", "They are deleted from this computer only. You can't undo this.", "Keep", "Delete", "delete-chat-now", o.Key);
                return true;
            case "delete-chat-now" when dialog is AskDialog ask && Book.Group(ask.Peer) is { } gone:
                dialog = null;
                groups.DeleteChat(gone);
                Try(Save);
                return true;
            case "leave-now" or "stop-now" or "end-group-now" or "clear-now" when dialog is AskDialog ask && Book.Group(ask.Peer) is { } group:
                OnDevice(to => action switch
                {
                    "leave-now" => groups.LeaveAsync(to, group, closing.Token),
                    "stop-now" => groups.StopHereAsync(to, group, closing.Token),
                    "end-group-now" => groups.EndAsync(to, group, closing.Token),
                    _ => groups.ClearAsync(to, group, closing.Token),
                });
                return true;
            default:
                return false;
        }
    }

    private GroupText? Mine(object? about) => about is Line line ? OpenGroup?.Texts.Find(t => t.Mine && t.Id == line.Id) : null;

    private bool MayUseGroups()
    {
        notice = Link != ConnectionState.Connected ? "Connect your device first. Groups go through your device."
            : !groups.Available ? "Groups aren't available on your device." : "";
        return notice.Length == 0;
    }

    private void Send(Group group)
    {
        notice = "";
        if (editing is { } id)
        {
            var done = GroupClient.Edit(group, id, changed.Text.Trim());
            editing = null;
            if (!done) notice = ChatClient.Missed;
        }
        else
        {
            var draft = Draft(group.Key);
            groups.Write(group, draft.Text.Trim());
            draft.Text = "";
        }
        Save();
        Round();
    }

    private void Again(string key, uint id)
    {
        notice = Book.Group(key) is { } group && groups.SendAgain(group, id) ? "" : "This message can't be sent again.";
        Save();
        Round();
    }

    private void Create(CreateGroupDialog d)
    {
        var wanted = groupName.Text.Trim();
        if (!GroupCommand.NameValid(wanted))
        {
            notice = wanted.Length == 0 ? "Enter a name for the group." : "This name can't be used. Use a shorter one without special signs.";
            return;
        }
        if (session is not { } to) return;
        notice = "";
        dialog = d with { Creating = true };
        Run(async () =>
        {
            try
            {
                var key = await groups.CreateAsync(to, wanted, d.Rule, closing.Token);
                Save();
                screen = Screen.Messages;
                OpenChat(key);
                dialog = null;
            }
            finally
            {
                if (dialog is CreateGroupDialog open) dialog = open with { Creating = false };
            }
        });
    }

    /// <summary>Goes on when the dialog is closed. The group opens by itself, but never under someone who is writing.</summary>
    private async Task JoinAsync(BoardSession to, byte[] invite)
    {
        using var stop = joining = CancellationTokenSource.CreateLinkedTokenSource(closing.Token);
        joinStatus = "Giving the invitation to your device…";
        Show();
        try
        {
            var key = await groups.JoinAsync(to, invite, words => { joinStatus = words; Show(); }, stop.Token);
            Save();
            if (dialog is JoinGroupDialog || dialog is null && !typing)
            {
                dialog = null;
                screen = Screen.Messages;
                OpenChat(key);
            }
            else notice = $"Your device is now in {Book.Group(key)?.Title}.";
        }
        finally
        {
            joinStatus = "";
            joining = null;
        }
    }

    private async Task InviteAsync(BoardSession to, Group group)
    {
        var text = await groups.InviteAsync(to, group, closing.Token);
        if (dialog is not null) return; // the person went on to something else
        (invitedAt, invitedStep) = (Now, JoinStep.None);
        dialog = new InviteDialog(text, group.Title, "", "", false);
        inviteTask = FollowInviteAsync(to, group, text);
    }

    private async Task FollowInviteAsync(BoardSession to, Group group, string text)
    {
        var begun = false;
        while (!closing.IsCancellationRequested && dialog is InviteDialog d && d.Code == text && !(begun && GroupClient.Ends(invitedStep)))
        {
            try
            {
                var step = await groups.InvitedAsync(to, group, closing.Token);
                begun |= step != JoinStep.None && !GroupClient.Ends(step); // else it is about the one before
                if (begun && step != JoinStep.None) invitedStep = step;
                Save();
                Show();
                await Task.Delay(times.Chats.Poll, closing.Token);
            }
            catch (OperationCanceledException)
            {
                return;
            }
            catch (BoardException e)
            {
                log.Write("invite_follow_failed", $"{e.Problem}");
                try { await Task.Delay(times.Chats.ListUnready, closing.Token); } catch (OperationCanceledException) { return; }
            }
        }
    }

    // ------------------------------------------------------------------ showing

    /// <summary>These follow what happens while they are open.</summary>
    private object? Fresh(object? open) => open switch
    {
        JoinGroupDialog => Joining(),
        GroupOptionsDialog o => Book.Group(o.Key) is { } group ? Options(group) : null,
        InviteDialog d => Inviting(d),
        QuickMessagesDialog => Quick(),
        SettingsDialog => Settings(),
        _ => open,
    };

    private JoinGroupDialog Joining()
    {
        var invite = GroupInvite.Bytes(invitation.Text) is { } bytes ? GroupInvite.Decode(bytes) : null;
        var busy = !joinTask.IsCompleted || joinStatus.Length > 0;
        return new JoinGroupDialog(invitation, invite?.Label ?? "", invite?.Rule switch
        {
            null => invitation.Text.Trim().Length == 0 ? "" : "That isn't a MeshTrail invite code.",
            LocationRule.Off => "Nobody shares their location in this group.",
            LocationRule.Preferred => "This group prefers shared locations. This app can't share yours yet, so you join without it.",
            _ => "This group requires location sharing, which this app doesn't have yet. Join it with the Android app.",
        }, invite is { Rule: not LocationRule.Required } && !busy, busy, joinStatus);
    }

    private InviteDialog Inviting(InviteDialog d)
    {
        var left = InviteWorks - (Now - invitedAt);
        var over = left <= TimeSpan.Zero && invitedStep is JoinStep.None or JoinStep.Waiting;
        return d with
        {
            Left = over ? "This invitation has expired. Choose Invite someone to make a new one."
                : left <= TimeSpan.Zero || invitedStep == JoinStep.Joined ? "" : $"Works once, while your device stays on. {(int)left.TotalMinutes}:{left.Seconds:00} left",
            Status = over ? "" : invitedStep switch
            {
                JoinStep.None => "",
                JoinStep.Waiting => "Waiting for the person joining. Keep the two devices near each other.",
                JoinStep.Joined => "The new member was added to the group. Check who joined in the member list.",
                JoinStep.Cancelled => "The join didn't happen. Nobody was added. Your device stopped it: it may have no room for another member's keys, or the join was " +
                    "cancelled. Clear an ended or removed group to make room, then make a new invitation.",
                _ => GroupClient.Joining(invitedStep),
            },
        };
    }

    private GroupOptionsDialog Options(Group g)
    {
        var you = g.You;
        var current = g.Scope is not null && g.Left == GroupLeft.No;
        Fact[] facts =
            [
                new("Administrator", g.Members.Find(m => m.Administrator) is { } admin ? admin == you ? "You" : admin.Name : Words.None),
                new("Location rule", $"{g.Rule}"),
                new("In this group", g.Left switch { GroupLeft.Ended => "The group has ended", GroupLeft.Gone => "No longer in this group", _ => g.Leaving ? "Leaving" : "Yes" }),
            ];
        var cards = GroupCards(g);
        return new GroupOptionsDialog(g.Key, g.Title, facts,
            $"Members ({g.Members.Count} of {GroupCommand.Members})",
            [.. g.Members.Select(m => new Fact(m.Name, m == you ? "You" : !current ? "" : g.Pairs.GetValueOrDefault(m.Tag) switch
            {
                PairState.Connected => "Connected",
                PairState.Waiting => "Not connected yet · waiting for their device",
                PairState.Connecting => "Connecting",
                PairState.Failed => "Not connected yet · your device keeps trying",
                _ => "Not connected yet",
            }))])
        {
            // The members are listed below.
            AllFacts = [facts[0], cards[1].Row, facts[2], cards[2].Row, cards[3].Row],
            CanInvite = g.Ready && g.Administers && g.Members.Count < GroupCommand.Members,
            CanEnd = g.Ready && g.Administers,
            CanLeave = g.Ready && !g.Administers,
            CanStop = current && g.Leaving,
            CanClear = g.Scope is not null && g.Left != GroupLeft.No,
            CanDelete = g.Scope is null && g.Left != GroupLeft.No,
        };
    }

    private Conversation Listed(Group g)
    {
        var red = CallsIn(g).Any(Red);
        return new(g.Key, g.Title, red ? Urgent.Text : g.Texts.LastOrDefault() is { } last ? $"{(last.Mine ? "You" : g.NameOf(last))}: {last.Text}" : "No messages yet.",
            Words.When(Local(g.LastAt), LocalNow), g.Unread, g.Key == openChat, red);
    }

    private Line Row(Group g, GroupText t, string day = "")
    {
        var off = Link != ConnectionState.Connected;
        var remarks = new List<string>();
        if (t.MissingBefore > 0) remarks.Add(t.MissingBefore == 1 ? "1 earlier message from this person didn't arrive." : $"{t.MissingBefore} earlier messages from this person didn't arrive.");
        if (t.Conflict) remarks.Add("This message may not match what was sent. Check with the sender.");
        return new(t.Id, Words.Time(Local(t.At)), t.Mine ? "You" : g.NameOf(t), t.Text, Words.Group(g, t, off), Words.Took(t.Took), t.Mine, Day: day)
        {
            Urgent = t.Urgent,
            Good = t.Mine && t.Reached > 0 && t.Reached == t.Total,
            CanEdit = g.Open && t.Here && g.ShownAs(t, off) == Shown.Queued,
            CanDelete = t.Mine && GroupClient.MayDelete(g, t, off),
            CanAgain = g.MayGoAgain(t),
            AgainLabel = t.Failure == GroupFailure.NotTaken ? "Try again" : "Send again",
            CanRemove = t.Choice,
            Named = !t.Mine,
            Remark = string.Join(' ', remarks),
        };
    }

    private MessagesPage GroupPage(Group g, string places, ConnectionState link)
    {
        Sync(lines, WithDays(g.Texts, t => t.At, (t, day) => Row(g, t, day)));
        if (editing is { } id && !(g.Open && g.Texts.Exists(t => t.Mine && t.Id == id))) editing = null;
        var draft = editing is null ? Draft(g.Key) : changed;
        var urgent = Urgent.Is(draft.Text.Trim());
        var full = editing is null && g.Full && Calls.Rank(draft.Text.Trim()) == 2;
        var others = g.Members.Where(m => m != g.You).Select(m => m.Name).ToList();
        return WithQuick(new MessagesPage(conversations, lines, places)
        {
            Peer = g.Key,
            Title = g.Title,
            Subtitle = others.Count == 0 ? g.Members.Count == 0 ? "Group" : "Group · only you" : $"Group · {string.Join(", ", others)}{(g.You is null ? "" : " and you")}",
            OptionsLabel = "Group options",
            Cards = GroupCards(g),
            Calls = Bars(CallsIn(g), g.Open, g.Open),
            Note = editing is not null ? "Edit queued message" : GroupNote(g, link),
            Draft = draft,
            Counter = $"{ChatClient.Size(draft.Text)} of {GroupCommand.TextBytes}",
            SendLabel = editing is not null ? "Save" : full ? ChatClient.QueueFull : urgent || !g.Blocked ? "Send" : "Queue",
            CanSend = !full && g.Open,
            CanWrite = g.Open,
            Editing = editing is not null,
        }, g.Open, g.Full, g.Blocked);
    }

    private static string GroupNote(Group g, ConnectionState link) =>
        g.Left == GroupLeft.Ended ? "This group has ended. You can still read its messages." :
        g.Left == GroupLeft.Gone ? "You are no longer in this group. You can still read its messages." :
        g.Leaving ? "You are leaving this group. The administrator's device has to take you off it first." :
        g.Held || g.Stopped ? string.Join('\n', new[]
        {
            g.Held ? "Queued messages wait until you send or delete the ones your device didn't confirm." : "",
            g.Stopped ? "Queued messages wait until you try again or delete the one that wasn't sent." : "",
        }.Where(s => s.Length > 0)) :
        link != ConnectionState.Connected ? "Your device isn't connected. Messages you send now go when it's back." :
        g is { Scope: not null, Members.Count: 1 } ? "Nobody else is here yet. Choose Group options, then Invite someone." : "";

    private Card[] GroupCards(Group g)
    {
        var all = g.Texts.Where(t => t.Took is not null && Today(t.At)).ToList();
        var from = g.Texts.LastOrDefault(t => !t.Mine);
        var admin = g.Members.Find(m => m.Administrator);
        return
        [
            new("Members", $"{g.Members.Count} of {GroupCommand.Members}", admin is null ? "" : $"admin: {(admin == g.You ? "you" : admin.Name)}", [(double)g.Members.Count / GroupCommand.Members]),
            new("Location rule", $"{g.Rule}", g.Rule == LocationRule.Off ? "nobody shares" : "yours not shared"),
            new("Sent to all today", $"{all.Count}", all.Count == 0 ? "none yet" : $"{Average([.. all.Select(t => t.Took!.Value)])} on average", TookBars([.. all.Select(t => t.Took!.Value)])),
            new("Last heard", from is null ? "Nobody yet" : Words.When(Local(from.At), LocalNow), from is null ? "" : $"from {g.NameOf(from)}",
                PerHour(g.Texts.Where(t => !t.Mine).Select(t => t.At))),
        ];
    }
}
