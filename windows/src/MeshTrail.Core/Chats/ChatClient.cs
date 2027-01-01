using System.Security.Cryptography;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;

namespace MeshTrail.Core.Chats;

public sealed record ChatTimings
{
    public TimeSpan Poll { get; init; } = TimeSpan.FromSeconds(1);
    /// <summary>How long a start waits for the other device, and when it says that none was found yet.</summary>
    public TimeSpan Find { get; init; } = TimeSpan.FromMinutes(3);
    public TimeSpan NoneYet { get; init; } = TimeSpan.FromSeconds(60);
    public TimeSpan Finish { get; init; } = TimeSpan.FromMinutes(2);
    /// <summary>How often the device is asked which chats it has, and how often while one is not ready.</summary>
    public TimeSpan List { get; init; } = TimeSpan.FromSeconds(15);
    public TimeSpan ListUnready { get; init; } = TimeSpan.FromSeconds(2);
    /// <summary>How long a join is followed, and then how long the device may take to list the group.</summary>
    public TimeSpan Join { get; init; } = TimeSpan.FromMinutes(3);
    public TimeSpan Listed { get; init; } = TimeSpan.FromSeconds(90);
}

/// <summary>
/// Private chats as the Android app and the PC test tool run them (V1DirectConversations.kt, tools/pc_member/direct.py).
/// One text per chat is on its way and the others wait behind it; an urgent one goes before all.
/// A text goes again with the same number until the other person's phone or computer has it, so it shows there once.
/// Everything runs on the thread that calls it, and continues there after each answer of the device.
/// </summary>
/// <param name="save">Saves the book. Called before the other side is told that its text arrived here.</param>
public sealed class ChatClient(ChatBook book, Action save, ISessionLog log, TimeProvider? time = null, ChatTimings? timings = null)
{
    public const int QueueLimit = 10;
    private const int SeenPerChat = 256;
    private static readonly TimeSpan ResendFirst = TimeSpan.FromSeconds(60);
    private static readonly TimeSpan ResendDelivered = TimeSpan.FromMinutes(5);
    private static readonly TimeSpan ResendMost = TimeSpan.FromMinutes(30);
    private static readonly TimeSpan ResendWindow = TimeSpan.FromHours(24);
    /// <summary>Between repeats in different chats, so the radio is free in between.</summary>
    private static readonly TimeSpan RepeatGap = TimeSpan.FromSeconds(20);
    private static readonly TimeSpan ReceiptGrace = TimeSpan.FromSeconds(30);
    private static readonly TimeSpan BusyRetry = TimeSpan.FromSeconds(5);
    private static readonly TimeSpan UrgentRetry = TimeSpan.FromSeconds(2);
    private static readonly TimeSpan NoAnswer = TimeSpan.FromSeconds(60);

    private const string NotConnected = "The devices couldn't connect. Keep them close and start again with a new code.";
    private const string EndedEarly = "No chat was started. The code ran out of time or the other person stopped. Start again with a new code.";
    private const string StillEnding = "Your earlier chat with this device is still ending. Try again in a moment.";
    public const string NeedsUpdate = "Your device needs an update to chat by code. No chat was started.";
    public const string NoneYet = "No device with this code found yet. Check the code.";
    public const string Found = "Your devices found each other. The chat opens by itself in a moment.";
    public const string QueueFull = "Queue is full";
    public const string Missed = "This message was already being sent, so it wasn't changed.";

    private readonly TimeProvider clock = time ?? TimeProvider.System;
    private readonly long started = (time ?? TimeProvider.System).GetTimestamp();
    private readonly ChatTimings times = timings ?? new();
    private readonly SemaphoreSlim oneAtATime = new(1, 1);
    private TimeSpan? listedAt;
    private TimeSpan? lastRepeat;
    private bool blockedRead;

    public ChatBook Book => book;

    /// <summary>The devices the board refuses chats from.</summary>
    public IReadOnlyList<string> Blocked { get; private set; } = [];

    /// <summary>The device said which chats it has on this connection.</summary>
    public bool Listed => listedAt is not null;

    /// <summary>False when the device's firmware has no private chats. Asked again on each connection.</summary>
    public bool Available { get; private set; } = true;

    private TimeSpan Now => clock.GetElapsedTime(started);
    private DateTimeOffset Wall => clock.GetUtcNow();

