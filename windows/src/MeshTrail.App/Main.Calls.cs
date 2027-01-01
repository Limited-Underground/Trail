using System.Collections.ObjectModel;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;

namespace MeshTrail.App;

/// <summary>Open calls for assistance: the bars on top of their chat, and the strip on every other page.</summary>
public sealed partial class Main
{
    private readonly ObservableCollection<CallBar> callBars = [];
    /// <summary>The call whose ready answers are shown.</summary>
    private uint? answering;
    /// <summary>Each of several calls is shown, in this chat.</summary>
    private string everyCallIn = "";

    /// <summary>A clock that was set back must not make new calls look old.</summary>
    private void KeepCallsFromNow(ChatBook book)
    {
        var now = clock.GetUtcNow();
        book.CallsSince = book.CallsSince is { } since && since < now ? since : now;
    }

    private IReadOnlyList<OpenCall> CallsIn(Chat chat) => Calls.Of(chat, Name(chat.Peer), Book.CallsSince ?? default);
    private IReadOnlyList<OpenCall> CallsIn(Group group) => Calls.Of(group, Book.CallsSince ?? default);
    private IReadOnlyList<OpenCall> CallsHere => OpenGroup is { } group ? CallsIn(group) : Open is { } chat ? CallsIn(chat) : [];
    private static bool Red(OpenCall call) => call is { Own: false, Calm: false };

    /// <summary>False when the action is not about calls.</summary>
    private bool DoCalls(string action, object? about)
    {
        switch (action)
        {
            case "open-assistance" when step is null && CallsElsewhere() is [var first, ..]:
                if (dialog is YourCodeDialog or EnterCodeDialog) StopStarting();
                dialog = null;
                screen = Screen.Messages;
                OpenChat(first.Chat);
                return true;
            case "call-answers" when OnMessages && about is CallBar { CanAnswer: true } bar:
                answering = bar.Opened ? null : bar.Id;
                return true;
            case "cancel" when OnMessages && !typing && editing is null && answering is not null:
                answering = null;
                return true;
            case "call-answer" when OnMessages && about is CallReply { Bar.CanSend: true } reply && Here(reply.Bar) is { } call:
                Try(() =>
                {
                    SendQuick(reply.Text, () => call.Give(reply.Text));
                    answering = null;
                });
                return true;
            case "call-ok" or "call-mistake" when OnMessages && about is CallBar { Own: true, CanSend: true }:
                Try(() => SendQuick(action == "call-ok" ? Calls.Ok : Calls.Mistake));
                return true;
            case "call-hide" when OnMessages && about is CallBar bar && Here(bar) is { } call:
                answering = null;
                call.Hide();
                Try(Save);
                return true;
            case "call-all" when OnMessages:
                everyCallIn = everyCallIn == openChat ? "" : openChat;
                return true;
            default:
                return false;
        }
    }

    private OpenCall? Here(CallBar bar) => CallsHere.FirstOrDefault(c => c.Id == bar.Id);

    /// <summary>The red calls in other chats than the one on the screen, the oldest first.</summary>
    private List<(string Chat, string Place, OpenCall Call)> CallsElsewhere() =>
    [
        .. Book.Chats.SelectMany(c => CallsIn(c).Select(call => (c.Peer, "Private chat", call)))
            .Concat(Book.Groups.SelectMany(g => CallsIn(g).Select(call => (g.Key, g.Title, call))))
            .Where(x => Red(x.call) && !(OnMessages && x.Item1 == openChat)).OrderBy(x => x.call.At),
    ];

    private (string Title, string About) Strip() => step is not null ? ("", "") : CallsElsewhere() switch
    {
        [] => ("", ""),
        [var one] => (Needs(one.Call), $"{one.Place} · {When(one.Call)}"),
        var all => (People(all.Count), string.Join(", ", all.Select(x => x.Call.Name))),
    };

    private string When(OpenCall call) => Words.When(Local(call.At), LocalNow);
    private static string Needs(OpenCall call) => $"{call.Name} needs assistance";
    private static string People(int count) => $"{count} people need assistance";

    /// <param name="writable">The chat is not only for reading. If it is, a call can only be hidden.</param>
    /// <param name="ready">A message can be written now.</param>
    private ObservableCollection<CallBar> Bars(IReadOnlyList<OpenCall> calls, bool writable, bool ready)
    {
        var others = calls.Where(c => !c.Own).ToList();
        if (others.TrueForAll(c => c.Id != answering)) answering = null;
        var many = others.Count >= 3;
        var every = everyCallIn == openChat;
        var shown = new List<(CallBar Bar, Action<CallBar> Set)>();
        void Add(uint id, CallKind kind, Action<CallBar> set) => shown.Add((callBars.FirstOrDefault(b => b.Id == id && b.Kind == kind) ?? new(id, kind), set));
        foreach (var c in calls.Where(c => c.Own))
            Add(c.Id, CallKind.Own, b => b.Set("You asked for assistance", $"{When(c)} · {Said(c) ?? "No answer yet"}", false, ready, writable, false, false));
        if (many)
            Add(0, CallKind.Many, b => b.Set(People(others.Count), $"{string.Join(", ", others.Select(c => c.Name))}. First: {When(others.MinBy(c => c.At)!)}.",
                others.TrueForAll(c => c.Calm), ready, writable, every, false));
        if (!many || every)
            foreach (var c in others)
                Add(c.Id, CallKind.Other, b => b.Set(
                    !c.Calm ? Needs(c) : c.Answer == Calls.OnMyWay ? "You're on the way" : "You said help is on the way",
                    string.Join(" · ", new[] { c.Calm ? $"{c.Name} asked: {When(c)}" : When(c), !c.Calm || c.SaysOk ? Said(c) : null }.Where(s => s is not null)),
                    c.Calm, ready, writable, answering == c.Id && writable, c.SaysOk));
        for (var i = 0; i < shown.Count; i++)
        {
            shown[i].Set(shown[i].Bar);
            var at = callBars.IndexOf(shown[i].Bar);
            if (at < 0) callBars.Insert(i, shown[i].Bar);
            else if (at != i) callBars.Move(at, i);
        }
        while (callBars.Count > shown.Count) callBars.RemoveAt(callBars.Count - 1);
        return callBars;

        static string? Said(OpenCall c) => c.Words is { } said ? $"{said.Who ?? "You"}: {said.Text}" : null;
    }
}
