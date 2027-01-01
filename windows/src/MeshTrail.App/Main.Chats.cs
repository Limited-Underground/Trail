using System.Collections.ObjectModel;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;

namespace MeshTrail.App;

/// <summary>Private chats and contacts: what the person does with them, and what the two pages show.</summary>
public sealed partial class Main
{
    private const int NicknameChars = 32;
    private static readonly TimeSpan NotAnswering = TimeSpan.FromMinutes(2);

    private readonly ObservableCollection<Conversation> conversations = [];
    private readonly ObservableCollection<Line> lines = [];
    private readonly ObservableCollection<Person> people = [];
    private readonly Dictionary<string, Field> drafts = [];
    private readonly Field changed = new();
    private readonly Field code = new();
    private readonly Field nickname = new();

    private ChatClient chats = new(new ChatBook(), () => { }, log);
    private string openChat = "";
    private string openContact = "";
    private uint? editing;
    private bool inFront;
    private CancellationTokenSource? starting;
    private Task startTask = Task.CompletedTask;
    private Task roundTask = Task.CompletedTask;
    private string roundNotice = "";

    private ChatBook Book => chats.Book;
    private DateTimeOffset LocalNow => clock.GetLocalNow();
    private Chat? Open => Book.Chat(openChat);
    private bool OnMessages => step is null && dialog is null && screen == Screen.Messages;
    private bool OnContacts => step is null && dialog is null && screen == Screen.Contacts;
    private int PlacesUsed => Book.Chats.Count(c => c.State != ChatState.Empty);

    private void LoadChats()
    {
        var book = new ChatBook();
        try
        {
            book = computer.Chats.Load();
        }
        catch (InvalidDataException e)
        {
            log.Write("chats_unreadable");
            computer.Chats.SetAside();
            notice = $"{e.Message} They start empty, and the old file is kept.";
        }
        KeepCallsFromNow(book);
        chats = new ChatClient(book, Save, log, clock, times.Chats);
        chats.Resume();
        groups = new GroupClient(book, Save, log, clock, times.Chats);
        groups.Resume();
        foreach (var field in new[] { changed, code, nickname, invitation, groupName, newQuick, changedQuick }) field.PropertyChanged += (_, _) => Show();
    }