    /// <summary>For a book that was just read from the disk: what the timers of the last run said is gone.</summary>
    public void Resume()
    {
        if (book.NextId is 0 or >= DirectCommand.TextIdLimit) book.NextId = (uint)RandomNumberGenerator.GetInt32(1, int.MaxValue);
        foreach (var t in book.Chats.SelectMany(c => c.Texts).Where(t => t.Waits && !t.Here))
        {
            // The app stopped before the device answered: it goes again, with its number.
            if (t.Phase == DeliveryPhase.None) t.Phase = DeliveryPhase.Failed;
            if (t.Phase == DeliveryPhase.Queued) t.TakenAt = Now;
            var ago = Wall - (t.WentAt ?? t.At);
            t.FirstAt = Now - (ago < TimeSpan.Zero ? TimeSpan.Zero : ago);
            t.NextAt = Now;
        }
    }

    /// <summary>The connection was made again: the device is asked anew.</summary>
    public void LinkChanged()
    {
        listedAt = null;
        blockedRead = false;
        Available = true;
    }

    // ------------------------------------------------------------------ what the person writes

    /// <summary>What a text needs of the bytes a message may have.</summary>
    public static int Size(string text) => Wire.Bytes(text)?.Length ?? 0;

    /// <summary>Why a text can't go as it is; null when it can.</summary>
    public static string? Refusal(string text) =>
        text.Trim().Length == 0 ? "Enter a message before sending." :
        Wire.Bytes(text) is not { } said ? "This message has a character that can't be sent." :
        said.Length > DirectCommand.SendTextBytes ? "Shorten your message before sending." : null;

    /// <summary>
    /// Puts a text into the chat. It goes with the next round when no other is on its way. An urgent one is never too many,
    /// and while one is still to arrive another adds nothing. Neither is an answer to a call or "I'm OK" too many.
    /// </summary>
    public void Write(Chat chat, string text)
    {
        if (!chat.Ready) throw Fail("Not sent: this chat isn't ready yet.");
        if (Refusal(text) is { } why) throw Fail(why);
        var urgent = Urgent.Is(text);
        if (chat.Full && Calls.Rank(text) == 2) throw Fail(QueueFull);
        // An "I'm OK" that never left is taken back, or it would arrive after this call as if it were about it.
        if (urgent) chat.Texts.RemoveAll(t => t is { Waits: true, Here: true } && Calls.IsOk(t.Text));
        // One that left was about the call before it, so this is a new one.
        var already = urgent ? chat.Texts.Skip(chat.Texts.FindLastIndex(t => t.Mine && Calls.IsOk(t.Text)) + 1).Any(t => t is { Urgent: true, Waits: true })
            : chat.Full && chat.Waiting.Any(t => t.Here && t.Text == text);
        if (!already)
        {
            chat.Texts.Add(new ChatText { Id = book.TakeId(), Mine = true, Text = text, At = Wall, Here = true });
            Trim(chat);
        }
        DueNow(chat); // the person is there now, so the one on its way is tried at once
    }

    /// <summary>Changes a text that still waits behind another. False when it went out meanwhile.</summary>
    public static bool Edit(Chat chat, uint id, string text)
    {
        if (Refusal(text) is { } why) throw Fail(why);
        if (chat.Waiting.FirstOrDefault(t => t.Id == id) is not { Here: true } mine || mine == chat.OnItsWay) return false;
        mine.Text = text;
        return true;
    }

    /// <summary>Takes out a text that waits, or the one on its way while it fails. False when it is being sent or arrived.</summary>
    public static bool Delete(Chat chat, uint id, bool deviceOff) =>
        chat.Texts.Find(t => t.Mine && t.Id == id) is { } mine &&
        chat.ShownAs(mine, deviceOff) is Shown.Queued or Shown.WillRetry && chat.Texts.Remove(mine);

    private static void Trim(Chat chat)
    {
        // One still to arrive is never left out.
        while (chat.Texts.Count > ChatBook.TextsPerChat && chat.Texts.Find(t => !t.Waits) is { } oldest) chat.Texts.Remove(oldest);
    }

    // ------------------------------------------------------------------ one round

    /// <summary>What the device is asked about every second: its chats when due, then each ready chat's texts.</summary>
    public async Task RoundAsync(BoardSession board, CancellationToken cancel = default)
    {
        await oneAtATime.WaitAsync(cancel);
        try
        {
            var every = book.Chats.Any(c => c.State is ChatState.WaitingForPeer or ChatState.Accepted or ChatState.Ending) ? times.ListUnready : times.List;
            if (!Available) return;
            if (listedAt is null || Now - listedAt >= every) await ListAsync(board, cancel);
            if (!Available) return;
            foreach (var chat in book.Chats.OrderBy(c => Calls.Rank(c.OnItsWay?.Text ?? "")).ThenBy(c => c.OnItsWay?.NextAt ?? TimeSpan.MaxValue).ToList())
            {
                if (chat.Ready && !chat.EndedHere) await PumpAsync(board, chat, cancel);
                if (chat.Ready && !chat.EndedHere) await ReceiveAsync(board, chat, cancel);
            }
            if (!blockedRead) await ReadBlockedAsync(board, cancel);
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    private async Task<DirectReply> AskAsync(BoardSession board, byte[]? command, CancellationToken cancel)
    {
        if (command is null) throw new ArgumentException("The chat command does not fit.", nameof(command));
        var reply = DirectReply.Decode(await board.RequestAsync(FrameKind.DirectRequest, command, cancel));
        if (reply is null || (byte)reply.Op != command[5])
            throw new BoardException(BoardProblem.BadAnswer, "Your device sent an answer this app doesn't understand.");
        return reply;
    }

    // ------------------------------------------------------------------ the device's list

    private async Task ListAsync(BoardSession board, CancellationToken cancel)
    {
        var listed = new List<DirectConversation>();
        for (var slot = 0; slot < DirectCommand.Conversations; slot++)
        {
            var reply = await AskAsync(board, DirectCommand.Read(slot), cancel);
            if (reply.Status == DirectStatus.Unavailable)
            {
                Available = false;
                return;
            }
            if (reply is not DirectConversation c) throw Fail(Outcome(reply.Status)); // nothing is known of the others
            if (c is { Binding: not null, State: not ChatState.Ended }) listed.Add(c);
        }
        Take(listed);
        if (listedAt is null) log.Write("chats", $"count={listed.Count}");
        listedAt = Now;
    }

    private void Take(List<DirectConversation> listed)
    {
        // The same device can have an old chat that is still ending next to its new one.
        static int Rank(ChatState s) => s switch { ChatState.Ready => 0, ChatState.Accepted => 1, ChatState.WaitingForPeer => 2, _ => 3 };
        var now = listed.GroupBy(c => c.Binding!.Peer).ToDictionary(g => g.Key, g => g.MinBy(c => Rank(c.State))!);
        foreach (var chat in book.Chats.ToList())
        {
            var here = now.GetValueOrDefault(chat.Peer);
            if (chat.EndedHere && here?.Binding!.Scope != chat.Scope) book.Chats.Remove(chat); // gone, or a new one took its place
            else if (here is null)
            {
                (chat.State, chat.Generation, chat.Closed) = (ChatState.Empty, 0, true);
                // Nobody can say any more how far it got.
                foreach (var t in chat.Waiting.Where(t => t is { Here: false, Phase: DeliveryPhase.None or DeliveryPhase.Queued })) (t.Phase, t.Missed) = (DeliveryPhase.Unconfirmed, true);
            }
        }
        foreach (var (peer, c) in now)
        {
            var chat = book.Chat(peer);
            if (chat is null) book.Chats.Add(chat = new Chat { Peer = peer, Since = Wall });
            var ready = c.State == ChatState.Ready;
            var again = ready && chat.State is not (ChatState.Ready or ChatState.Empty) && chat.Scope == c.Binding!.Scope && chat.Generation == 0;
            var newKeys = ready && chat.Generation != c.Generation;
            (chat.Scope, chat.State, chat.Slot, chat.Generation) = (c.Binding!.Scope, c.State, c.Slot, c.Generation);
            chat.Closed = c.State == ChatState.Ending;
            if (again)
                foreach (var t in chat.Waiting.Where(t => t is { Here: false, Phase: DeliveryPhase.Queued }))
                    (t.Phase, t.NextAt) = (DeliveryPhase.Unconfirmed, Now); // taken while the chat was not ready: it goes again
            if (!ready) continue;
            if (newKeys)
            {
                chat.HeardAt = Wall; // the two devices just agreed on them, or the app just started
                if (again) DueNow(chat);
            }
            var contact = book.Contact(peer);
            if (contact is null && book.Contacts.Count < ChatBook.MostContacts)
                book.Contacts.Add(contact = new Contact { Peer = peer, FirstSeen = Wall });
            if (c.Name is { } name && PublicName.Valid(name, DirectReply.NameBytes)) contact?.Take(name);
        }
    }

    private async Task ReadBlockedAsync(BoardSession board, CancellationToken cancel)
    {
        var blocked = new List<string>();
        for (var slot = 0; slot < DirectCommand.BlockedDevices; slot++)
            if (await AskAsync(board, DirectCommand.ReadBlocked(slot), cancel) is DirectBlocked { Peer: { } peer }) blocked.Add(peer);
        Blocked = blocked;
        blockedRead = true;
    }

    // ------------------------------------------------------------------ texts

    /// <summary>The other device is there, or this person just wrote: a text that failed, or that the device did not take yet, goes now.</summary>
    private void DueNow(Chat chat)
    {
        chat.RepeatNow = true;
        if (chat.OnItsWay is { Phase: DeliveryPhase.None or DeliveryPhase.Failed or DeliveryPhase.Unconfirmed } t) GoesNow(t);
    }

    private void GoesNow(ChatText t)
    {
        if (t.NextAt > Now) t.NextAt = Now;
        t.Attempts = 0;
    }

    private void Heard(Chat chat)
    {
        chat.HeardAt = Wall;
        DueNow(chat);
    }

    /// <summary>Asks how far the text on its way got, then sends the copy that is due.</summary>
    private async Task PumpAsync(BoardSession board, Chat chat, CancellationToken cancel)
    {
        if (chat.OnItsWay is not { } t) return;
        if (!t.Here && t.Generation != chat.Generation)
        {
            // New keys (the chat was started again, or a device restarted): the last copy's answer can't come.
            if (t.Phase is DeliveryPhase.None or DeliveryPhase.Queued) (t.Phase, t.Missed) = (DeliveryPhase.Unconfirmed, true);
            t.Generation = chat.Generation;
            GoesNow(t);
            chat.RepeatNow = true;
        }
        if (!t.Here && t.Phase is DeliveryPhase.Queued or DeliveryPhase.Delivered)
        {
            await AskDeliveryAsync(board, chat, t, cancel);
            if (!chat.Ready || chat.OnItsWay is not { } next) return;
            t = next;
        }
        var now = Now;
        var overdue = now - t.TakenAt >= NoAnswer;
        if (t.Phase == DeliveryPhase.Queued && overdue || t.Phase != DeliveryPhase.Delivered && now - t.HeldSince >= NoAnswer) t.Missed = true;
        if (now < t.NextAt || !t.Here && t.Phase == DeliveryPhase.Queued && !overdue) return;
        var repeat = !t.Here && t.HeldSince is null;
        if (repeat && !t.Urgent && !chat.RepeatNow && now - lastRepeat < RepeatGap) return;
        await SendAsync(board, chat, t, repeat, cancel);
    }

    private async Task SendAsync(BoardSession board, Chat chat, ChatText t, bool repeat, CancellationToken cancel)
    {
        var (first, now) = (t.Here, Now);
        t.Here = false; // from here on the device may have it
        var ahead = t.Urgent && board.Compatibility?.Has(Compatibility.Feature.SendFirst) == true;
        DirectReply reply;
        try
        {
            reply = await AskAsync(board, DirectCommand.Send(chat.Slot, chat.Generation, t.Id, t.Text, ahead), cancel);
        }
        catch (Exception e) when (e is BoardException or OperationCanceledException)
        {
            // Nobody knows whether the device took it. It goes again with its number, so it shows once over there.
            if (t.Phase != DeliveryPhase.Delivered) t.Phase = DeliveryPhase.Unconfirmed;
            (t.Generation, t.HeldSince, t.NextAt) = (chat.Generation, t.HeldSince ?? now, now);
            throw;
        }
        if (reply.Status == DirectStatus.Stale)
        {
            (t.Here, t.NextAt) = (first, now + BusyRetry);
            await ListAsync(board, cancel); // the next round uses the new keys
            return;
        }
        chat.RepeatNow = false;
        if (repeat) lastRepeat = now;
        t.FirstAt ??= now;
        (t.IssuedAt, t.Generation) = (now, chat.Generation);
        if (reply.Status == DirectStatus.Busy) // still sending an earlier text or receipt: this copy did not go
        {
            (t.Here, t.HeldSince, t.NextAt) = (first, t.HeldSince ?? now, now + (t.Urgent ? UrgentRetry : BusyRetry));
            if (t.Phase == DeliveryPhase.None) t.Phase = DeliveryPhase.Failed;
            return;
        }
        var wait = now - t.FirstAt >= ResendWindow ? ResendMost
            : t.Phase != DeliveryPhase.Delivered ? ResendFirst
            : ResendFirst * Math.Pow(2, Math.Min(t.Attempts, 16)) is var longer && longer < ResendDelivered ? longer : ResendDelivered;
        (t.Attempts, t.NextAt, t.HeldSince) = (t.Attempts + 1, now + wait, null);
        if (reply.Status == DirectStatus.Ok)
        {
            if (t.Phase != DeliveryPhase.Queued || t.TakenAt is null) t.TakenAt = now;
            if (t.Phase != DeliveryPhase.Delivered) t.Phase = DeliveryPhase.Queued;
            if (t.WentAt is null && book.Contact(chat.Peer) is { } to) (to.Sent, to.LastAt) = (to.Sent + 1, Wall);
            t.WentAt ??= Wall;
            t.Tries++;
        }
        else
        {
            t.Here = first;
            if (t.Phase is DeliveryPhase.None) t.Phase = DeliveryPhase.Failed;
        }
        log.Write("text_sent", $"copy={t.Tries} {reply.Status}");
    }

    private async Task AskDeliveryAsync(BoardSession board, Chat chat, ChatText t, CancellationToken cancel)
    {
        var reply = await AskAsync(board, DirectCommand.Delivery(chat.Slot, chat.Generation, t.Id), cancel);
        if (reply.Status == DirectStatus.Stale) await ListAsync(board, cancel);
        if (reply.Status is DirectStatus.Stale or DirectStatus.Busy) return;
        // Anything else: the device has no record of this text.
        var phase = reply is DirectDelivery d && d.Id == t.Id && d.Generation == chat.Generation ? d.Phase : DeliveryPhase.Unconfirmed;
        if (phase == t.Phase || t.Phase == DeliveryPhase.Delivered && phase != DeliveryPhase.Collected) return;
        t.Phase = phase;
        t.Missed = phase is DeliveryPhase.Failed or DeliveryPhase.Unconfirmed || t.Missed && phase == DeliveryPhase.Queued;
        log.Write("text_delivery", $"{phase}");
        if (phase == DeliveryPhase.Collected)
        {
            t.ArrivedAt = Wall;
            if (book.Contact(chat.Peer) is { } to) to.Delivered++;
        }
        if (phase is DeliveryPhase.Delivered or DeliveryPhase.Collected) Heard(chat);
    }

    private async Task ReceiveAsync(BoardSession board, Chat chat, CancellationToken cancel)
    {
        if (chat.CursorGeneration != chat.Generation) (chat.CursorGeneration, chat.Cursor, chat.CollectAfter) = (chat.Generation, 0, TimeSpan.Zero);
        var heard = false;
        while (true)
        {
            var reply = await AskAsync(board, DirectCommand.Received(chat.Slot, chat.Generation, chat.Cursor), cancel);
            if (reply.Status == DirectStatus.Stale) await ListAsync(board, cancel);
            if (reply is not DirectReceived r || r.Generation != chat.Generation || r.Serial <= chat.Cursor) break;
            chat.Cursor = r.Serial;
            heard = true;
            if (!chat.Seen.Contains(r.Sender))
            {
                chat.Seen.Add(r.Sender);
                if (chat.Seen.Count > SeenPerChat) chat.Seen.RemoveAt(0);
                chat.Texts.Add(new ChatText { Id = r.Sender, Text = r.Text, At = Wall });
                chat.Unread++;
                Trim(chat);
                if (book.Contact(chat.Peer) is { } from) (from.Received, from.LastAt) = (from.Received + 1, Wall);
                log.Write("text_received");
            }
            if (!chat.ToCollect.Contains(r.Sender)) chat.ToCollect.Add(r.Sender);
        }
        if (heard)
        {
            Heard(chat);
            // They are there, but the receipt for the text on its way never came: a copy asks for it again.
            if (chat.OnItsWay is { Phase: DeliveryPhase.Delivered } t && !(Now - t.IssuedAt < ReceiptGrace)) GoesNow(t);
        }
        if (chat.ToCollect.Count == 0 || !chat.Ready || Now < chat.CollectAfter) return;
        save();
        foreach (var id in chat.ToCollect.ToList())
        {
            var reply = await AskAsync(board, DirectCommand.Collected(chat.Slot, chat.Generation, id), cancel);
            if (reply.Status is DirectStatus.Busy or DirectStatus.Stale)
            {
                chat.CollectAfter = Now + BusyRetry;
                break;
            }
            chat.ToCollect.Remove(id);
        }
    }

    // ------------------------------------------------------------------ starting

    public static int NewCode() => RandomNumberGenerator.GetInt32(100_000, DirectCommand.MaxCode + 1);

    /// <summary>
    /// Starts a chat by code and follows it until the device has it. The two devices prove the code to each other, so
    /// nobody has to confirm anything. Gives the other device's key. Cancelling tells the device to stop.
    /// </summary>
    public async Task<string> StartAsync(BoardSession board, bool start, int code, Action<string> say, CancellationToken cancel)
    {
        if (board.Compatibility?.Has(Compatibility.Feature.ChatCodeProof) != true) throw Fail(NeedsUpdate); // not even asked
        try
        {
            var begun = await AskAsync(board, DirectCommand.Begin(start, code), cancel);
            if (begun.Status is not (DirectStatus.Ok or DirectStatus.Busy)) throw Fail(Outcome(begun.Status));
            log.Write("chat_begin", start ? "start" : "join");
            var other = await FindAsync(board, say, cancel);
            say(Found);
            await FinishAsync(board, other, cancel);
            log.Write("chat_connected");
            await ListNowAsync(board, cancel);
            return other.Peer;
        }
        catch (Exception e) when (e is OperationCanceledException or RanOut)
        {
            try { await AskAsync(board, DirectCommand.Decline(), CancellationToken.None); }
            catch (BoardException) { log.Write("chat_decline_failed"); }
            throw;
        }
    }

    private async Task<DirectBinding> FindAsync(BoardSession board, Action<string> say, CancellationToken cancel)
    {
        var (since, said) = (Now, false);
        while (Now - since < times.Find)
        {
            var reply = await AskAsync(board, DirectCommand.Review(), cancel);
            if (reply is DirectReviewed found) return found.Binding;
            if (reply.Status != DirectStatus.Busy) throw Fail(reply.Status == DirectStatus.Refused ? NotConnected : Outcome(reply.Status));
            if (!said && Now - since >= times.NoneYet)
            {
                say(NoneYet);
                said = true;
            }
            await Task.Delay(times.Poll, cancel);
        }
        throw new RanOut(Outcome(DirectStatus.Expired));
    }

    private async Task FinishAsync(BoardSession board, DirectBinding other, CancellationToken cancel)
    {
        var accepted = await AskAsync(board, DirectCommand.Accept(other), cancel);
        if (accepted.Status != DirectStatus.Ok) throw Fail(await RefusedAsync(board, accepted.Status, other, cancel));
        for (var since = Now; ;)
        {
            var reply = await AskAsync(board, DirectCommand.Finish(other), cancel);
            if (reply.Status == DirectStatus.Ok) return;
            if (reply.Status == DirectStatus.Refused) throw Fail(NotConnected);
            if (reply.Status != DirectStatus.Busy) throw Fail(await RefusedAsync(board, reply.Status, other, cancel));
            if (Now - since > times.Finish) throw new RanOut(NotConnected);
            await Task.Delay(times.Poll, cancel);
        }
    }

    private async Task<string> RefusedAsync(BoardSession board, DirectStatus status, DirectBinding other, CancellationToken cancel)
    {
        if (status == DirectStatus.Refused) return EndedEarly;
        if (status == DirectStatus.Stale)
        {
            await ListNowAsync(board, cancel);
            if (book.Chat(other.Peer)?.State == ChatState.Ending) return StillEnding;
        }
        return Outcome(status);
    }

    private async Task ListNowAsync(BoardSession board, CancellationToken cancel)
    {
        await oneAtATime.WaitAsync(cancel);
        try { await ListAsync(board, cancel); }
        finally { oneAtATime.Release(); }
    }

    /// <summary>The Android app's words (V1DirectChatRules.outcomeText).</summary>
    private static string Outcome(DirectStatus status) => status switch
    {
        DirectStatus.Declined => "They declined. No chat was started.",
        DirectStatus.Blocked => "No chat was started. That device is blocked.",
        DirectStatus.Full => "Your device already has 8 chats. End one before starting another.",
        DirectStatus.Expired => "The code ran out of time. Start again with a new code.",
        DirectStatus.Stale => "The other device changed. Start again with a new code.",
        DirectStatus.Unavailable or DirectStatus.Busy => "Your device isn't ready for chats. Check it is connected and try again.",
        DirectStatus.WrongCode => "The codes didn't match. No chat was started. Start again with a new code.",
        DirectStatus.OtherNeedsUpdate => "The other device needs an update to chat by code. No chat was started.",
        DirectStatus.TryLater => "Too many wrong codes. Try a code again in 30 minutes.",
        _ => "Your device couldn't start a chat. A device paired with another device by \"Pair two boards\" can't start chats.",
    };

    // ------------------------------------------------------------------ ending, blocking, forgetting

    /// <summary>Ends the chat on the device; its texts go when the device lets go of it. One the device no longer has goes at once.</summary>
    public async Task EndAsync(BoardSession board, Chat chat, CancellationToken cancel = default)
    {
        await oneAtATime.WaitAsync(cancel);
        try
        {
            if (!chat.EndedHere) await ListAsync(board, cancel);
            if (chat.State == ChatState.Empty)
            {
                book.Chats.Remove(chat);
                return;
            }
            var reply = await AskAsync(board, DirectCommand.End(chat.Binding), cancel);
            if (reply.Status != DirectStatus.Ok) throw Fail("Your device didn't end the chat. Try again.");
            log.Write("chat_ended");
            chat.EndedHere = true;
            await ListAsync(board, cancel);
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    public async Task BlockAsync(BoardSession board, string peer, CancellationToken cancel = default)
    {
        await oneAtATime.WaitAsync(cancel);
        try
        {
            await ListAsync(board, cancel);
            var chat = book.Chat(peer);
            var listed = chat is not null && chat.State != ChatState.Empty;
            if (!listed && board.Compatibility?.Has(Compatibility.Feature.ContactsOnlyAndBlocked) != true)
                throw new BoardException(BoardProblem.NotSupported, "Update your device to use this.");
            var reply = await AskAsync(board, listed ? DirectCommand.Block(chat!.Binding) : DirectCommand.BlockKey(peer), cancel);
            if (reply.Status != DirectStatus.Ok)
                throw Fail(reply.Status == DirectStatus.Full ? "Your device already blocks 16 devices. Unblock one first."
                    : "Your device didn't block it. Try again.");
            log.Write("blocked");
            if (listed) chat!.EndedHere = true;
            else if (chat is not null) book.Chats.Remove(chat);
            await ListAsync(board, cancel);
            await ReadBlockedAsync(board, cancel);
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    public async Task UnblockAsync(BoardSession board, string peer, CancellationToken cancel = default)
    {
        await oneAtATime.WaitAsync(cancel);
        try
        {
            var reply = await AskAsync(board, DirectCommand.Unblock(peer), cancel);
            if (reply.Status != DirectStatus.Ok) throw Fail("Your device didn't unblock it. Try again.");
            log.Write("unblocked");
            await ReadBlockedAsync(board, cancel);
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    /// <summary>The device and this computer forget a contact. Only without a chat.</summary>
    public async Task ForgetAsync(BoardSession board, string peer, CancellationToken cancel = default)
    {
        await oneAtATime.WaitAsync(cancel);
        try
        {
            var reply = await AskAsync(board, DirectCommand.Forget(peer), cancel);
            if (reply.Status != DirectStatus.Ok)
                throw Fail(reply.Status == DirectStatus.Refused ? "End the chat with this device first." : "Your device didn't remove it. Try again.");
            log.Write("contact_removed");
            book.Contacts.RemoveAll(c => c.Peer == peer);
            book.Chats.RemoveAll(c => c.Peer == peer);
        }
        finally
        {
            oneAtATime.Release();
        }
    }

    private static BoardException Fail(string text) => new(BoardProblem.Chat, text);

    /// <summary>No other device in time: the board has to stop looking too.</summary>
    private sealed class RanOut(string text) : BoardException(BoardProblem.Chat, text);
}