    private void Save()
    {
        try
        {
            computer.Chats.Save(Book);
        }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException)
        {
            log.Write("chats_not_saved", e.GetType().Name);
            throw new BoardException(BoardProblem.Chat, "Your messages can't be saved on this computer.", e);
        }
    }

    private async Task CloseChatsAsync()
    {
        await Task.WhenAny(startTask); // WhenAny: how it ended was already said
        await Task.WhenAny(joinTask);
        await inviteTask;
        await roundTask;
        try { Save(); } catch (BoardException) { }
    }

    /// <summary>The window is the one the person looks at. Only then a message counts as seen.</summary>
    public void SetInFront(bool now)
    {
        inFront = now;
        Show();
    }

    private void SeeChat()
    {
        if (!inFront || !OnMessages) return;
        if (Open is { } chat) chat.Unread = 0;
        if (OpenGroup is { } group) group.Unread = 0;
    }

    // ------------------------------------------------------------------ rounds

    private void Round()
    {
        if (!roundTask.IsCompleted || session is not { } to || Link != ConnectionState.Connected) return;
        roundTask = RoundAsync(to);
    }

    private async Task RoundAsync(BoardSession to)
    {
        var said = "";
        // A problem with chats does not stop groups.
        foreach (var round in new Func<BoardSession, CancellationToken, Task>[] { chats.RoundAsync, groups.RoundAsync })
        {
            try
            {
                try { await round(to, closing.Token); }
                finally { Save(); }
            }
            catch (OperationCanceledException)
            {
                return;
            }
            catch (BoardException e) when (e.Problem == BoardProblem.Chat)
            {
                said = e.Message;
            }
            catch (BoardException e)
            {
                log.Write("round_failed", e.ForLog); // the next round is a moment away
                if (e.Problem == BoardProblem.Link) break;
            }
            catch (Exception e)
            {
                log.Write("error", e.GetType().Name);
                said = $"Something went wrong in the app ({e.GetType().Name}).";
            }
        }
        if (said.Length > 0) notice = said;
        else if (roundNotice.Length > 0 && notice == roundNotice) notice = "";
        roundNotice = said;
        Show();
    }

    // ------------------------------------------------------------------ what the person does

    private void DoChats(string action, object? about)
    {
        switch (action)
        {
            case "choose" when about is Conversation row && OnMessages:
                OpenChat(row.Peer);
                break;
            case "choose" when about is Person row && OnContacts:
                (openContact, notice) = (row.Peer, "");
                break;
            case "up" or "down" when OnMessages && !typing:
                if (Next(conversations, c => c.Chosen, action) is { } beside) OpenChat(beside.Peer);
                break;
            case "up" or "down" when OnContacts:
                if (Next(people, p => p.Chosen, action) is { } person) openContact = person.Peer;
                break;
            case "open-chat" when OnContacts:
                if (Book.Chat(openContact) is null) break;
                screen = Screen.Messages;
                OpenChat(openContact);
                break;
            case "send" when OnMessages && Open is { Closed: false } to:
                Try(() => Send(to));
                break;
            case "edit" when OnMessages && about is Line line && Open is { Closed: false } its && its.Texts.Find(t => t.Mine && t.Id == line.Id) is { } text:
                (editing, notice) = (text.Id, "");
                changed.Text = text.Text;
                break;
            case "delete" when OnMessages && about is Line line && Open?.Texts.Find(t => t.Mine && t.Id == line.Id) is { } text:
                dialog = new AskDialog("Delete this message?", text.Here ? "It hasn't been sent." :
                    "It may already have arrived. Deleting it only stops sending it again.", "Keep", "Delete", "delete-now", openChat, text.Id);
                break;
            case "delete-now" when dialog is AskDialog ask:
                dialog = null;
                if (Book.Chat(ask.Peer) is { } from && !ChatClient.Delete(from, ask.Id, Link != ConnectionState.Connected))
                    notice = "This message was already being sent, so it wasn't deleted.";
                Try(Save);
                break;
            case "start-chat" when OnMessages || OnContacts:
                if (!MayStart()) break;
                var shown = ChatClient.NewCode();
                dialog = new YourCodeDialog($"{shown / 1000:000} {shown % 1000:000}", "Waiting for the other device…");
                Run(() => startTask = StartChatAsync(startTask, start: true, shown));
                break;
            case "enter-code" when OnMessages || OnContacts:
                if (!MayStart()) break;
                code.Text = "";
                dialog = new EnterCodeDialog(code, false, "");
                break;
            case "connect" when dialog is EnterCodeDialog { Connecting: false }:
                Connect();
                break;
            case "options" when OnMessages && Open is not null:
                dialog = Options(openChat);
                break;
            case "nickname" when (OnContacts ? openContact : (dialog as OptionsDialog)?.Peer) is { } peer && Book.Contact(peer) is { } contact:
                nickname.Text = contact.Nickname ?? "";
                notice = "";
                dialog = new NicknameDialog(peer, contact.Nickname is null ? "Set nickname" : "Change nickname", nickname);
                break;
            case "save-nickname" when dialog is NicknameDialog d:
                Try(() => SaveNickname(d.Peer));
                break;
            case "end" when dialog is OptionsDialog o:
                dialog = new AskDialog("End this chat?", $"This closes the chat. {o.Name} stays in your contacts. To talk again, start a chat with a code.",
                    "Keep", "End chat", "end-now", o.Peer);
                break;
            case "end-now" when dialog is AskDialog ask && Book.Chat(ask.Peer) is { } ending:
                OnDevice(to => chats.EndAsync(to, ending, closing.Token));
                break;
            case "block" when (OnContacts ? openContact : (dialog as OptionsDialog)?.Peer) is { Length: > 0 } peer:
                var id = DeviceId.Of(Convert.FromHexString(peer));
                dialog = new AskDialog($"Block {Name(peer)}'s device?", Book.Chat(peer) is null
                    ? $"Device {id} can't start a chat with yours. You can unblock it in Contacts."
                    : $"The chat ends, and device {id} can't start a new chat with yours. You can unblock it in Contacts.", "Cancel", "Block", "block-now", peer);
                break;
            case "block-now" when dialog is AskDialog ask:
                OnDevice(to => chats.BlockAsync(to, ask.Peer, closing.Token));
                break;
            case "unblock" when OnContacts && chats.Blocked.Contains(openContact):
                OnDevice(to => chats.UnblockAsync(to, openContact, closing.Token));
                break;
            case "remove" when OnContacts && Book.Contact(openContact) is not null:
                if (Book.Chat(openContact) is not null) { notice = "End the chat with this device first."; break; }
                dialog = new AskDialog($"Remove {Name(openContact)} from contacts?",
                    "Your device and this computer forget this device and its nickname, as if you never talked. To talk again, start a new chat. They aren't told.",
                    "Keep", "Remove", "remove-now", openContact);
                break;
            case "remove-now" when dialog is AskDialog ask:
                OnDevice(to => chats.ForgetAsync(to, ask.Peer, closing.Token));
                break;
        }
    }

    private static T? Next<T>(IReadOnlyList<T> rows, Func<T, bool> chosen, string way) where T : class
    {
        if (rows.Count == 0) return null;
        var at = rows.ToList().FindIndex(r => chosen(r));
        return rows[Math.Clamp(at + (way == "down" ? 1 : -1), 0, rows.Count - 1)];
    }

    private void OpenChat(string peer)
    {
        if (openChat == peer) return;
        (openChat, editing, notice) = (peer, null, "");
    }

    private void Try(Action work) => Run(() =>
    {
        work();
        return Task.CompletedTask;
    });

    private void Send(Chat chat)
    {
        notice = "";
        if (editing is { } id)
        {
            var done = ChatClient.Edit(chat, id, changed.Text.Trim());
            editing = null;
            if (!done) notice = ChatClient.Missed;
        }
        else
        {
            var draft = Draft(chat.Peer);
            chats.Write(chat, draft.Text.Trim());
            draft.Text = "";
        }
        Save();
        Round();
    }

    private Field Draft(string peer)
    {
        if (drafts.TryGetValue(peer, out var draft)) return draft;
        draft = drafts[peer] = new Field();
        draft.PropertyChanged += (_, _) => Show(); // the counter follows
        return draft;
    }

    private void SaveNickname(string peer)
    {
        var wanted = nickname.Text.Trim();
        if (wanted.Length > NicknameChars || wanted.Length > 0 && !PublicName.Valid(wanted, 4 * NicknameChars))
        {
            notice = "This nickname can't be used. Use up to 32 letters, numbers and signs.";
            return;
        }
        if (Book.Contact(peer) is { } contact) contact.Nickname = wanted.Length == 0 ? null : wanted;
        (dialog, notice) = (null, "");
        Save();
    }

    /// <summary>Closes the question and does the work with the device.</summary>
    private void OnDevice(Func<BoardSession, Task> work)
    {
        dialog = null;
        if (session is not { } to || Link != ConnectionState.Connected)
        {
            notice = "Your device is not connected.";
            return;
        }
        notice = "";
        Run(async () =>
        {
            await work(to);
            Save();
        });
    }

    // ------------------------------------------------------------------ starting a chat

    private bool MayStart()
    {
        notice = Link != ConnectionState.Connected ? "Connect your device first. Chats go through your device."
            : !chats.Available ? "Chats outside a group aren't available on your device." : "";
        return notice.Length == 0;
    }

    private void Connect()
    {
        var typed = code.Text.Replace(" ", "");
        if (typed.Length != 6 || !typed.All(char.IsAsciiDigit) || int.Parse(typed) == 0)
        {
            notice = "The code is six digits.";
            return;
        }
        notice = "";
        dialog = new EnterCodeDialog(code, true, "Looking for the other device…");
        Run(() => startTask = StartChatAsync(startTask, start: false, int.Parse(typed)));
    }

    private void StopStarting()
    {
        dialog = null;
        starting?.Cancel();
    }

    private async Task StartChatAsync(Task before, bool start, int typed)
    {
        using var stop = starting = CancellationTokenSource.CreateLinkedTokenSource(closing.Token);
        try
        {
            await Task.WhenAny(before); // a cancelled one still tells the device to stop
            stop.Token.ThrowIfCancellationRequested();
            if (session is not { } to) throw new BoardException(BoardProblem.Link, "Your device is not connected.");
            var peer = await chats.StartAsync(to, start, typed, words =>
            {
                if (stop.IsCancellationRequested) return;
                dialog = dialog switch
                {
                    YourCodeDialog d => d with { Status = words },
                    EnterCodeDialog d => d with { Status = words },
                    _ => dialog,
                };
                Show();
            }, stop.Token);
            screen = Screen.Messages;
            OpenChat(peer);
            Save();
        }
        finally
        {
            if (starting == stop)
            {
                starting = null;
                if (dialog is YourCodeDialog or EnterCodeDialog) dialog = null;
            }
        }
    }

    // ------------------------------------------------------------------ showing

    /// <summary>Changes only the rows that are different, so the others keep their controls.</summary>
    private static void Sync<T>(ObservableCollection<T> shown, IReadOnlyList<T> now)
    {
        for (var i = 0; i < now.Count; i++)
        {
            if (i == shown.Count) shown.Add(now[i]);
            else if (!Equals(shown[i], now[i])) shown[i] = now[i];
        }
        while (shown.Count > now.Count) shown.RemoveAt(shown.Count - 1);
    }

    private DateTimeOffset Local(DateTimeOffset at) => TimeZoneInfo.ConvertTime(at, clock.LocalTimeZone);
    private bool Today(DateTimeOffset at) => Local(at).Date == LocalNow.Date;

    private string Name(string peer) =>
        Book.Contact(peer)?.Known is { Length: > 0 } known ? known : $"Chat with {DeviceId.Of(Convert.FromHexString(peer))}";

    private Line Row(Chat chat, ChatText t, string day = "")
    {
        var shown = chat.ShownAs(t, Link != ConnectionState.Connected);
        return new(t.Id, Words.Time(Local(t.At)), t.Mine ? "You" : Name(chat.Peer), t.Text, Words.Shown(shown), Words.Took(t.Took), t.Mine, Day: day)
        {
            Urgent = t.Urgent,
            Good = shown == Shown.Delivered, CanEdit = !chat.Closed && shown == Shown.Queued && t.Here, CanDelete = shown is Shown.Queued or Shown.WillRetry,
        };
    }

    private List<Line> WithDays<T>(List<T> texts, Func<T, DateTimeOffset> time, Func<T, string, Line> row)
    {
        var rows = new List<Line>();
        DateTime? day = null;
        foreach (var t in texts)
        {
            var at = Local(time(t));
            // A chat of today only needs no headings.
            var heading = at.Date != day && (day is not null || at.Date != LocalNow.Date) ? Words.Day(at, LocalNow) : "";
            day = at.Date;
            rows.Add(row(t, heading));
        }
        return rows;
    }

    private string LastMessage()
    {
        DateTimeOffset[] last = [.. Book.Chats.Where(c => c.Texts.Count > 0).Select(c => c.LastAt), .. Book.Groups.Where(g => g.Texts.Count > 0).Select(g => g.LastAt)];
        return last.Length == 0 ? "" : $"Last message {Words.When(Local(last.Max()), LocalNow)}";
    }

    private Conversation Listed(Chat c)
    {
        var red = CallsIn(c).Any(Red);
        return new(c.Peer, Name(c.Peer), red ? Urgent.Text : c.Texts.LastOrDefault() is { } last ? last.Mine ? $"You: {last.Text}" : last.Text : "No messages yet.",
            Words.When(Local(c.LastAt), LocalNow), c.Unread, c.Peer == openChat, red);
    }

    private MessagesPage Messages(ConnectionState link)
    {
        var sorted = Book.Chats.Where(c => !c.EndedHere).Select(c => (c.LastAt, Key: c.Peer, Row: (Func<Conversation>)(() => Listed(c))))
            .Concat(Book.Groups.Select(g => (g.LastAt, g.Key, Row: (Func<Conversation>)(() => Listed(g))))).OrderByDescending(x => x.LastAt).ToList();
        if (sorted.TrueForAll(x => x.Key != openChat)) (openChat, editing) = (sorted.FirstOrDefault().Key ?? "", null);
        Sync(conversations, [.. sorted.Select(x => x.Row())]);
        string[] used =
        [
            .. chats is { Available: true, Listed: true } ? [$"chats {PlacesUsed} of {DirectCommand.Conversations}"] : Array.Empty<string>(),
            .. groups is { Available: true, Listed: true } ? [$"groups {GroupsUsed} of {GroupCommand.Groups}"] : Array.Empty<string>(),
        ];
        var places = !chats.Available && !groups.Available ? "not on your device" : string.Join(" · ", used);
        if (OpenGroup is { } group) return GroupPage(group, places, link);
        if (Open is not { } chat)
        {
            Sync(lines, []);
            return new MessagesPage(conversations, lines, places);
        }
        Sync(lines, WithDays(chat.Texts, t => t.At, (t, day) => Row(chat, t, day)));
        if (editing is { } changing && (chat.Closed || !chat.Texts.Exists(t => t.Mine && t.Id == changing))) editing = null;
        var draft = editing is null ? Draft(chat.Peer) : changed;
        var urgent = Urgent.Is(draft.Text.Trim());
        var full = editing is null && chat.Full && Calls.Rank(draft.Text.Trim()) == 2;
        var id = DeviceId.Of(Convert.FromHexString(chat.Peer)) ?? "";
        return WithQuick(new MessagesPage(conversations, lines, places)
        {
            Peer = chat.Peer,
            Title = Name(chat.Peer),
            Subtitle = $"Chat · {State(chat, link)} · {id}",
            Id = id,
            Cards = ChatCards(chat, link),
            Calls = Bars(CallsIn(chat), !chat.Closed, chat is { Closed: false, Ready: true }),
            Note = editing is not null ? "Edit queued message" : Note(chat, link),
            Draft = draft,
            Counter = $"{ChatClient.Size(draft.Text)} of {DirectCommand.SendTextBytes}",
            SendLabel = editing is not null ? "Save" : full ? ChatClient.QueueFull : urgent || chat.OnItsWay is null ? "Send" : "Queue",
            CanSend = !full && !chat.Closed,
            CanWrite = !chat.Closed,
            Editing = editing is not null,
        }, chat is { Closed: false, Ready: true }, chat.Full, chat.OnItsWay is not null);
    }

    private string State(Chat chat, ConnectionState link) => link != ConnectionState.Connected ? "Your device is not connected" : chat.State switch
    {
        ChatState.Ready => "Connected",
        ChatState.WaitingForPeer or ChatState.Accepted => "Connecting",
        ChatState.Ending => "Ending",
        _ when !chats.Listed && !chat.Closed => "Connecting",
        _ => "Not on your device",
    };

    private string Note(Chat chat, ConnectionState link) =>
        chat.State == ChatState.Ending ? "This chat is ending. You can still read its messages." :
        chat.Closed ? "Your device no longer has this chat. You can still read its messages. Start a chat with a code to talk again." :
        !chat.Ready && link != ConnectionState.Connected ? "Connect your device first. Chats go through your device." :
        link != ConnectionState.Connected ? "Your device isn't connected. Messages you send now go when it's back." :
        chat.State == ChatState.Empty ? "" :
        !chat.Ready ? "Chat started. It opens for typing once both devices have a secure connection." :
        chat.WaitingSince is { } since && clock.GetUtcNow() - since >= NotAnswering ? $"Not answering since {Words.When(Local(since), LocalNow)}." : "";

    private Card[] ChatCards(Chat chat, ConnectionState link)
    {
        var arrived = chat.Texts.Where(t => t.Took is not null && Today(t.At)).Select(t => t.Took!.Value).ToList();
        var from = chat.Texts.Where(t => !t.Mine).ToList();
        var way = chat.OnItsWay;
        var queued = Math.Min(chat.Queued, ChatClient.QueueLimit); // one more waits behind an urgent text
        return
        [
            new("Delivered today", $"{arrived.Count}", arrived.Count == 0 ? "none yet" : $"{Average(arrived)} on average", TookBars(arrived)),
            new("On its way", way is null ? "0" : "1", way is null ? "nothing waits" : chat.ShownAs(way, link != ConnectionState.Connected) switch
            {
                Shown.WillRetry => "will retry", Shown.Retrying => "retrying", _ => "sending",
            }, [way is null ? 0 : 1]),
            new("Queue", $"{queued} of {ChatClient.QueueLimit}", queued == 0 ? "empty" : "waits its turn", [(double)queued / ChatClient.QueueLimit]),
            LastFrom(chat.Peer, from),
        ];
    }

    private Card LastFrom(string peer, List<ChatText> from) => new($"Last from {Name(peer)}", from.Count == 0 ? "None yet" : Words.When(Local(from[^1].At), LocalNow),
        $"{from.Count(t => Today(t.At))} received today", PerHour(from.Select(t => t.At)));

    private static string Average(List<TimeSpan> took) => Words.Took(TimeSpan.FromSeconds(took.Average(t => t.TotalSeconds)));

    /// <summary>How long the last ones took, against the longest.</summary>
    private static double[] TookBars(List<TimeSpan> took)
    {
        var last = took.TakeLast(12).Select(t => Math.Max(1, t.TotalSeconds)).ToArray();
        return last.Length == 0 ? [0] : [.. last.Select(s => s / last.Max())];
    }

    /// <summary>One bar for each hour of today.</summary>
    private double[] PerHour(IEnumerable<DateTimeOffset> times)
    {
        var bars = new double[24];
        foreach (var at in times.Where(Today)) bars[Local(at).Hour]++;
        return Share(bars);
    }

    private static double[] Share(double[] bars) => bars.Max() is var most and > 0 ? [.. bars.Select(b => b / most)] : bars;

    private Card MessagesToday()
    {
        var today = Book.Chats.SelectMany(c => c.Texts).Select(t => (t.Mine, t.At)).Concat(Book.Groups.SelectMany(g => g.Texts).Select(t => (t.Mine, t.At)))
            .Where(t => Today(t.At)).ToList();
        return new("Messages today", $"{today.Count}", $"{today.Count(t => t.Mine)} sent · {today.Count(t => !t.Mine)} received", PerHour(today.Select(t => t.At)));
    }

    private Line[] RecentlySent() =>
    [
        .. Book.Chats.SelectMany(c => c.Texts.Where(t => t.Mine).Select(t => (t.At, To: Name(c.Peer), Tries: t.Tries == 0 ? "" : $"{t.Tries}", Row: Row(c, t))))
            // The device sends a group text again by itself and does not say how often.
            .Concat(Book.Groups.SelectMany(g => g.Texts.Where(t => t.Mine).Select(t => (t.At, To: g.Title, Tries: "", Row: Row(g, t)))))
            .OrderByDescending(x => x.At).Take(8)
            .Select(x => x.Row with { Time = Words.When(Local(x.At), LocalNow), From = x.To, Bytes = $"{ChatClient.Size(x.Row.Text)}", Tries = x.Tries }),
    ];

    private OptionsDialog Options(string peer) => new(peer, Name(peer), Who(peer), Book.Contact(peer)?.Nickname is null ? "Set nickname" : "Change nickname")
    {
        AllFacts = [.. Who(peer), .. ChatCards(Book.Chat(peer)!, Link).Select(c => c.Row)],
    };

    private Fact[] Who(string peer) => Book.Contact(peer) is not { } c ? [new("Device ID", DeviceId.Of(Convert.FromHexString(peer)) ?? "")] :
    [
        new("Their own name", c.TheirName.Length > 0 ? c.TheirName : "None sent"), new("Your nickname", c.Nickname ?? "None"), new("Device ID", c.DeviceId),
        new("First chat", Words.Day(Local(c.FirstSeen), LocalNow)),
    ];

    private ContactsPage Contacts()
    {
        // Someone blocked before a chat started is no contact, but can be unblocked here.
        var peers = Book.Contacts.OrderBy(c => Name(c.Peer), StringComparer.CurrentCultureIgnoreCase).Select(c => c.Peer).ToList();
        peers.AddRange(chats.Blocked.Where(b => !peers.Contains(b)));
        if (!peers.Contains(openContact)) openContact = peers.FirstOrDefault() ?? "";
        Sync(people, [.. peers.Select(peer =>
        {
            var c = Book.Contact(peer);
            return new Person(peer, c is null ? "Blocked device" : Name(peer), DeviceId.Of(Convert.FromHexString(peer)) ?? "",
                chats.Blocked.Contains(peer) ? "Blocked" : Book.Chat(peer) is { EndedHere: false } ? "Open" : "None", $"{c?.Sent ?? 0}", $"{c?.Received ?? 0}",
                c?.LastAt is { } last ? Words.When(Local(last), LocalNow) : "", peer == openContact);
        })]);
        if (openContact.Length == 0) return new ContactsPage(people);
        var (chat, contact, blocked) = (Book.Chat(openContact), Book.Contact(openContact), chats.Blocked.Contains(openContact));
        if (chat is { EndedHere: true }) chat = null;
        var texts = chat?.Texts ?? [];
        var arrived = texts.Where(t => t.Took is not null).Select(t => t.Took!.Value).ToList();
        return new ContactsPage(people)
        {
            Name = contact is null ? "Blocked device" : Name(openContact),
            Known = contact is not null,
            CanOpen = chat is not null,
            Blocked = blocked,
            NicknameLabel = contact?.Nickname is null ? "Set nickname" : "Change nickname",
            Facts = Who(openContact),
            Recent = [.. texts.AsEnumerable().Reverse().Take(7).Select(t => Row(chat!, t) with { Time = Words.When(Local(t.At), LocalNow) })],
            Cards = contact is null ? [new("Chat", "Blocked", "blocked before a chat started")] :
            [
                new("Chat", blocked ? "Blocked" : chat is null ? "None" : "Open", blocked ? "can't start a chat with yours" :
                    chat is null ? "start one with a code" : $"since {Words.Date(Local(chat.Since))}"),
                new("Messages", $"{contact.Sent + contact.Received}", $"{contact.Sent} sent · {contact.Received} received", LastWeek(texts)),
                new("Delivered", $"{contact.Delivered} of {contact.Sent}", arrived.Count == 0 ? "" : $"{Average(arrived)} on average",
                    [contact.Sent == 0 ? 0 : Math.Min(1, (double)contact.Delivered / contact.Sent)]),
                LastFrom(openContact, [.. texts.Where(t => !t.Mine)]),
            ],
        };
    }

    /// <summary>One bar for each of the last seven days.</summary>
    private double[] LastWeek(IEnumerable<ChatText> texts)
    {
        var bars = new double[7];
        foreach (var t in texts)
            if ((LocalNow.Date - Local(t.At).Date).Days is >= 0 and < 7 and var ago) bars[6 - ago]++;
        return Share(bars);
    }
}
